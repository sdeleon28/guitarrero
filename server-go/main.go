// guitarrero-server (Go): serves a Guitarrero library to the app on other
// devices, speaking the same protocol as the app's own server (server/Main.cpp)
// on Go's standard HTTP server. See docs/library-format.md.
//
//	guitarrero-server [--library <folder>] [--port <number>] [--code <six digits>]
//	                  [--listen <address>] [--name <device name>]
//	guitarrero-server new-key [--library <folder>]
//	guitarrero-server forget-key [--library <folder>]
//
// On the home network devices send the six-digit pairing code. A server on
// the internet takes an access key instead, made by new-key and shown once;
// while it has one, the pairing code no longer works. forget-key goes back to
// the pairing code.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"
)

const defaultPort = 7355

func defaultLibrary() string {
	home, err := os.UserHomeDir()
	if err != nil {
		return "Guitarrero"
	}
	return filepath.Join(home, "Music", "Guitarrero")
}

func defaultName() string {
	name, err := os.Hostname()
	if err != nil || name == "" {
		return "Guitarrero server"
	}
	return strings.TrimSuffix(name, ".local")
}

func main() {
	if len(os.Args) > 1 && (os.Args[1] == "new-key" || os.Args[1] == "forget-key") {
		os.Exit(manageKey(os.Args[1], os.Args[2:]))
	}

	library := flag.String("library", defaultLibrary(), "library folder to serve")
	port := flag.Int("port", defaultPort, "port to listen on")
	code := flag.String("code", "", "pairing code to require, six digits (kept with the library)")
	listen := flag.String("listen", "", "address to listen on (default: every interface)")
	name := flag.String("name", defaultName(), "name devices show for this server")
	flag.Parse()

	log.SetFlags(log.LstdFlags)

	lib, err := NewLibrary(*library, *name)
	if err != nil {
		log.Fatalf("Could not open the library %s: %v", *library, err)
	}

	// The pairing code is kept with the library, where the app's server keeps
	// it too, so devices stay paired whichever server runs.
	settings, err := loadSettings(filepath.Join(lib.privateFolder(), "server.settings"))
	if err != nil {
		log.Fatal(err)
	}
	key, err := settings.pairingCode(*code)
	if err != nil {
		log.Fatalf("Could not keep the pairing code: %v", err)
	}

	handler := &Handler{Library: lib, Key: key, AccessKeyHash: settings.accessKeyHash(),
		Changed: func() { log.Print("library updated by a device") }}
	server := &http.Server{
		Addr:              net.JoinHostPort(*listen, strconv.Itoa(*port)),
		Handler:           logged(handler),
		ReadHeaderTimeout: 15 * time.Second,
		IdleTimeout:       60 * time.Second,
		MaxHeaderBytes:    16 << 10,
	}

	listener, err := net.Listen("tcp", server.Addr)
	if err != nil {
		fmt.Fprintf(os.Stderr, "Could not listen on %s: %v. Is another guitarrero-server, or an old copy of the app, already running?\n", server.Addr, err)
		os.Exit(1)
	}

	fmt.Printf("Serving %s\n", lib.root)
	if handler.AccessKeyHash != "" {
		fmt.Println("Access key:   required (the one new-key showed; run new-key again to replace it)")
	} else {
		fmt.Printf("Pairing code: %s\n", key)
	}
	for _, address := range addresses(*listen) {
		if *port != defaultPort {
			address += ":" + strconv.Itoa(*port)
		}
		fmt.Printf("Address:      %s\n", address)
	}
	fmt.Println("Enter an address and the code under Settings > Tone server in Guitarrero. Ctrl-C stops the server.")

	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGINT, syscall.SIGTERM)
	go func() {
		<-stop
		ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
		defer cancel()
		_ = server.Shutdown(ctx)
	}()

	if err := server.Serve(listener); err != nil && !errors.Is(err, http.ErrServerClosed) {
		log.Fatal(err)
	}
	fmt.Println("Stopped.")
}

// manageKey runs new-key or forget-key on a library's settings.
func manageKey(command string, arguments []string) int {
	flags := flag.NewFlagSet(command, flag.ExitOnError)
	library := flags.String("library", defaultLibrary(), "library folder whose server this is")
	_ = flags.Parse(arguments)

	settings, err := loadSettings(filepath.Join(*library, ".guitarrero", "server.settings"))
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		return 1
	}

	if command == "forget-key" {
		if err := settings.forgetAccessKey(); err != nil {
			fmt.Fprintln(os.Stderr, err)
			return 1
		}
		fmt.Println("The access key no longer works; devices pair with the code again. Restart the server.")
		return 0
	}

	key, err := settings.newAccessKey()
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		return 1
	}
	fmt.Printf("Access key: %s\n\n", key)
	fmt.Println("Enter it under Settings > Tone server on each device, with the address starting with https://.")
	fmt.Println("It is shown only this once; the server keeps only a hash of it. Any earlier key and the")
	fmt.Println("pairing code no longer work. Restart the server for it to take effect.")
	return 0
}

// addresses lists where devices can reach this server, most convenient first.
func addresses(listen string) []string {
	if listen != "" {
		return []string{listen}
	}
	var result []string
	if name := defaultName(); name != "" {
		result = append(result, name+".local")
	}
	interfaceAddresses, _ := net.InterfaceAddrs()
	for _, address := range interfaceAddresses {
		if ip, ok := address.(*net.IPNet); ok && !ip.IP.IsLoopback() && ip.IP.To4() != nil {
			result = append(result, ip.IP.String())
		}
	}
	return result
}
