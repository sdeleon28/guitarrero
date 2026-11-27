package main

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const testKey = "123456"

func newTestServer(t *testing.T) (*httptest.Server, *Library, *int) {
	t.Helper()
	library := newTestLibrary(t)
	changes := 0
	server := httptest.NewServer(&Handler{Library: library, Key: testKey, Changed: func() { changes++ }})
	t.Cleanup(server.Close)
	return server, library, &changes
}

type reply struct {
	status int
	header http.Header
	body   string
}

func call(t *testing.T, server *httptest.Server, method, path, key, body string, headers map[string]string) reply {
	t.Helper()
	request, err := http.NewRequest(method, server.URL+path, strings.NewReader(body))
	if err != nil {
		t.Fatal(err)
	}
	if key != "" {
		request.Header.Set("x-guitarrero-key", key)
	}
	for name, value := range headers {
		request.Header.Set(name, value)
	}
	response, err := server.Client().Do(request)
	if err != nil {
		t.Fatal(err)
	}
	defer response.Body.Close()
	data, _ := io.ReadAll(response.Body)
	return reply{response.StatusCode, response.Header, string(data)}
}

func TestHostAnswersIndexReadWriteAndDelete(t *testing.T) {
	server, library, changes := newTestServer(t)
	put(t, library.root, "tones/lead.json", "{lead}", 1794700800000)

	index := call(t, server, "GET", "/index.json", testKey, "", nil)
	if index.status != 200 || index.header.Get("Content-Type") != "application/json" {
		t.Fatalf("index: %+v", index)
	}
	var parsed SyncIndex
	if err := json.Unmarshal([]byte(index.body), &parsed); err != nil || len(parsed.Files) != 1 || parsed.Files[0].Path != "tones/lead.json" {
		t.Fatalf("index body: %s", index.body)
	}

	read := call(t, server, "GET", "/files/tones/lead.json", testKey, "", nil)
	if read.status != 200 || read.body != "{lead}" || read.header.Get("Content-Type") != "application/octet-stream" ||
		read.header.Get("X-Guitarrero-Modified") != "1794700800000" || read.header.Get("Content-Length") != "6" {
		t.Errorf("read: %+v", read)
	}

	write := call(t, server, "PUT", "/files/songs/new%20song/song.json", testKey, "{new}",
		map[string]string{"X-Guitarrero-Modified": "1794700900000", "Content-Type": "application/octet-stream"})
	if write.status != 204 || write.body != "" {
		t.Errorf("write: %+v", write)
	}
	stored := filepath.Join(library.root, "songs", "new song", "song.json")
	if data, _ := os.ReadFile(stored); string(data) != "{new}" {
		t.Errorf("stored %q", data)
	}
	if info, _ := os.Stat(stored); millis(info.ModTime()) != 1794700900000 {
		t.Error("the modification time sent should be kept")
	}

	remove := call(t, server, "DELETE", "/files/tones/lead.json", testKey, "", nil)
	if remove.status != 204 || exists(filepath.Join(library.root, "tones", "lead.json")) {
		t.Errorf("delete: %+v", remove)
	}
	if *changes != 2 {
		t.Errorf("a write and a delete should report two changes, got %d", *changes)
	}
}

func TestHostRefusesAWrongPairingCodeBeforeAnythingElse(t *testing.T) {
	server, library, changes := newTestServer(t)
	put(t, library.root, "tones/lead.json", "{lead}", 0)

	for _, key := range []string{"", "654321", "12345", "1234567"} {
		for _, request := range [][2]string{{"GET", "/index.json"}, {"GET", "/files/tones/lead.json"},
			{"DELETE", "/files/tones/lead.json"}, {"PUT", "/files/tones/x.json"}, {"GET", "/nowhere"}} {
			got := call(t, server, request[0], request[1], key, "x", nil)
			if got.status != 401 || got.body != "Wrong pairing code." || got.header.Get("Content-Type") != "text/plain; charset=utf-8" {
				t.Errorf("%s %s with key %q: %+v", request[0], request[1], key, got)
			}
		}
	}
	if !exists(filepath.Join(library.root, "tones", "lead.json")) || exists(filepath.Join(library.root, "tones", "x.json")) || *changes != 0 {
		t.Error("a refused request must change nothing")
	}
}

