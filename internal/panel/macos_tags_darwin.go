//go:build darwin

package panel

import (
	"bytes"
	"context"
	"encoding/json"
	"github.com/unxed/f4/internal/plughost"
	"golang.org/x/sys/unix"
	"net/url"
	"os"
	"os/exec"
	"sort"
	"strings"
)

// The terminal has no Qt platform IPC. Reuse the same menu and query VFS
// with Spotlight paths and Finder's per-file tag metadata.
type terminalFinderTags struct{}

func (terminalFinderTags) Available() bool { return true }

func macOSTagServices() plughost.PlatformServices {
	if client := plughost.CurrentPlatformServices(); client != nil && client.Available() {
		return client
	}
	return terminalFinderTags{}
}

func (terminalFinderTags) Request(ctx context.Context, operation string, payload map[string]any, respond func(plughost.PlatformResponse) error) error {
	kind := platformAnyString(payload["kind"])
	switch operation {
	case "macos.locations":
		kind = "allTags"
	case "macos.watch":
		return nil // Terminal snapshots refresh on reread.
	case "macos.query":
		if kind != "allTags" && kind != "tag" {
			return plughost.ErrPlatformServicesUnavailable
		}
	default:
		return plughost.ErrPlatformServicesUnavailable
	}
	// Keep user tag names out of the predicate. Match the exact name in the
	// attribute, including quotes, wildcard characters and non-ASCII names.
	out, err := exec.CommandContext(ctx, "/usr/bin/mdfind", "-0", `kMDItemUserTags == "*"`).Output()
	if err != nil {
		return err
	}
	items, err := finderTagItems(ctx, bytes.Split(out, []byte{0}), kind, platformAnyString(payload["tag"]))
	if err != nil {
		return err
	}
	return respond(plughost.PlatformResponse{Operation: operation, Final: true, Payload: map[string]any{"items": items}})
}

// Finder uses the same label indices for custom and built-in tag names.
var finderTagPalette = [...]string{
	"#b7bac0", "#9aa0a8", "#3fb950", "#a371f7", "#58a6ff", "#ffd33d", "#ff7b72", "#f0883e",
}

func finderTagItems(ctx context.Context, paths [][]byte, kind, wanted string) ([]map[string]any, error) {
	var items []map[string]any
	colors := make(map[string]string)
	// Many files carry the identical binary plist. Decode each distinct
	// combination once, without reading the files or following symlinks.
	decoded := make(map[string][]string)
	buf := make([]byte, 65536)
	for _, raw := range paths {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		if len(raw) == 0 {
			continue
		}
		path := string(raw)
		n, err := unix.Lgetxattr(path, "com.apple.metadata:_kMDItemUserTags", buf)
		if err != nil || n == 0 {
			continue
		}
		key := string(buf[:n])
		names, ok := decoded[key]
		if !ok {
			cmd := exec.CommandContext(ctx, "/usr/bin/plutil", "-convert", "json", "-o", "-", "-")
			cmd.Stdin = bytes.NewReader(buf[:n])
			data, err := cmd.Output()
			if ctx.Err() != nil {
				return nil, ctx.Err()
			}
			if err != nil || json.Unmarshal(data, &names) != nil {
				names = nil
			}
			decoded[key] = names
		}
		for _, tag := range names {
			name, suffix, _ := strings.Cut(tag, "\n")
			if name == "" {
				continue
			}
			if kind == "tag" {
				if name != wanted {
					continue
				}
				if info, err := os.Lstat(path); err == nil {
					items = append(items, map[string]any{
						"path": path, "displayName": info.Name(), "isDir": info.IsDir(),
						"size": info.Size(), "sizeKnown": !info.IsDir(), "mtimeNanos": info.ModTime().UnixNano(),
					})
				}
				break
			}
			if len(suffix) == 1 && suffix[0] >= '1' && suffix[0] <= '7' {
				colors[name] = finderTagPalette[suffix[0]-'0']
			} else if colors[name] == "" {
				colors[name] = finderTagPalette[0]
			}
		}
	}
	for name, color := range colors {
		uri := "macos://tag/" + url.PathEscape(name)
		items = append(items, map[string]any{
			"id": macOSQuerySyntheticName("", uri, true), "uri": uri, "section": "tags", "kind": "query", "queryKind": "tag",
			"label": name, "tag": name, "color": color, "icon": "tag-dot", "order": 300,
		})
	}
	if kind == "allTags" {
		sort.Slice(items, func(i, j int) bool {
			return strings.ToLower(platformAnyString(items[i]["tag"])) < strings.ToLower(platformAnyString(items[j]["tag"]))
		})
	}
	return items, nil
}
