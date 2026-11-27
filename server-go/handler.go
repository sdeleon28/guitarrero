package main

import (
	"crypto/subtle"
	"encoding/json"
	"errors"
	"io"
	"io/fs"
	"log"
	"net/http"
	"strconv"
	"strings"
	"time"
)

// largestBody is the most a request may carry, as in the app's server.
const largestBody = 512 << 20

// Handler answers the sync protocol of docs/library-format.md exactly as
// handleSyncRequest in core/src/Sync.cpp does: same paths, statuses, bodies
// and headers, so the app cannot tell the two servers apart.
type Handler struct {
	Library *Library

	// Key is the six-digit pairing code devices on the home network send.
	Key string

	// AccessKeyHash, when set, is the hash of the access key devices must
	// send instead (see accesskey.go), and the pairing code is refused: a
	// server with an access key is one on the internet.
	AccessKeyHash string

	// Changed is called after a device has stored or removed a file.
	Changed func()
}

func plain(w http.ResponseWriter, status int, text string) {
	if text != "" {
		w.Header().Set("Content-Type", "text/plain; charset=utf-8")
	}
	// Every answer carries its length, as the app's server's do, except a 204,
	// which may not (RFC 9110); the app reads a missing length as none.
	w.Header().Set("Content-Length", strconv.Itoa(len(text)))
	w.WriteHeader(status)
	if text != "" {
		_, _ = w.Write([]byte(text))
	}
}

func (h *Handler) authorised(r *http.Request) bool {
	// The key travels in the header the pairing code always has, so the
	// protocol is the same either way.
	given := r.Header.Get("X-Guitarrero-Key")
	if h.AccessKeyHash != "" {
		return matchesAccessKey(given, h.AccessKeyHash)
	}
	return h.Key != "" && subtle.ConstantTimeCompare([]byte(given), []byte(h.Key)) == 1
}

func (h *Handler) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if !h.authorised(r) {
		plain(w, http.StatusUnauthorized, "Wrong pairing code.")
		return
	}

	// The path as the app's server sees it: percent-decoded, without the
	// leading slash or a query.
	path := strings.TrimPrefix(r.URL.Path, "/")

	if path == "index.json" {
		if r.Method != http.MethodGet {
			plain(w, http.StatusMethodNotAllowed, "")
			return
		}
		h.serveIndex(w)
		return
	}

	const filesPrefix = "files/"
	if !strings.HasPrefix(path, filesPrefix) {
		plain(w, http.StatusNotFound, "")
		return
	}
	path = strings.TrimPrefix(path, filesPrefix)
	if !isSyncPath(path) {
		plain(w, http.StatusBadRequest, "Not a library path.")
		return
	}

	switch r.Method {
	case http.MethodGet:
		h.serveFile(w, path)
	case http.MethodPut:
		h.storeFile(w, r, path)
	case http.MethodDelete:
		if err := h.Library.Remove(path); err != nil {
			plain(w, http.StatusNotFound, "")
			return
		}
		plain(w, http.StatusNoContent, "")
		h.changed()
	default:
		plain(w, http.StatusMethodNotAllowed, "")
	}
}

func (h *Handler) serveIndex(w http.ResponseWriter) {
	index, err := h.Library.Index()
	if err != nil {
		plain(w, http.StatusInternalServerError, "The library could not be read.")
		return
	}
	body, err := json.Marshal(index)
	if err != nil {
		plain(w, http.StatusInternalServerError, "The library could not be read.")
		return
	}
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Content-Length", strconv.Itoa(len(body)))
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(body)
}

func (h *Handler) serveFile(w http.ResponseWriter, path string) {
	file, info, err := h.Library.Open(path)
	if err != nil {
		plain(w, http.StatusNotFound, "")
		return
	}
	defer file.Close()

	// Always a Content-Length, never chunked: the app reads exactly that many bytes.
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("X-Guitarrero-Modified", strconv.FormatInt(millis(info.ModTime()), 10))
	w.Header().Set("Content-Length", strconv.FormatInt(info.Size(), 10))
	w.WriteHeader(http.StatusOK)
	_, _ = io.Copy(w, file)
}

func (h *Handler) storeFile(w http.ResponseWriter, r *http.Request, path string) {
	if r.ContentLength > largestBody {
		plain(w, http.StatusRequestEntityTooLarge, "")
		return
	}
	body := http.MaxBytesReader(w, r.Body, largestBody)
	if err := h.Library.Write(path, body, leadingInt(r.Header.Get("X-Guitarrero-Modified"))); err != nil {
		var tooLarge *http.MaxBytesError
		if errors.As(err, &tooLarge) {
			plain(w, http.StatusRequestEntityTooLarge, "")
			return
		}
		if !errors.Is(err, fs.ErrInvalid) {
			log.Printf("could not store %s: %v", path, err)
		}
		plain(w, http.StatusInternalServerError, "")
		return
	}
	plain(w, http.StatusNoContent, "")
	h.changed()
}

func (h *Handler) changed() {
	if h.Changed != nil {
		h.Changed()
	}
}

// leadingInt reads a number the way strtoll does: optional spaces and sign,
// then digits up to the first that is not; 0 when there are none.
func leadingInt(text string) int64 {
	text = strings.TrimLeft(text, " \t")
	end := 0
	if end < len(text) && (text[end] == '-' || text[end] == '+') {
		end++
	}
	for end < len(text) && text[end] >= '0' && text[end] <= '9' {
		end++
	}
	value, err := strconv.ParseInt(text[:end], 10, 64)
	if err != nil {
		return 0
	}
	return value
}

// logged writes a line per request: who, what, how it went and how long it took.
func logged(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		started := time.Now()
		recorder := &statusRecorder{ResponseWriter: w, status: http.StatusOK}
		next.ServeHTTP(recorder, r)
		log.Printf("%s %s %s %d %s", r.RemoteAddr, r.Method, r.URL.Path, recorder.status,
			time.Since(started).Round(time.Millisecond))
	})
}

type statusRecorder struct {
	http.ResponseWriter
	status int
}

func (s *statusRecorder) WriteHeader(status int) {
	s.status = status
	s.ResponseWriter.WriteHeader(status)
}
