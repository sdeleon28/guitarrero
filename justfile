# Guitarrero build recipes. Run `just` to list them.

set shell := ["bash", "-euo", "pipefail", "-c"]

# Build configuration for desktop recipes: Release or Debug
config := "Release"

# Your Apple development team, which signs the iOS app (set GUITARRERO_TEAM or: just team=XXXXXXXXXX ios-deploy)
team := env_var_or_default("GUITARRERO_TEAM", "")

# iOS build configuration
ios_config := "Release"

# A free personal team can't use an identifier another team registered: set GUITARRERO_BUNDLE_ID to one of your own
bundle_id := env_var_or_default("GUITARRERO_BUNDLE_ID", "com.sdeleon.guitarrero")
desktop_dir := "build/macos"
ios_dir := "build/ios"
mac_app := desktop_dir / "app/Guitarrero_artefacts" / config / "Guitarrero.app"
ios_app := ios_dir / "app/Guitarrero_artefacts" / ios_config / "Guitarrero.app"

# List the available recipes
default:
    @just --list --unsorted

# Fetch JUCE, the Neural Amp Modeler engine and Eigen
setup:
    git submodule update --init --depth 1 third_party/JUCE
    git submodule update --init third_party/NeuralAmpModelerCore
    git -C third_party/NeuralAmpModelerCore submodule update --init --depth 1 Dependencies/eigen

# Configure the desktop build (app + tests)
configure:
    cmake -S . -B {{desktop_dir}} -G Ninja -DCMAKE_BUILD_TYPE={{config}}

# Build the macOS app and the tests
build: _configured
    cmake --build {{desktop_dir}}

# Build and run the unit tests (optionally only those whose name contains FILTER)
test filter="": _configured
    cmake --build {{desktop_dir}} --target guitarrero_tests
    {{desktop_dir}}/tests/guitarrero_tests {{ if filter == "" { "" } else { "'" + filter + "'" } }}

# Build and run the app-level tests: library files, sync over the network, the controller
test-app filter="": _configured
    cmake --build {{desktop_dir}} --target guitarrero_app_tests
    {{desktop_dir}}/app/guitarrero_app_tests_artefacts/{{config}}/guitarrero_app_tests {{ if filter == "" { "" } else { "'" + filter + "'" } }}

# Build and run the plugin's tests: its state, macro knobs and link to the library
test-plugin filter="": _configured
    cmake --build {{desktop_dir}} --target guitarrero_plugin_tests
    {{desktop_dir}}/app/guitarrero_plugin_tests_artefacts/{{config}}/guitarrero_plugin_tests {{ if filter == "" { "" } else { "'" + filter + "'" } }}

# Build the tone builder plugin (VST3 and AU) and put it where DAWs look for plugins
plugin-install: _configured
    cmake --build {{desktop_dir}} --target GuitarreroTone_VST3 GuitarreroTone_AU
    mkdir -p "$HOME/Library/Audio/Plug-Ins/VST3" "$HOME/Library/Audio/Plug-Ins/Components"
    rm -rf "$HOME/Library/Audio/Plug-Ins/VST3/Guitarrero Tone.vst3" "$HOME/Library/Audio/Plug-Ins/Components/Guitarrero Tone.component"
    cp -R "{{desktop_dir}}/plugin/GuitarreroTone_artefacts/{{config}}/VST3/Guitarrero Tone.vst3" "$HOME/Library/Audio/Plug-Ins/VST3/"
    cp -R "{{desktop_dir}}/plugin/GuitarreroTone_artefacts/{{config}}/AU/Guitarrero Tone.component" "$HOME/Library/Audio/Plug-Ins/Components/"
    codesign --force --deep --sign - "$HOME/Library/Audio/Plug-Ins/VST3/Guitarrero Tone.vst3" "$HOME/Library/Audio/Plug-Ins/Components/Guitarrero Tone.component"
    @echo "installed Guitarrero Tone; rescan plugins in your DAW"

# Build and launch the macOS app
run: _configured
    cmake --build {{desktop_dir}} --target Guitarrero
    open {{mac_app}}

