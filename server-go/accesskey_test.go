package main

import (
	"net/http/httptest"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

func TestAnAccessKeyIsFiveGroupsOfFiveUnambiguousCharacters(t *testing.T) {
	shape := regexp.MustCompile(`^[` + accessKeyAlphabet + `]{5}(-[` + accessKeyAlphabet + `]{5}){4}$`)
	seen := map[string]bool{}
	for i := 0; i < 200; i++ {
		key, err := newAccessKey()
		if err != nil {
			t.Fatal(err)
		}
		if !shape.MatchString(key) {
			t.Fatalf("unexpected key %q", key)
		}
		if strings.ContainsAny(key, "0o1li") {
			t.Fatalf("%q has a look-alike character", key)
		}
		if seen[key] {
			t.Fatal("keys repeat")
		}
		seen[key] = true
	}
}

func TestAKeyMatchesHoweverItIsTyped(t *testing.T) {
	kept := accessKeyHash("abcde-fghjk-mnpqr-stuvw-xyz23")
	for _, typed := range []string{"abcde-fghjk-mnpqr-stuvw-xyz23", "ABCDE-FGHJK-MNPQR-STUVW-XYZ23",
		"abcdefghjkmnpqrstuvwxyz23", " abcde fghjk mnpqr stuvw xyz23 "} {
		if !matchesAccessKey(typed, kept) {
			t.Errorf("%q should match", typed)
		}
	}
	for _, typed := range []string{"", "-", "abcde-fghjk-mnpqr-stuvw-xyz24", "abcde-fghjk-mnpqr-stuvw", kept} {
		if matchesAccessKey(typed, kept) {
			t.Errorf("%q should not match", typed)
		}
	}
	if matchesAccessKey("anything", "") {
		t.Error("nothing matches when no key is kept")
	}
}

func TestOnlyTheHashOfANewKeyIsKeptAndItReplacesTheLastOne(t *testing.T) {
	path := filepath.Join(t.TempDir(), "server.settings")
	_ = os.WriteFile(path, []byte(`<PROPERTIES><VALUE name="hosting" val="1"/><VALUE name="pairingCode" val="482913"/></PROPERTIES>`), 0o644)

	s, err := loadSettings(path)
	if err != nil {
		t.Fatal(err)
	}
	first, err := s.newAccessKey()
	if err != nil {
		t.Fatal(err)
	}
	data, _ := os.ReadFile(path)
	if strings.Contains(string(data), first) || strings.Contains(string(data), normalisedKey(first)) {
		t.Error("the key itself must not be written down")
	}
	if !strings.Contains(string(data), `name="pairingCode" val="482913"`) || !strings.Contains(string(data), `name="hosting" val="1"`) {
		t.Errorf("other values should stay: %s", data)
	}
	if info, _ := os.Stat(path); info.Mode().Perm() != 0o600 {
		t.Errorf("the settings should be readable by the server's user only, got %v", info.Mode().Perm())
	}

	second, _ := s.newAccessKey()
	reloaded, _ := loadSettings(path)
	if !matchesAccessKey(second, reloaded.accessKeyHash()) || matchesAccessKey(first, reloaded.accessKeyHash()) {
		t.Error("the new key should replace the old one")
	}

	if err := reloaded.forgetAccessKey(); err != nil {
		t.Fatal(err)
	}
	if again, _ := loadSettings(path); again.accessKeyHash() != "" || again.get("pairingCode") != "482913" {
		t.Error("forgetting the key should go back to the pairing code")
	}
}

func TestAServerWithAnAccessKeyTakesOnlyTheKey(t *testing.T) {
	library := newTestLibrary(t)
	put(t, library.root, "tones/lead.json", "{lead}", 0)
	key, _ := newAccessKey()
	server := httptest.NewServer(&Handler{Library: library, Key: testKey, AccessKeyHash: accessKeyHash(key)})
	t.Cleanup(server.Close)

	if got := call(t, server, "GET", "/index.json", key, "", nil); got.status != 200 {
		t.Errorf("the key should be taken, got %d", got.status)
	}
	if got := call(t, server, "GET", "/files/tones/lead.json", strings.ToUpper(normalisedKey(key)), "", nil); got.status != 200 {
		t.Errorf("the key typed without dashes in capitals should be taken, got %d", got.status)
	}
	for _, wrong := range []string{testKey, "", "abcde-fghjk-mnpqr-stuvw-xyz23", accessKeyHash(key)} {
		if got := call(t, server, "GET", "/index.json", wrong, "", nil); got.status != 401 || got.body != "Wrong pairing code." {
			t.Errorf("%q should be refused, got %+v", wrong, got)
		}
	}
	if got := call(t, server, "PUT", "/files/tones/x.json", testKey, "x", nil); got.status != 401 || exists(filepath.Join(library.root, "tones", "x.json")) {
		t.Error("the pairing code must not write once a key is set")
	}
}
