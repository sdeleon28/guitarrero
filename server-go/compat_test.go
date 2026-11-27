package main

// A differential test: the same requests, written on the wire as the app's
// client writes them, go to the app's own server (server/Main.cpp) and to this
// one, and their answers and the libraries they leave behind must match.
//
//	GUITARRERO_CPP_SERVER=../build/macos/app/guitarrero-server_artefacts/Release/guitarrero-server go test -run Compat
//
// Skipped when GUITARRERO_CPP_SERVER is not set (`just server-go-compat` sets it).

import (
	"bufio"
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"io/fs"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"reflect"
	"sort"
	"strconv"
	"strings"
	"testing"
	"time"
)

const compatKey = "246810"

// fillLibrary lays out the same library in a folder, with fixed modification times.
func fillLibrary(t *testing.T, root string) {
	binary := make([]byte, 256*4)
	for i := range binary {
		binary[i] = byte(i)
	}
	files := map[string]string{
		"tones/lead.json":                    `{"name":"Lead"}`,
		"tones/clean.json":                   `{"name":"Clean"}`,
		"setlists/niceto.json":               `{"songs":["canción"]}`,
		"boards/main.json":                   `{}`,
		"songs/canción/song.json":            `{"title":"Canción"}`,
		"songs/canción/Drum Kit (room).flac": string(binary),
		"songs/gone/takes/guitar.flac":       "take",
		"songs/gone/.DS_Store":               "finder",
		"bitwig/set.json":                    "not synced",
		".guitarrero/presets.json":           "private",
	}
	paths := make([]string, 0, len(files))
	for path := range files {
		paths = append(paths, path)
	}
	sort.Strings(paths)
	for i, path := range paths {
		put(t, root, path, files[path], 1794700800000+int64(i)*1000)
	}
}

type wireReply struct {
	Status      int
	ContentType string
	Modified    string
	Length      string
	Body        string
}

