package main

import (
	"crypto/rand"
	"encoding/xml"
	"fmt"
	"math/big"
	"os"
	"path/filepath"
)

// The settings file is a JUCE PropertiesFile, which the app's server writes:
//
//	<PROPERTIES>
//	  <VALUE name="pairingCode" val="123456"/>
//	</PROPERTIES>
type propertiesFile struct {
	XMLName xml.Name        `xml:"PROPERTIES"`
	Values  []propertyValue `xml:"VALUE"`
}

type propertyValue struct {
	Name  string `xml:"name,attr"`
	Value string `xml:"val,attr"`
}

// pairingCode returns the code devices must send, kept in the settings file
// at path: requested when it is six characters long, as the app's server
// takes it, else the one already kept, else a new random six-digit one.
// Other values in the file are left as they are.
func pairingCode(path, requested string) (string, error) {
	var properties propertiesFile
	if data, err := os.ReadFile(path); err == nil {
		if err := xml.Unmarshal(data, &properties); err != nil {
			return "", fmt.Errorf("%s is not a settings file: %w", path, err)
		}
	}

	index := -1
	for i, value := range properties.Values {
		if value.Name == "pairingCode" {
			index = i
		}
	}
	kept := ""
	if index >= 0 {
		kept = properties.Values[index].Value
	}

	code := kept
	if len(requested) == 6 {
		code = requested
	} else if len(code) != 6 {
		n, err := rand.Int(rand.Reader, big.NewInt(900000))
		if err != nil {
			return "", err
		}
		code = fmt.Sprint(100000 + n.Int64())
	}
	if code == kept {
		return code, nil
	}

	if index >= 0 {
		properties.Values[index].Value = code
	} else {
		properties.Values = append(properties.Values, propertyValue{Name: "pairingCode", Value: code})
	}
	data, err := xml.MarshalIndent(properties, "", "  ")
	if err != nil {
		return "", err
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		return "", err
	}
	data = append([]byte("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n"), append(data, '\n')...)
	return code, os.WriteFile(path, data, 0o600)
}