# Render one screen (play, mix, song, setlists, tones, tuner, settings) to a PNG without opening a window
snapshot file="build/ui.png" screen="play": _configured
    cmake --build {{desktop_dir}} --target Guitarrero
    {{mac_app}}/Contents/MacOS/Guitarrero --snapshot {{file}} --screen {{screen}}
    @echo "wrote {{file}}"

# Start the real app on the real audio device for a few seconds, silent, and report how it ran
smoke: _configured
    cmake --build {{desktop_dir}} --target Guitarrero
    {{mac_app}}/Contents/MacOS/Guitarrero --smoke-test

# Generate the Xcode project for iOS
ios-configure:
    @test -n "{{team}}" || (echo "set GUITARRERO_TEAM to your Apple development team ID (Xcode > Settings > Accounts)" && exit 1)
    env -u SDKROOT cmake -S . -B {{ios_dir}} -G Xcode \
        -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_OSX_SYSROOT=iphoneos \
        -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 \
        -DGUITARRERO_BUILD_TESTS=OFF \
        -DGUITARRERO_DEVELOPMENT_TEAM={{team}} \
        -DGUITARRERO_BUNDLE_ID={{bundle_id}}

# Build the iOS app for the connected device
ios-build: _ios_configured
    env -u SDKROOT xcodebuild -project {{ios_dir}}/Guitarrero.xcodeproj -target Guitarrero -configuration {{ios_config}} \
        -destination "id=$(just _device)" -allowProvisioningUpdates build \
        | (grep -E "error:|warning: unable|BUILD|Signing Identity|Provisioning Profile" || true)
    @test -d {{ios_app}} || (echo "build failed: {{ios_app}} is missing" && exit 1)

# Build and install on the connected iPhone
ios-deploy: ios-build
    xcrun devicectl device install app --device "$(just _device)" {{ios_app}}

# Build, install and launch on the connected iPhone
ios-run: ios-deploy
    xcrun devicectl device process launch --device "$(just _device)" --terminate-existing {{bundle_id}}

# Launch on the iPhone with the console attached (Ctrl-C to detach)
ios-console:
    xcrun devicectl device process launch --device "$(just _device)" --console --terminate-existing {{bundle_id}}

# Open the iOS project in Xcode
ios-xcode: _ios_configured
    open {{ios_dir}}/Guitarrero.xcodeproj

server_bin := desktop_dir / "app/guitarrero-server_artefacts" / config / "guitarrero-server"
server_agent := env_var('HOME') / "Library/LaunchAgents/com.sdeleon.guitarrero-server.plist"

# Run the tone server in this terminal: it serves the library to the app on other devices (Ctrl-C stops it)
server *args: _configured
    cmake --build {{desktop_dir}} --target guitarrero-server
    {{server_bin}} {{args}}

# Have the tone server start by itself whenever you log in to this Mac (undo with `just server-uninstall`)
server-install: _configured
    cmake --build {{desktop_dir}} --target guitarrero-server
    mkdir -p "$HOME/Library/Application Support/Guitarrero" "$HOME/Library/Logs"
    cp {{server_bin}} "$HOME/Library/Application Support/Guitarrero/guitarrero-server"
    printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' '<plist version="1.0"><dict>' '<key>Label</key><string>com.sdeleon.guitarrero-server</string>' "<key>ProgramArguments</key><array><string>$HOME/Library/Application Support/Guitarrero/guitarrero-server</string></array>" '<key>RunAtLoad</key><true/><key>KeepAlive</key><true/>' "<key>StandardOutPath</key><string>$HOME/Library/Logs/guitarrero-server.log</string>" "<key>StandardErrorPath</key><string>$HOME/Library/Logs/guitarrero-server.log</string>" '</dict></plist>' > "{{server_agent}}"
    launchctl unload "{{server_agent}}" 2>/dev/null || true
    launchctl load "{{server_agent}}"
    @sleep 1 && echo "running; address and pairing code:" && tail -5 "$HOME/Library/Logs/guitarrero-server.log"

