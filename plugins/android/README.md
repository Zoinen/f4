# Android filesystem

The built-in **Android** drive exposes devices already known to the local ADB
server. Open the drive from the panel drive menu and select an online row such
as `Pixel 9 (emulator-5554)`. Offline and unauthorized devices stay visible,
but cannot be opened until ADB reports the `device` state.

## Requirements

- Android 7.0 / API 24 or newer;
- USB debugging enabled and the host key authorized on the device;
- Android SDK Platform Tools installed on the host.

f4 honors `ADB_SERVER_SOCKET`, or `ANDROID_ADB_SERVER_ADDRESS` and
`ANDROID_ADB_SERVER_PORT`, with `127.0.0.1:5037` as the default. Each panel
refresh also checks local ADB server processes for their advertised sockets.
On Unix this uses the current user's process list; on Windows it uses CIM.
Servers whose command lines are inaccessible or omit the listener may require
explicit configuration. An unavailable secondary server is skipped.
If the configured local server is unavailable, f4 can start the installed
`adb` executable. Executable discovery is,
in order: `F4_ADB_PATH`, `PATH`, `ANDROID_SDK_ROOT/platform-tools`,
`ANDROID_HOME/platform-tools`, and the standard per-user SDK location
(`~/Library/Android/sdk/platform-tools` on macOS, `~/Android/Sdk/platform-tools`
on Unix, or `%LOCALAPPDATA%/Android/Sdk/platform-tools` on Windows). Platform
Tools are not downloaded or bundled.
On Windows, starting or restarting ADB runs in the background without opening
a console window.
Wireless devices that have already been connected to a discovered ADB server are
listed in exactly the same way as USB devices.

Returning from a mounted device immediately restores the panel's cached device
list and selection. ADB discovery refreshes it in the background with the normal
panel loading indicator; the fresh list replaces the snapshot when it completes.
Switching from another drive to Android immediately shows the Android panel,
including an empty list while the first discovery is still pending.

Mounted item paths are public addresses, for example
`android://Pixel 3/sdcard/DCIM/file.jpg`. The panel title uses the same address.
The Android URI provider can reopen these addresses from another filesystem;
an item address opens its containing directory and remains usable for file I/O.
Names retain spaces and apostrophes, while URI delimiters are escaped. Relative
paths and native `/sdcard/...` paths also work inside a mounted device.

A serial reported by multiple servers appears once. An online transport takes
precedence, followed by the configured server when both are online. The selected
server handles file operations and has its own FISH+ session pool and metadata
cache. Listing devices preserves active wireless connections.
Duplicate model names
use `Model (serial)` authorities (with URI escaping), independent of discovery
order; an ambiguous unsuffixed name is rejected. Serial and manager-row aliases
are also accepted when resolving a URI. Each mounted view accepts only its own
case-sensitive public authority. ADB connections and the FISH+ pool continue
to use serials, and transport requests contain device-local POSIX paths.

## Device nicknames

Select an online device in the Android drive and press **Shift+F6** to name it.
F4 uses the nickname in the list and in addresses such as
`android://Work phone/sdcard`. The mapping is saved locally in
`android-device-names.json` in the F4 configuration directory.
Identification uses the serial reported by the phone itself, so changing the
IP, wireless port, USB connection or ADB server preserves the name. Where a
hardware serial is unavailable, F4 uses the shell user's Android ID. A reset
that changes that ID requires naming the device again. If neither identifier
is available, the phone remains browsable and renaming is unavailable.

## Backend selection

One backend is selected when a device row is opened and remains fixed for that
panel session:

1. f4 starts a raw ADB shell-v2 stream and uploads the FISH+ helper in one
   verified base64 command. If that Android userspace has no compatible
   decoder, it retries the portable line bootstrap on a fresh shell.
2. The FISH+ backend is accepted only when the device shell provides working
   listing, read, and write modes.
3. If the helper is incompatible with that Android userspace, f4 opens the ADB
   Sync backend instead.

FISH+ keeps its server-side search, line indexing, delta writes, scans, duplicate
search and command jobs whenever the device tools support them. Its job scratch
directory candidates include Android's shell-writable `/data/local/tmp`.
On a FISH+ device, uploading a file (F5 onto the device) goes through ADB Sync
SEND instead of the shell: the shell reads a base64 payload one byte at a time
(f4#1761 measured about 200 KB/s on a real phone), while SEND runs at the speed
of `adb push`. A
new file gets mode 0644 like `adb push`; a regular file that is replaced keeps
its permission bits. A symlink, a directory, an unsafe path, or a Sync service
that does not answer fall back to the FISH+ writer. Reading a file (F5 off the
device) goes through ADB Sync RECV for the same reason: the shell helper
measured 1.6 MB/s against 33 MB/s of `adb pull` (f4#1761). The same cases fall
back to the FISH+ reader. Listing and every other operation stay on the FISH+
shell, and the panel info (Ctrl+L) shows `upload=ADB Sync, download=ADB Sync`
next to the backend details.
An established FISH+ shell is pooled per ADB serial for the lifetime of the
plugin. Leaving the device closes the panel view but keeps a parentless anchor;
entering it again validates the helper with one `noop` and reuses the same
session. Closing f4 releases all anchors.

The Sync fallback implements v1/v2 LIST, STAT/LSTAT, RECV and SEND, including
the `stat_v2`, `ls_v2`, and `sendrecv_v2` feature variants. Sequential reads are
streamed directly; the first random-access read materializes one temporary host
file. Directory creation, removal, rename, permissions, ownership and times use
quoted, unprivileged shell commands because the Sync protocol has no mutation
messages for them.

## Permissions and scope

The drive has exactly the access of the ordinary Android `shell` user. It never
runs `su`, requests `adb root`, remounts a partition, or bypasses scoped storage
and Android filesystem permissions. A permission error is returned as-is.

Pairing, `adb connect`, root/remount controls and continuous hot-plug tracking
are outside this drive. If Android reports an unauthorized USB transport, the
device remains visible and opening it restarts ADB, waits for authorization,
and opens it after the host key is accepted. Device discovery itself is also
refreshed on every panel refresh.

## Real-device test

The integration test is opt-in and mutates only a unique child of
`/data/local/tmp`:

```powershell
$env:F4_ADB_TEST_SERIAL = "your-device-serial"
go test -run TestADBDeviceIntegration -v ./plugins/android
```

Without `F4_ADB_TEST_SERIAL`, the test is skipped.

Set `F4_ADB_TEST_FISH=1` to require FISH+ instead of allowing the Sync
fallback. This mode also verifies the negotiated backend, positioned writes
that preserve the existing tail, and reads through symbolic links:

```powershell
$env:F4_ADB_TEST_FISH = "1"
go test -run TestADBDeviceIntegration -v ./plugins/android
```

The user-facing workflow follows the device-list model of
[FarDroid](https://github.com/dimfishr/FarDroid). The implementation is an
independent Go client built against the documented ADB smart-socket, shell-v2,
and Sync protocols and shares no FarDroid source code.
