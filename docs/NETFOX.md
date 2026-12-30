# NetFox connection types

NetFox displays mounted folders as `protocol://host/path`. For example, `smb://192.168.1.2/P$/[Year 2026]` can be copied from the path bar and pasted into another panel. The address includes a non-default port. It includes a login when different accounts use the same protocol, host and port. The protocol breadcrumb opens the NetFox connection list, and the host breadcrumb opens the remote root.

Folder history, bookmarks and saved workspaces remember the exact saved connection. Reopening a folder uses that profile’s current authentication and connection settings. Passwords stay out of displayed and stored paths.

NetFox keeps saved connections in the active F4 profile’s `NetFox.json`. On macOS the standard location is `~/Library/Application Support/f4/NetFox.json`. Saved passwords are bound to the Mac’s hardware UUID and numeric user ID, so changing networks or renaming the Mac preserves access. When opening an older connection, NetFox tries the current hostname and the configured Bonjour name, then upgrades the recovered credential after a successful login. If the credential cannot be unlocked, its encrypted value is preserved and the connection reports the problem.

| Type | Address | Notes |
| --- | --- | --- |
| FTP | `ftp://[user@]host[:port]/path` | Full build |
| SFTP | `sftp://[user@]host[:port]/path` | key, agent or password |
| SCP | `scp://[user@]host[:port]/path` | opens the SFTP backend (below) |
| SMB | `smb://[domain;]user[:password]@host[:port]/share/path` | Windows and Samba shares |
| FISH+ | `fish+://[user@]host[:port]/path` | see [FISH+.md](FISH+.md) |
| WSL | `wsl://distribution/path` | Windows |

## Network drive and SMB (f4#1702)

Open **Network** from the Commands menu, **Ctrl+Alt+Shift+W**, or the
**Alt+F1** drive menu. On Windows the system lists the domains and
workgroups, their servers and their shares.

On macOS and Linux, the full build lists local computers discovered through
Bonjour and WS-Discovery, saved NetFox SMB endpoints and servers opened in
Network during the current session. Discovery alone does not sign in. On macOS,
a Windows computer name can appear next to its IP address.

Select a server in **Network** and press **Enter** to list its shares. NetFox
uses the saved connection matching the server address and port. Without one,
it tries guest access. Press **F4** on the server to add or edit its login.
If multiple profiles match, open the intended profile directly in NetFox.

On macOS and Linux, Network reuses the connected server's share names while
you browse a folder. Returning to the server refreshes its shares. Revisiting
a folder shows its last listing while the panel reads it again. Changing the
login or reconnecting discards the previous session's listings.

**Ctrl+H** toggles hidden shares such as `C$` along with other hidden files.
Visibility does not change the permissions granted by the server.

Network uses `network://` for its server list and addresses such as
`network://server/share/folder` for folders. The address bar, clipboard,
history, bookmarks and saved tabs use the same address. Going up from a
server returns to the Network list. You can also type `/nas` in Network
when that path does not exist locally. On Windows a plain `\\server\share`
path works as well.

On macOS and Linux, F4 upgrades older folder history entries of the form
`/IP/share` when the IP matches a saved SMB connection and no local entry
exists at `/IP`. It preserves the local root `/`.

## Bookmarks and links with `net://`

A saved connection has an address such as `net://work-server`. Opening it uses the connection’s start folder. A trailing slash opens its root, and `net://work-server/var/log` opens a specific directory. The bare `net://` opens the connection manager.

Use `Ctrl+Shift+<digit>` or `Ins` in the bookmarks dialog or drive menu to save a location. In the connection manager, a bookmark remembers the connection under the cursor. Inside a mounted folder it remembers the profile and folder. A direct connection without a saved profile uses the protocol address with the account and no password.

A name containing a slash or literal percent sign uses `%2F` or `%25`. Spaces and Unicode remain readable. When a connection has been renamed or deleted, the error identifies the missing name. When a bookmarked directory has disappeared, F4 reports it and keeps the connection open in its start folder.

## SCP (f4#187)

`scp://` and the connection type **SCP** are the SFTP backend under the name people expect from `scp`: an SSH server that speaks SCP today also speaks SFTP, and SFTP gives real file listing, random access and rename, which the SCP protocol has no wire format for. A host with only the old SCP subsystem and no SFTP is not supported.

Saving an edited file renames a staged temp file onto the original, so SFTP replaces an existing target when the caller asks for overwrite: atomically through `posix-rename@openssh.com` where the server offers it, otherwise by parking the old file under a backup name for the moment of the swap. A plain rename with no overwrite decision still refuses an existing target (f4#1716, `docs/ISSUES/ISSUE_1716_SFTP_SAVE_OVERWRITE.md`).

## SMB (f4#188)

`smb://[domain;]user[:password]@host[:port]/share/path`: the port is 445 unless given, the `DOMAIN;user` form of `smbclient` is understood, and an address uses matching saved credentials when available. With no match and no user it opens anonymously. When several profiles match, specify the account or select a saved connection in NetFox. Without a share (`smb://host/`) the panel lists the shares of the server. On systems other than Windows the UNC forms `\\host`, `\\host\share\dir` (and `//host/share` when there is no such local path) typed on the command line or in the path box open the same way. The panel reads, writes, creates folders, renames and deletes, and copies to and from it use the ordinary file operations. Shares themselves are made and removed on the server, not from the panel, and one rename cannot cross two shares (copy and delete instead). It is a pure Go client (`github.com/cloudsoda/go-smb2`), so no `mount` and no external tool is involved. The SMB type is in the full build only; the lite build leaves it out.

Not done yet: a password store or keyring for SMB connections, and Kerberos.