# Stop the tone server from starting at login
server-uninstall:
    launchctl unload "{{server_agent}}" 2>/dev/null || true
    rm -f "{{server_agent}}"

# Run the Go tone server in this terminal, e.g. `just server-go --port 7356` (Ctrl-C stops it)
server-go *args:
    cd server-go && go build -o ../build/guitarrero-server-go .
    build/guitarrero-server-go {{args}}

# Run the Go tone server's tests, including the comparison with the app's server, which it builds first
test-server-go: _configured
    cmake --build {{desktop_dir}} --target guitarrero-server
    cd server-go && GUITARRERO_CPP_SERVER="$PWD/../{{server_bin}}" go test ./...

# Prepare songs for the library, e.g. `just prep bitwig ~/Music/Guitarrero/bitwig/Set.json --stems ~/bounces` (run `just prep --help`)
prep *args:
    cd tools && python3 -m guitarrero_prep {{args}}

# Run the song preparation tool's tests (needs numpy, soundfile and pytest)
prep-test:
    cd tools && python3 -m pytest tests -q

# Regenerate the processed cabinet impulse responses (needs numpy + scipy)
cabs:
    python3 tools/prepare_cabs.py

# Redraw the app icon (needs Pillow + numpy)
icon:
    python3 tools/make_icon.py

# Delete all build output
clean:
    rm -rf build

_configured:
    @test -f {{desktop_dir}}/build.ninja || just config={{config}} configure

_ios_configured:
    @grep -qx "GUITARRERO_DEVELOPMENT_TEAM:STRING={{team}}" {{ios_dir}}/CMakeCache.txt 2>/dev/null \
        && grep -qx "GUITARRERO_BUNDLE_ID:STRING={{bundle_id}}" {{ios_dir}}/CMakeCache.txt \
        || just team={{team}} bundle_id={{bundle_id}} ios-configure

# UDID of the single connected device (override with GUITARRERO_DEVICE)
_device:
    #!/usr/bin/env bash
    set -euo pipefail
    if [ -n "${GUITARRERO_DEVICE:-}" ]; then echo "$GUITARRERO_DEVICE"; exit 0; fi
    json="$(mktemp)"
    xcrun devicectl list devices --json-output "$json" > /dev/null 2>&1
    python3 - "$json" <<'PY'
    import json, sys
    devices = json.load(open(sys.argv[1]))["result"]["devices"]
    devices = [d for d in devices if d.get("connectionProperties", {}).get("tunnelState") != "unavailable"]
    if len(devices) != 1:
        sys.exit("Expected exactly one connected device, found %d. Set GUITARRERO_DEVICE to its UDID." % len(devices))
    print(devices[0]["hardwareProperties"]["udid"])
    PY
    rm -f "$json"

droplet := env_var_or_default("GUITARRERO_DROPLET", "deploy@guitarrero.live")
droplet_key := env_var_or_default("GUITARRERO_DROPLET_KEY", "~/.ssh/guitarrero_do")

# Build the Go tone server for Linux and install it on the droplet behind Caddy (see deploy/)
deploy-server:
    mkdir -p build/deploy
    cd server-go && GOOS=linux GOARCH=amd64 CGO_ENABLED=0 go build -trimpath -o ../build/deploy/guitarrero-server .
    cp deploy/guitarrero-server.service deploy/Caddyfile deploy/setup.sh build/deploy/
    ssh -i {{droplet_key}} {{droplet}} 'rm -rf /tmp/guitarrero-deploy && mkdir /tmp/guitarrero-deploy'
    scp -i {{droplet_key}} build/deploy/* {{droplet}}:/tmp/guitarrero-deploy/
    ssh -i {{droplet_key}} {{droplet}} 'sudo bash /tmp/guitarrero-deploy/setup.sh'

# Make a new access key for the droplet's server and restart it (the key is shown only once)
droplet-new-key:
    ssh -i {{droplet_key}} {{droplet}} 'sudo -u guitarrero /usr/local/bin/guitarrero-server new-key --library /mnt/guitarrero_library/library && sudo systemctl restart guitarrero-server'
