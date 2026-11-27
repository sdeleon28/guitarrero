package main

import (
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// put writes a library file directly, as the app or the prep tool would.
func put(t *testing.T, root, path, data string, modified int64) {
	t.Helper()
	full := filepath.Join(root, filepath.FromSlash(path))
	if err := os.MkdirAll(filepath.Dir(full), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(full, []byte(data), 0o644); err != nil {
		t.Fatal(err)
	}
	if modified > 0 {
		when := time.Unix(0, modified*int64(time.Millisecond))
		if err := os.Chtimes(full, when, when); err != nil {
			t.Fatal(err)
		}
	}
}

func newTestLibrary(t *testing.T) *Library {
	t.Helper()
	library, err := NewLibrary(t.TempDir(), "Test server")
	if err != nil {
		t.Fatal(err)
	}
	return library
}

func exists(path string) bool {
	_, err := os.Stat(path)
	return err == nil
}

// The same cases as "Sync: only paths inside the library can be synced" in tests/SyncTests.cpp.
func TestOnlyPathsInsideTheLibraryCanBeSynced(t *testing.T) {
	for _, path := range []string{
		"songs/come-out-and-play/song.json",
		"songs/come-out-and-play/takes/guitar.flac",
		"setlists/niceto.json",
		"tones/lead.json",
		"boards/board.json",
		"songs/x/Drum Kit (room).flac",
	} {
		if !isSyncPath(path) {
			t.Errorf("%q should be a library path", path)
		}
	}
	for _, path := range []string{
		"", "songs", "songs/", "bitwig/project.json", ".guitarrero/base.json", "/songs/x/song.json",
		"songs/../../etc/passwd", "songs/x/../../../secret", "songs/./x.json", "songs/.hidden/x.json",
		"songs/x/.DS_Store", "songs//x.json", "songs/x/", "songs\\x.json", "songs/x\\..\\y.json",
		"songs/c:evil", "songs/x\x00y.json", "songs/x\ny.json", "songs/" + strings.Repeat("a", 600),
	} {
		if isSyncPath(path) {
			t.Errorf("%q should not be a library path", path)
		}
	}
}

func TestIndexListsLibraryFilesWithTheAppsHash(t *testing.T) {
	library := newTestLibrary(t)
	put(t, library.root, "tones/lead.json", "{lead}", 1794700800000)
	put(t, library.root, "songs/a/song.json", "foobar", 1794700801000)
	put(t, library.root, "songs/a/.DS_Store", "finder", 0)
	put(t, library.root, "bitwig/set.json", "not synced", 0)
	put(t, library.root, "readme.txt", "not synced", 0)

	index, err := library.Index()
	if err != nil {
		t.Fatal(err)
	}
	if index.Format != 1 || index.Device != "Test server" || index.Library != library.root {
		t.Errorf("unexpected header: %+v", index)
	}
	files := map[string]SyncFile{}
	for _, file := range index.Files {
		files[file.Path] = file
	}
	if len(files) != 2 {
		t.Fatalf("expected the two library files, got %+v", index.Files)
	}
	// The values ContentHash gives in tests/SyncTests.cpp.
	if got := files["songs/a/song.json"]; got.Hash != "85944171f73967e8" || got.Size != 6 || got.Modified != 1794700801000 {
		t.Errorf("unexpected entry %+v", got)
	}
	if got := files["tones/lead.json"]; got.Modified != 1794700800000 || len(got.Hash) != 16 {
		t.Errorf("unexpected entry %+v", got)
	}
}

func TestIndexOfAnEmptyLibraryHasAnEmptyFileList(t *testing.T) {
	library := newTestLibrary(t)
	index, err := library.Index()
	if err != nil {
		t.Fatal(err)
	}
	body, _ := json.Marshal(index)
	if !strings.Contains(string(body), `"files":[]`) {
		t.Errorf("files should be an empty list, not null: %s", body)
	}
}

func TestIndexReusesTheHashCacheTheAppsServerWrites(t *testing.T) {
	library := newTestLibrary(t)
	put(t, library.root, "tones/lead.json", "{lead}", 1794700800000)

	// As DiskSyncStorage writes it: path -> size, modified, hash.
	cache := `{"tones/lead.json": {"size": 6, "modified": 1794700800000, "hash": "00000000000000aa"}}`
	if err := os.WriteFile(filepath.Join(library.root, ".guitarrero", "hashes.json"), []byte(cache), 0o644); err != nil {
		t.Fatal(err)
	}
	index, err := library.Index()
	if err != nil {
		t.Fatal(err)
	}
	if index.Files[0].Hash != "00000000000000aa" {
		t.Errorf("an unchanged file should take its hash from the cache, got %s", index.Files[0].Hash)
	}

	// A changed file is hashed again, and the cache keeps the format.
	put(t, library.root, "tones/lead.json", "{lead2}", 1794700900000)
	if index, _ = library.Index(); index.Files[0].Hash == "00000000000000aa" {
		t.Error("a changed file should be hashed again")
	}
	var written map[string]cacheRecord
	data, _ := os.ReadFile(filepath.Join(library.root, ".guitarrero", "hashes.json"))
	if err := json.Unmarshal(data, &written); err != nil || written["tones/lead.json"].Hash != index.Files[0].Hash ||
		written["tones/lead.json"].Size != 7 || written["tones/lead.json"].Modified != 1794700900000 {
		t.Errorf("cache not written in the app's format: %s", data)
	}
}

func TestWriteStoresAFileWithItsModificationTimeAndLeavesNoTemporaryFile(t *testing.T) {
	library := newTestLibrary(t)
	if err := library.Write("songs/new/song.json", strings.NewReader("{song}"), 1794700800123); err != nil {
		t.Fatal(err)
	}
	full := filepath.Join(library.root, "songs", "new", "song.json")
	data, _ := os.ReadFile(full)
	info, _ := os.Stat(full)
	if string(data) != "{song}" || millis(info.ModTime()) != 1794700800123 {
		t.Errorf("got %q modified %d", data, millis(info.ModTime()))
	}
	entries, _ := os.ReadDir(filepath.Dir(full))
	if len(entries) != 1 {
		t.Errorf("expected only the file, found %d entries", len(entries))
	}
}

func TestWriteRefusesPathsOutsideTheLibrary(t *testing.T) {
	library := newTestLibrary(t)
	if err := library.Write("songs/../escape.json", strings.NewReader("x"), 0); err == nil {
		t.Error("should refuse")
	}
	if exists(filepath.Join(library.root, "escape.json")) {
		t.Error("wrote outside the library")
	}
}

func TestRemoveMovesToTheTrashAndTidiesEmptySongFolders(t *testing.T) {
	library := newTestLibrary(t)
	put(t, library.root, "songs/gone/takes/guitar.flac", "take", 0)
	put(t, library.root, "songs/gone/.DS_Store", "finder", 0)
	put(t, library.root, "songs/kept/song.json", "{}", 0)

	if err := library.Remove("songs/gone/takes/guitar.flac"); err != nil {
		t.Fatal(err)
	}
	trash := filepath.Join(library.root, ".guitarrero", "trash", time.Now().Format("2006-01-02"), "songs", "gone", "takes", "guitar.flac")
	if data, _ := os.ReadFile(trash); string(data) != "take" {
		t.Error("the file should wait in the trash")
	}
	if exists(filepath.Join(library.root, "songs", "gone")) {
		t.Error("a song folder left with only hidden files should go")
	}
	if !exists(filepath.Join(library.root, "songs")) || !exists(filepath.Join(library.root, "songs", "kept", "song.json")) {
		t.Error("the songs folder and other songs must stay")
	}

	if err := library.Remove("songs/kept/missing.json"); err == nil {
		t.Error("removing a missing file should fail")
	}
}

func TestRemoveKeepsTheSyncedFolderItself(t *testing.T) {
	library := newTestLibrary(t)
	put(t, library.root, "tones/only.json", "{}", 0)
	if err := library.Remove("tones/only.json"); err != nil {
		t.Fatal(err)
	}
	if !exists(filepath.Join(library.root, "tones")) {
		t.Error("tones/ must stay even when empty")
	}
}
