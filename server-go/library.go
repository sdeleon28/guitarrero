package main

import (
	"encoding/json"
	"fmt"
	"hash/fnv"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

// The folders of a library that sync, in the order they are listed.
var syncFolders = []string{"songs", "setlists", "tones", "boards"}

// isSyncPath reports whether path names a file that sync may touch: under one
// of the synced folders, made of non-empty parts none of which is hidden or
// holds a backslash, a colon or a control character. It matches isSyncPath in
// core/src/Sync.cpp, which is what keeps requests inside the library.
func isSyncPath(path string) bool {
	inLibrary := false
	for _, folder := range syncFolders {
		if strings.HasPrefix(path, folder+"/") {
			inLibrary = true
		}
	}
	if !inLibrary || len(path) > 512 || strings.HasSuffix(path, "/") {
		return false
	}
	for _, part := range strings.Split(path, "/") {
		if part == "" || part[0] == '.' {
			return false
		}
		for i := 0; i < len(part); i++ {
			if c := part[i]; c == '\\' || c == ':' || c < 0x20 {
				return false
			}
		}
	}
	return true
}

// SyncFile is one entry of index.json.
type SyncFile struct {
	Path     string `json:"path"`
	Size     int64  `json:"size"`
	Modified int64  `json:"modified"`
	Hash     string `json:"hash"`
}

// SyncIndex is the body of index.json.
type SyncIndex struct {
	Format  int        `json:"format"`
	Device  string     `json:"device"`
	Library string     `json:"library,omitempty"`
	Files   []SyncFile `json:"files"`
}

// cacheRecord is an entry of .guitarrero/hashes.json, which the app's own
// server writes too, so either server can take over a library from the other.
type cacheRecord struct {
	Size     int64  `json:"size"`
	Modified int64  `json:"modified"`
	Hash     string `json:"hash"`
}

// Library is a library folder on disk, as served to devices.
type Library struct {
	root   string
	device string

	indexLock sync.Mutex // one listing at a time, as they share the hash cache
}

func NewLibrary(root, device string) (*Library, error) {
	absolute, err := filepath.Abs(root)
	if err != nil {
		return nil, err
	}
	library := &Library{root: absolute, device: device}
	for _, folder := range append(append([]string{}, syncFolders...), ".guitarrero") {
		if err := os.MkdirAll(filepath.Join(absolute, folder), 0o755); err != nil {
			return nil, err
		}
	}
	return library, nil
}

func (l *Library) privateFolder() string { return filepath.Join(l.root, ".guitarrero") }

func (l *Library) fileFor(path string) string {
	return filepath.Join(l.root, filepath.FromSlash(path))
}

func millis(t time.Time) int64 { return t.UnixNano() / int64(time.Millisecond) }

// Index lists every library file with its size, modification time and hash.
// Hashes of files unchanged since the last listing come from the cache.
func (l *Library) Index() (SyncIndex, error) {
	l.indexLock.Lock()
	defer l.indexLock.Unlock()

	index := SyncIndex{Format: 1, Device: l.device, Library: l.root, Files: []SyncFile{}}

	cacheFile := filepath.Join(l.privateFolder(), "hashes.json")
	known := map[string]cacheRecord{}
	if data, err := os.ReadFile(cacheFile); err == nil {
		_ = json.Unmarshal(data, &known) // a damaged cache only costs rehashing
	}
	fresh := map[string]cacheRecord{}

	for _, folder := range syncFolders {
		top := filepath.Join(l.root, folder)
		err := filepath.WalkDir(top, func(full string, entry fs.DirEntry, err error) error {
			if err != nil || !entry.Type().IsRegular() {
				return nil // skip what cannot be read, as the app does
			}
			relative, err := filepath.Rel(l.root, full)
			if err != nil {
				return nil
			}
			path := filepath.ToSlash(relative)
			if !isSyncPath(path) {
				return nil
			}
			info, err := entry.Info()
			if err != nil {
				return nil
			}

			item := SyncFile{Path: path, Size: info.Size(), Modified: millis(info.ModTime())}
			if record, ok := known[path]; ok && record.Size == item.Size && record.Modified == item.Modified {
				item.Hash = record.Hash
			}
			if item.Hash == "" {
				hash, err := hashFile(full)
				if err != nil {
					return nil
				}
				item.Hash = hash
			}

			fresh[path] = cacheRecord{Size: item.Size, Modified: item.Modified, Hash: item.Hash}
			index.Files = append(index.Files, item)
			return nil
		})
		if err != nil {
			return SyncIndex{}, err
		}
	}

	if data, err := json.Marshal(fresh); err == nil {
		_ = writeAtomically(cacheFile, data)
	}
	return index, nil
}

func hashFile(full string) (string, error) {
	file, err := os.Open(full)
	if err != nil {
		return "", err
	}
	defer file.Close()
	// FNV-1a 64, as ContentHash in core/src/Sync.cpp, as 16 hex digits.
	hash := fnv.New64a()
	if _, err := io.Copy(hash, file); err != nil {
		return "", err
	}
	return fmt.Sprintf("%016x", hash.Sum64()), nil
}

// Open opens a library file for reading, with its modification time.
func (l *Library) Open(path string) (*os.File, os.FileInfo, error) {
	if !isSyncPath(path) {
		return nil, nil, fs.ErrNotExist
	}
	file, err := os.Open(l.fileFor(path))
	if err != nil {
		return nil, nil, err
	}
	info, err := file.Stat()
	if err != nil || !info.Mode().IsRegular() {
		file.Close()
		return nil, nil, fs.ErrNotExist
	}
	return file, info, nil
}

// Write stores a library file from body, and gives it the modification time
// modified (milliseconds since the epoch) when that is positive. The file is
// written beside its place and moved there, so a dropped connection never
// leaves half a file.
func (l *Library) Write(path string, body io.Reader, modified int64) error {
	if !isSyncPath(path) {
		return fs.ErrInvalid
	}
	target := l.fileFor(path)
	if err := os.MkdirAll(filepath.Dir(target), 0o755); err != nil {
		return err
	}

	// Hidden, so neither server lists it while it is being written.
	temp, err := os.CreateTemp(filepath.Dir(target), "."+filepath.Base(target)+".part-*")
	if err != nil {
		return err
	}
	cleanup := func() { temp.Close(); os.Remove(temp.Name()) }

	if _, err := io.Copy(temp, body); err != nil {
		cleanup()
		return err
	}
	if err := temp.Chmod(0o644); err != nil {
		cleanup()
		return err
	}
	if err := temp.Close(); err != nil {
		os.Remove(temp.Name())
		return err
	}
	if err := os.Rename(temp.Name(), target); err != nil {
		os.Remove(temp.Name())
		return err
	}
	if modified > 0 {
		when := time.Unix(0, modified*int64(time.Millisecond))
		_ = os.Chtimes(target, when, when)
	}
	return nil
}

// Remove moves a library file to .guitarrero/trash/<date>/, then tidies away
// folders it leaves empty (hidden leftovers such as .DS_Store do not count),
// short of the synced folders themselves.
func (l *Library) Remove(path string) error {
	if !isSyncPath(path) {
		return fs.ErrInvalid
	}
	target := l.fileFor(path)
	if info, err := os.Lstat(target); err != nil || !info.Mode().IsRegular() {
		return fs.ErrNotExist
	}

	trash := filepath.Join(l.privateFolder(), "trash", time.Now().Format("2006-01-02"), filepath.FromSlash(path))
	moved := os.MkdirAll(filepath.Dir(trash), 0o755) == nil
	if moved {
		os.Remove(trash)
		moved = os.Rename(target, trash) == nil
	}
	if !moved {
		return os.Remove(target)
	}

	for parent := filepath.Dir(target); parent != l.root && filepath.Dir(parent) != l.root &&
		strings.HasPrefix(parent, l.root+string(filepath.Separator)); parent = filepath.Dir(parent) {
		if !onlyHiddenIn(parent) {
			break
		}
		if os.RemoveAll(parent) != nil {
			break
		}
	}
	return nil
}

func onlyHiddenIn(folder string) bool {
	entries, err := os.ReadDir(folder)
	if err != nil {
		return false
	}
	for _, entry := range entries {
		if !strings.HasPrefix(entry.Name(), ".") {
			return false
		}
	}
	return true
}

func writeAtomically(path string, data []byte) error {
	temp, err := os.CreateTemp(filepath.Dir(path), "."+filepath.Base(path)+".part-*")
	if err != nil {
		return err
	}
	if _, err := temp.Write(data); err != nil {
		temp.Close()
		os.Remove(temp.Name())
		return err
	}
	if err := temp.Close(); err != nil {
		os.Remove(temp.Name())
		return err
	}
	if err := os.Chmod(temp.Name(), 0o644); err != nil {
		os.Remove(temp.Name())
		return err
	}
	return os.Rename(temp.Name(), path)
}
