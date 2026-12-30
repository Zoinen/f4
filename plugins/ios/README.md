# iPhone filesystem

The built-in **iOS** drive discovers iPhone and iPad devices through the
platform Apple mobile-device service. On macOS it also discovers paired
devices on the local network through Xcode's CoreDevice tools. Open **iOS**
from the panel drive menu and select a trusted device.

- **Media** is the device's writable AFC media export. Reads and writes stream
  directly, and random-access reads use native AFC seek operations.
- **Applications** lists user applications. f4 first requests the complete
  developer container or the Documents export with House Arrest. iOS decides
  which applications are accessible; f4 does not bypass that decision.
- **App Groups** uses the iOS 17.4+ CoreDevice FileService and is read-only.
- **Crash Reports** uses the classic crash-report AFC service when available,
  with a read-only CoreDevice fallback.

Apple exposes only specific service domains. Application access depends on code
signing, File Sharing, pairing, and sandbox policy.

## Wireless devices on macOS

With Xcode selected as the active developer directory, f4 checks
`devicectl list devices` for paired physical iPhones and iPads on the local
network. This works while an iPad is a Sidecar display. Pair the device in
Xcode first and unlock it when opening a new connection.

For a CoreDevice-only connection, f4 requests the device's
[DeviceFS mount](https://developer.apple.com/documentation/xcode/interacting-with-devices-using-the-command-line)
on demand. Browse and copy out of **[Applications]**, **[App Groups]**, and
**[Crash Reports]** where available. Application paths use bundle identifiers,
for example `ios://iPad/[Applications]/com.example.app/Documents`. The plugin
keeps these views read-only and leaves the shared tunnel and mount intact.
The Photos library (`DCIM`) and arbitrary Files locations are outside these
exports.

Each device appears once. For working connections f4 prefers USB, then
usbmuxd over Wi-Fi, then CoreDevice. The first two can provide the regular
AFC media export. Missing Xcode or a failed wireless scan leaves usbmuxd
discovery available.

## Device nicknames

Select an iPhone or iPad in the iOS drive and press **Shift+F6**. The name
appears in the list and in paths such as `ios://Work tablet/DCIM`. F4 saves it
locally in `ios-device-names.json` in the active profile. It follows the
device across USB and Wi-Fi connections without changing its Apple settings.
The original device name still works in paths when unambiguous.

## Device paths

Public paths include the device name, for example
`ios://Alexander's iPhone/DCIM/100APPLE/IMG_0007.JPG`. These paths can be
reopened through f4's path input; directory navigation, clipboard paths, and
file operations use the same address. Reserved filename delimiters are
percent-escaped. Application and group exports retain their selector prefix.
Duplicate device names include their UDID to avoid selecting the wrong device.
Native AFC/CoreDevice requests still receive export-relative POSIX paths;
connection pooling continues to use the stable device identity.

## Requirements

- Go 1.26 or newer when building f4 from source;
- a device that has trusted this computer and is unlocked while a new service
  connection is established;
- macOS: the built-in Apple mobile-device service;
- Linux: a running `usbmuxd` service with USB permissions for the current user;
- Windows: Apple Mobile Device Support, installed by Apple Devices or iTunes.

Developer Mode is shown in the information panel but is not required for the
Media export. The embedded CoreDevice application and group access requires iOS 17.4 or
newer and a Developer Disk Image. f4 establishes its own unprivileged
userspace tunnel and mounts an already installed Developer Disk Image itself.
On macOS it first uses Xcode's system image. On other systems, or when that
image is absent, the first CoreDevice access downloads and caches the universal
image used by go-ios. Set `F4_IOS_DEVELOPER_IMAGE` to an existing Restore
directory to override that location. f4 does not unmount a shared image when it
exits, because Xcode or another debugger may still be using it.

The usbmuxd path needs no `devicectl`, `ifuse`, `go-ios`, `ios tunnel` daemon,
kernel TUN interface, or separately installed command-line utility. On iOS 26.5.x Apple has
a device-side FileService regression that rejects container paths (Apple's
`devicectl` is affected for app groups as well); f4 leaves **App Groups**
visible but disables entry and skips CoreDevice application fallback on that
OS line.

The currently documented FileService directory response contains names but no
portable size, timestamp, or symlink metadata. CoreDevice views therefore use
directory probes for navigation and materialize an opened file into a private
temporary file for accurate random access. AFC and House Arrest views retain
their full native metadata and do not need this fallback.

USB is preferred when the same UDID is visible over both USB and Wi-Fi. One AFC
metadata connection and a small transfer pool are reused per mounted domain;
idle sessions are bounded and released when f4 exits.

## Real-device test

On macOS, run the read-only wireless test from the repository root with the
device name. Optionally set `F4_IOS_TEST_WIRELESS_FILE` to a device-relative
file path such as `[Applications]/com.example.app/Documents/example.txt`
to reopen its directory by URI and verify a read.

```sh
F4_IOS_TEST_WIRELESS=iPad CGO_ENABLED=0 go test -count=1 -run TestWirelessDeviceIntegration -v github.com/unxed/f4/plugins/ios
```

The integration test is opt-in. It mutates only a unique temporary child of the
Media export and removes that child during cleanup:

```powershell
$env:F4_IOS_TEST_UDID = "your-device-udid"
go test -run TestIOSDeviceIntegration -v ./plugins/ios
```

Without `F4_IOS_TEST_UDID`, the test is skipped. To additionally open one
application container read-only, set its exact bundle identifier:

```powershell
$env:F4_IOS_TEST_APP_BUNDLE = "com.example.app"
go test -run TestIOSDeviceIntegration -v ./plugins/ios
```

To exercise the embedded iOS 17.4+ CoreDevice userspace tunnel directly, set
`F4_IOS_TEST_CORE_BUNDLE` to an installed application bundle identifier. This
probe only lists the exported root:

```powershell
$env:F4_IOS_TEST_CORE_BUNDLE = "com.example.app"
go test -run TestIOSDeviceIntegration -v ./plugins/ios
```

Alternatively, set `F4_IOS_TEST_CORE_CRASH=1` to list the system crash-log
domain through CoreDevice instead of an application domain.

The native usbmuxd transport and embedded CoreDevice integration use the MIT-licensed
[go-ios](https://github.com/danielpaulus/go-ios) Go module. The AFC client in
this directory is embedded and protocol-native.
See [LICENSE.go-ios](LICENSE.go-ios) for the upstream notice.
