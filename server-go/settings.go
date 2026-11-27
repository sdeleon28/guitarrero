package main

import (
	"crypto/rand"
	"encoding/xml"
	"fmt"
	"math/big"
	"os"
	"path/filepath"
)

// settings is the server's settings file, .guitarrero/server.settings: a JUCE
// PropertiesFile, which the app's server writes too:
//
//	<PROPERTIES>
//	  <VALUE name="pairingCode" val="123456"/>
//	</PROPERTIES>
//
// Values this server does not know are kept as they are.
type settings struct {
	path   string
	values []propertyValue
}

type propertiesFile struct {
	XMLName xml.Name        `xml:"PROPERTIES"`
	Values  []propertyValue `xml:"VALUE"`
}

type propertyValue struct {
	Name  string `xml:"name,attr"`
	Value string `xml:"val,attr"`
}

func loadSettings(path string) (*settings, error) {
	s := &settings{path: path}
	data, err := os.ReadFile(path)
	if os.IsNotExist(err) {
		return s, nil
	}
	if err != nil {
		return nil, err
	}
	var properties propertiesFile
	if err := xml.Unmarshal(data, &properties); err != nil {
		return nil, fmt.Errorf("%s is not a settings file: %w", path, err)
	}
	s.values = properties.Values
	return s, nil
}

func (s *settings) get(name string) string {
	for _, value := range s.values {
		if value.Name == name {
			return value.Value
		}
	}
	return ""
}

// set changes a value, removing it when empty, and saves the file when that
// changed anything.
func (s *settings) set(name, value string) error {
	if s.get(name) == value {
		return nil
	}
	kept := s.values[:0]
	for _, existing := range s.values {
		if existing.Name != name {
			kept = append(kept, existing)
		}
	}
	s.values = kept
	if value != "" {
		s.values = append(s.values, propertyValue{Name: name, Value: value})
	}

	data, err := xml.MarshalIndent(propertiesFile{Values: s.values}, "", "  ")
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(s.path), 0o755); err != nil {
		return err
	}
	data = append([]byte("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n"), append(data, '\n')...)
	if err := writeAtomically(s.path, data); err != nil {
		return err
	}
	return os.Chmod(s.path, 0o600)
}

// pairingCode returns the code devices on the home network must send:
// requested when it is six characters long, as the app's server takes it,
// else the one already kept, else a new random six-digit one.
func (s *settings) pairingCode(requested string) (string, error) {
	code := s.get("pairingCode")
	if len(requested) == 6 {
		code = requested
	} else if len(code) != 6 {
		n, err := rand.Int(rand.Reader, big.NewInt(900000))
		if err != nil {
			return "", err
		}
		code = fmt.Sprint(100000 + n.Int64())
	}
	return code, s.set("pairingCode", code)
}

// accessKeyHash is the hash of the access key devices must send, or "" when
// the server has none and takes the pairing code.
func (s *settings) accessKeyHash() string { return s.get("accessKeyHash") }

// newAccessKey makes a new access key, keeps its hash in place of any earlier
// one, which stops working, and returns the key to be shown once.
func (s *settings) newAccessKey() (string, error) {
	key, err := newAccessKey()
	if err != nil {
		return "", err
	}
	return key, s.set("accessKeyHash", accessKeyHash(key))
}

// forgetAccessKey goes back to the pairing code.
func (s *settings) forgetAccessKey() error { return s.set("accessKeyHash", "") }

// pairingCode returns the pairing code kept in the settings file at path,
// as settings.pairingCode does.
func pairingCode(path, requested string) (string, error) {
	s, err := loadSettings(path)
	if err != nil {
		return "", err
	}
	return s.pairingCode(requested)
}