// send writes a request as toWire in core/src/Sync.cpp does and reads the
// answer to the end, as the app's client does.
func send(t *testing.T, address, method, target string, headers map[string]string, body []byte) wireReply {
	t.Helper()
	connection, err := net.DialTimeout("tcp", address, 5*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	defer connection.Close()
	_ = connection.SetDeadline(time.Now().Add(30 * time.Second))

	var request bytes.Buffer
	fmt.Fprintf(&request, "%s %s HTTP/1.1\r\nHost: %s\r\n", method, target, address)
	names := make([]string, 0, len(headers))
	for name := range headers {
		names = append(names, name)
	}
	sort.Strings(names)
	for _, name := range names {
		fmt.Fprintf(&request, "%s: %s\r\n", name, headers[name])
	}
	fmt.Fprintf(&request, "Content-Length: %d\r\nConnection: close\r\n\r\n", len(body))
	request.Write(body)
	if _, err := connection.Write(request.Bytes()); err != nil {
		t.Fatal(err)
	}

	response, err := http.ReadResponse(bufio.NewReader(connection), nil)
	if err != nil {
		t.Fatalf("%s %s: %v", method, target, err)
	}
	defer response.Body.Close()
	if len(response.TransferEncoding) > 0 {
		t.Errorf("%s %s: answered with %v encoding, which the app cannot read", method, target, response.TransferEncoding)
	}
	data, _ := io.ReadAll(response.Body)
	return wireReply{response.StatusCode, response.Header.Get("Content-Type"), response.Header.Get("X-Guitarrero-Modified"),
		response.Header.Get("Content-Length"), string(data)}
}

// comparableIndex drops what names the server rather than the library, and sorts.
func comparableIndex(t *testing.T, body string) string {
	t.Helper()
	var index SyncIndex
	if err := json.Unmarshal([]byte(body), &index); err != nil {
		t.Fatalf("index is not JSON: %v\n%s", err, body)
	}
	if index.Device == "" || index.Library == "" {
		t.Errorf("index should name the device and the library: %s", body)
	}
	index.Device, index.Library = "", ""
	index.Files = sortedFiles(index.Files)
	data, _ := json.Marshal(index)
	return string(data)
}

func sortedFiles(files []SyncFile) []SyncFile {
	out := append([]SyncFile{}, files...)
	sort.Slice(out, func(i, j int) bool { return out[i].Path < out[j].Path })
	return out
}

// tree lists a library folder: path -> size, modification time and content.
func tree(t *testing.T, root string, skipTimes map[string]bool) map[string]string {
	out := map[string]string{}
	_ = filepath.WalkDir(root, func(full string, entry fs.DirEntry, err error) error {
		if err != nil {
			return nil
		}
		relative, _ := filepath.Rel(root, full)
		path := filepath.ToSlash(relative)
		if path == ".guitarrero/hashes.json" || path == ".guitarrero/server.settings" || path == "." {
			return nil
		}
		if entry.IsDir() {
			out[path+"/"] = ""
			return nil
		}
		info, _ := entry.Info()
		data, _ := os.ReadFile(full)
		modified := strconv.FormatInt(millis(info.ModTime()), 10)
		if skipTimes[path] || strings.HasPrefix(path, ".guitarrero/trash/") {
			modified = "-"
		}
		out[path] = fmt.Sprintf("%d %s %x", info.Size(), modified, data)
		return nil
	})
	return out
}

func freePort(t *testing.T) int {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	return listener.Addr().(*net.TCPAddr).Port
}

func waitForPort(t *testing.T, address string) {
	for deadline := time.Now().Add(15 * time.Second); time.Now().Before(deadline); time.Sleep(50 * time.Millisecond) {
		if connection, err := net.Dial("tcp", address); err == nil {
			connection.Close()
			return
		}
	}
	t.Fatalf("nothing is listening on %s", address)
}

func TestCompatWithTheAppsServer(t *testing.T) {
	cppServer := os.Getenv("GUITARRERO_CPP_SERVER")
	if cppServer == "" {
		t.Skip("set GUITARRERO_CPP_SERVER to the app's guitarrero-server to compare against it")
	}

	cppRoot, goRoot := t.TempDir(), t.TempDir()
	fillLibrary(t, cppRoot)
	fillLibrary(t, goRoot)

	cppPort := freePort(t)
	cpp := exec.Command(cppServer, "--library", cppRoot, "--port", strconv.Itoa(cppPort), "--code", compatKey)
	cpp.Stdout, cpp.Stderr = io.Discard, os.Stderr
	if err := cpp.Start(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = cpp.Process.Kill(); _, _ = cpp.Process.Wait() })
	cppAddress := "127.0.0.1:" + strconv.Itoa(cppPort)
	waitForPort(t, cppAddress)

	library, err := NewLibrary(goRoot, "Go server")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := pairingCode(filepath.Join(library.privateFolder(), "server.settings"), compatKey); err != nil {
		t.Fatal(err)
	}
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	goServer := &http.Server{Handler: &Handler{Library: library, Key: compatKey}}
	go goServer.Serve(listener)
	t.Cleanup(func() { goServer.Close() })
	goAddress := listener.Addr().String()

	key := map[string]string{"x-guitarrero-key": compatKey}
	with := func(extra map[string]string) map[string]string {
		out := map[string]string{"x-guitarrero-key": compatKey}
		for name, value := range extra {
			out[name] = value
		}
		return out
	}
	binary := make([]byte, 3<<20)
	for i := range binary {
		binary[i] = byte(i * 7)
	}

	steps := []struct {
		method, target string
		headers        map[string]string
		body           []byte
	}{
		// Pairing code
		{"GET", "/index.json", nil, nil},
		{"GET", "/index.json", map[string]string{"x-guitarrero-key": "000000"}, nil},
		{"GET", "/index.json", map[string]string{"X-Guitarrero-Key": compatKey + " "}, nil},
		{"GET", "/files/tones/lead.json", map[string]string{"x-guitarrero-key": ""}, nil},
		{"DELETE", "/files/tones/lead.json", map[string]string{"x-guitarrero-key": "1"}, nil},
		{"GET", "/nowhere", nil, nil},
		// Listing and reading
		{"GET", "/index.json", key, nil},
		{"GET", "/index.json?since=0", map[string]string{"X-GUITARRERO-KEY": compatKey}, nil},
		{"GET", "/files/tones/lead.json", key, nil},
		{"GET", "/files/songs/canci%C3%B3n/song.json", key, nil},
		{"GET", "/files/songs/canci%C3%B3n/Drum%20Kit%20%28room%29.flac", key, nil},
		{"GET", "/files/setlists/niceto.json?x=1", key, nil},
		{"GET", "/files/tones/missing.json", key, nil},
		{"GET", "/files/songs/gone/takes", key, nil},
		// Outside the library
		{"GET", "/files/.guitarrero/presets.json", key, nil},
		{"GET", "/files/songs/../.guitarrero/presets.json", key, nil},
		{"GET", "/files/songs/%2e%2e/.guitarrero/presets.json", key, nil},
		{"GET", "/files/songs%2F..%2F.guitarrero%2Fpresets.json", key, nil},
		{"GET", "/files/bitwig/set.json", key, nil},
		{"GET", "/files/songs/gone/.DS_Store", key, nil},
		{"GET", "/files/songs//x.json", key, nil},
		{"GET", "/files/songs/c:x.json", key, nil},
		{"PUT", "/files/../escape.json", key, []byte("x")},
		{"DELETE", "/files/.guitarrero/presets.json", key, nil},
		// Unknown requests
		{"GET", "/", key, nil},
		{"GET", "/index", key, nil},
		{"GET", "/files", key, nil},
		{"GET", "/files/", key, nil},
		{"PUT", "/index.json", key, []byte("{}")},
		{"DELETE", "/index.json", key, nil},
		{"POST", "/index.json", key, nil},
		{"POST", "/files/tones/lead.json", key, []byte("x")},
		{"PATCH", "/files/tones/lead.json", key, []byte("x")},
		// Writing, then reading back
		{"PUT", "/files/songs/new%20one/song.json", with(map[string]string{"x-guitarrero-modified": "1794709999123", "content-type": "application/octet-stream"}), []byte(`{"title":"New"}`)},
		{"GET", "/files/songs/new%20one/song.json", key, nil},
		{"PUT", "/files/songs/new%20one/stems/all.flac", with(map[string]string{"x-guitarrero-modified": "1794709999456"}), binary},
		{"GET", "/files/songs/new%20one/stems/all.flac", key, nil},
		{"PUT", "/files/tones/lead.json", with(map[string]string{"x-guitarrero-modified": "1794709999789"}), []byte(`{"name":"Lead 2"}`)},
		{"PUT", "/files/tones/odd-time.json", with(map[string]string{"x-guitarrero-modified": "17947099990xyz"}), []byte("odd")},
		{"GET", "/files/tones/odd-time.json", key, nil},
		// Deleting
		{"DELETE", "/files/songs/gone/takes/guitar.flac", key, nil},
		{"DELETE", "/files/songs/gone/takes/guitar.flac", key, nil},
		{"DELETE", "/files/boards/main.json", key, nil},
		{"DELETE", "/files/tones/never.json", key, nil},
		{"GET", "/index.json", key, nil},
		// Last, as it takes the time of writing, which differs between the two
		{"PUT", "/files/tones/now.json", key, []byte("now")},
	}

	for _, step := range steps {
		want := send(t, cppAddress, step.method, step.target, step.headers, step.body)
		got := send(t, goAddress, step.method, step.target, step.headers, step.body)
		// A 204 may not carry a length (RFC 9110), and the app's client reads a
		// missing one as zero, which is what the app's server sends.
		if got.Status == 204 && got.Length == "" {
			got.Length = "0"
		}
		if want.Status == 200 && strings.HasPrefix(step.target, "/index.json") {
			want.Body, got.Body = comparableIndex(t, want.Body), comparableIndex(t, got.Body)
			want.Length, got.Length = "", ""
		}
		if !reflect.DeepEqual(want, got) {
			if len(want.Body) > 300 {
				want.Body = fmt.Sprintf("<%d bytes>", len(want.Body))
			}
			if len(got.Body) > 300 {
				got.Body = fmt.Sprintf("<%d bytes>", len(got.Body))
			}
			t.Errorf("%s %s\n  app's server: %+v\n  Go server:    %+v", step.method, step.target, want, got)
		}
	}

	// The one deliberate difference: the app's server cannot store an empty
	// file (JUCE's replaceWithData deletes the file it was to write), so its
	// devices keep retrying the upload; this server stores it.
	empty := with(map[string]string{"x-guitarrero-modified": "1794709999000"})
	if got := send(t, cppAddress, "PUT", "/files/tones/empty.json", empty, nil); got.Status != 500 {
		t.Errorf("the app's server was expected to refuse an empty file, got %+v", got)
	}
	if got := send(t, goAddress, "PUT", "/files/tones/empty.json", empty, nil); got.Status != 204 {
		t.Errorf("the Go server should store an empty file, got %+v", got)
	}
	if got := send(t, goAddress, "GET", "/files/tones/empty.json", key, nil); got.Status != 200 || got.Body != "" || got.Modified != "1794709999000" {
		t.Errorf("the empty file should read back, got %+v", got)
	}
	_ = os.Remove(filepath.Join(goRoot, "tones", "empty.json"))

	skip := map[string]bool{"tones/now.json": true}
	cppTree, goTree := tree(t, cppRoot, skip), tree(t, goRoot, skip)
	for path := range cppTree {
		if cppTree[path] != goTree[path] {
			t.Errorf("libraries differ at %s\n  app's server: %.80s\n  Go server:    %.80s", path, cppTree[path], goTree[path])
		}
	}
	for path := range goTree {
		if _, ok := cppTree[path]; !ok {
			t.Errorf("only the Go server left %s", path)
		}
	}
}
