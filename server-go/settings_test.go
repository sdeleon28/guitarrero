package main

import (
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

func TestThePairingCodeOfTheAppsServerIsKept(t *testing.T) {
	path := filepath.Join(t.TempDir(), "server.settings")
	written := "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<PROPERTIES>\n  <VALUE name=\"hosting\" val=\"1\"/>\n  <VALUE name=\"pairingCode\" val=\"482913\"/>\n</PROPERTIES>\n"
	if err := os.WriteFile(path, []byte(written), 0o644); err != nil {
		t.Fatal(err)
	}
	code, err := pairingCode(path, "")
	if err != nil || code != "482913" {
		t.Fatalf("got %q, %v", code, err)
	}
	if data, _ := os.ReadFile(path); string(data) != written {
		t.Error("an unchanged code should leave the file alone")
	}
}

func TestARequestedCodeReplacesTheKeptOneAndOtherValuesStay(t *testing.T) {
	path := filepath.Join(t.TempDir(), "server.settings")
	_ = os.WriteFile(path, []byte(`<PROPERTIES><VALUE name="hosting" val="1"/><VALUE name="pairingCode" val="482913"/></PROPERTIES>`), 0o644)

	if code, err := pairingCode(path, "111222"); err != nil || code != "111222" {
		t.Fatalf("got %q, %v", code, err)
	}
	if code, _ := pairingCode(path, ""); code != "111222" {
		t.Errorf("the requested code should be kept, got %q", code)
	}
	if data, _ := os.ReadFile(path); !strings.Contains(string(data), `name="hosting" val="1"`) {
		t.Errorf("other values should stay: %s", data)
	}

	// The app's server only takes a six-character code.
	if code, _ := pairingCode(path, "12"); code != "111222" {
		t.Errorf("a short code should be ignored, got %q", code)
	}
}

func TestANewLibraryGetsARandomSixDigitCode(t *testing.T) {
	path := filepath.Join(t.TempDir(), ".guitarrero", "server.settings")
	code, err := pairingCode(path, "")
	if err != nil || !regexp.MustCompile(`^[1-9][0-9]{5}$`).MatchString(code) {
		t.Fatalf("got %q, %v", code, err)
	}
	if again, _ := pairingCode(path, ""); again != code {
		t.Error("the code should survive restarts")
	}
}