func TestHostRefusesPathsOutsideTheLibrary(t *testing.T) {
	server, library, _ := newTestServer(t)
	put(t, library.root, ".guitarrero/server.settings", "secret", 0)

	for _, path := range []string{
		"/files/.guitarrero/server.settings", "/files/songs/../.guitarrero/server.settings",
		"/files/songs/%2e%2e/%2e%2e/etc/passwd", "/files/bitwig/set.json", "/files/songs/x/.DS_Store", "/files/songs/",
		"/files/songs%2F..%2F.guitarrero%2Fserver.settings",
	} {
		for _, method := range []string{"GET", "PUT", "DELETE"} {
			got := call(t, server, method, path, testKey, "x", nil)
			if got.status != 400 || got.body != "Not a library path." {
				t.Errorf("%s %s: %+v", method, path, got)
			}
		}
	}
}

func TestHostAnswersUnknownRequestsAsTheAppDoes(t *testing.T) {
	server, _, _ := newTestServer(t)
	cases := []struct {
		method, path string
		status       int
	}{
		{"PUT", "/index.json", 405},
		{"DELETE", "/index.json", 405},
		{"POST", "/files/tones/a.json", 405},
		{"GET", "/", 404},
		{"GET", "/index", 404},
		{"GET", "/file/tones/a.json", 404},
		{"GET", "/files/tones/missing.json", 404},
		{"DELETE", "/files/tones/missing.json", 404},
	}
	for _, c := range cases {
		if got := call(t, server, c.method, c.path, testKey, "", nil); got.status != c.status || got.body != "" {
			t.Errorf("%s %s: got %d %q, want %d", c.method, c.path, got.status, got.body, c.status)
		}
	}
}

func TestHostIgnoresAQueryAsTheAppDoes(t *testing.T) {
	server, _, _ := newTestServer(t)
	if got := call(t, server, "GET", "/index.json?since=1", testKey, "", nil); got.status != 200 {
		t.Errorf("got %d", got.status)
	}
}

func TestModifiedHeaderIsReadAsStrtollDoes(t *testing.T) {
	for text, want := range map[string]int64{"1794700900000": 1794700900000, "": 0, "abc": 0, "12abc": 12, " 7": 7, "-5": -5} {
		if got := leadingInt(text); got != want {
			t.Errorf("leadingInt(%q) = %d, want %d", text, got, want)
		}
	}
}

func TestAWriteWithoutAModificationTimeKeepsTheTimeOfWriting(t *testing.T) {
	server, library, _ := newTestServer(t)
	if got := call(t, server, "PUT", "/files/tones/a.json", testKey, "{}", nil); got.status != 204 {
		t.Fatalf("got %+v", got)
	}
	info, err := os.Stat(filepath.Join(library.root, "tones", "a.json"))
	if err != nil || info.ModTime().Year() < 2020 {
		t.Error("expected the file with the current time")
	}
}

func TestATooLargeUploadIsRefusedAndStoresNothing(t *testing.T) {
	server, library, _ := newTestServer(t)
	request, _ := http.NewRequest("PUT", server.URL+"/files/songs/x/huge.flac", strings.NewReader("x"))
	request.Header.Set("X-Guitarrero-Key", testKey)
	request.ContentLength = largestBody + 1
	response, err := server.Client().Do(request)
	if err == nil {
		response.Body.Close()
		if response.StatusCode < 400 {
			t.Errorf("got %d", response.StatusCode)
		}
	}
	if exists(filepath.Join(library.root, "songs", "x", "huge.flac")) {
		t.Error("nothing should be stored")
	}
}
