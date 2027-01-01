package panel

import (
	"context"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/vtui"
)

type fileMenuRun func(context.Context, filemenu.Request) filemenu.Result

// Prefer the exact artwork supplied by Windows. Common shell verbs often
// have no bitmap. Match their canonical IDs even after a rule renames them.
func fileMenuIcon(e filemenu.Entry) string {
	if e.Separator {
		return ""
	}
	if e.Icon != "" {
		return e.Icon
	}
	key := e.Key
	if i := strings.LastIndex(key, "/"); i >= 0 {
		key = key[i+1:]
	}
	switch key {
	case "windows:verb:open", "f4:open":
		return "folder-open"
	case "windows:verb:openas", "f4:open-with":
		return "external-link"
	case "windows:verb:edit", "f4:edit":
		return "file-pen-line"
	case "windows:verb:cut", "f4:move":
		return "scissors"
	case "windows:verb:copy", "f4:copy", "f4:copy-files":
		return "copy"
	case "windows:verb:paste":
		return "clipboard-paste"
	case "windows:verb:rename", "f4:rename":
		return "text-cursor-input"
	case "windows:verb:delete", "f4:trash":
		return "trash-2"
	case "windows:verb:properties", "f4:properties":
		return "info"
	case "windows:verb:copyaspath", "f4:copy-path":
		return "link"
	case "windows:verb:link":
		return "folder-symlink"
	case "windows:verb:sendto":
		return "folder-input"
	case "windows:verb:previousversions":
		return "clock-arrow-left"
	case "windows:verb:pintohomefile":
		return "star"
	case "windows:verb:pintohome", "windows:verb:pintostartscreen":
		return "pin"
	case "windows:verb:windows.share":
		return "users-round"
	case "windows:verb:sevenzip", "f4:compress":
		return "archive"
	case "f4:duplicate":
		return "copy-plus"
	case "f4:view", "f4:quick-look":
		return "eye"
	}
	return ""
}

func closeShellMenu(run fileMenuRun, paths []string, id uint64) {
	if id == 0 {
		return
	}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		run(ctx, filemenu.Request{Paths: paths, Operation: "shell-close", MenuID: id})
	}()
}

func shellMenuItems(entries []filemenu.Entry, invoke func(uint32)) []vtui.MenuItem {
	var items []vtui.MenuItem
	for _, entry := range entries {
		if entry.Separator {
			if len(items) > 0 && !items[len(items)-1].Separator {
				items = append(items, vtui.MenuItem{Separator: true})
			}
			continue
		}
		item := vtui.MenuItem{Text: entry.Label, Icon: fileMenuIcon(entry), Disabled: entry.Disabled}
		if len(entry.Children) > 0 {
			item.SubItems = shellMenuItems(entry.Children, invoke)
			if len(item.SubItems) == 0 {
				continue
			}
		} else {
			command, err := strconv.ParseUint(entry.ID, 10, 32)
			if err != nil || command == 0 || command > 0x7fff {
				continue
			}
			item.OnClick = func() { invoke(uint32(command)) }
		}
		items = append(items, item)
	}
	if len(items) > 0 && items[len(items)-1].Separator {
		items = items[:len(items)-1]
	}
	return items
}

func (s *fileMenuSelection) invokeShellMenu(run fileMenuRun, paths []string, id uint64, command uint32, position filemenu.Point) {
	if !s.valid() {
		closeShellMenu(run, paths, id)
		return
	}
	fm := vtui.FrameManager
	ctx, cancel := context.WithCancel(context.Background())
	s.owner.fileMenuCancel = cancel
	go func() {
		defer cancel()
		current, readOnly := s.localPaths()
		if readOnly || !slices.Equal(current, paths) {
			closeShellMenu(run, paths, id)
			return
		}
		result := run(ctx, filemenu.Request{Paths: paths, Operation: "shell-invoke", MenuID: id, Command: command, Position: position})
		fm.PostTask(func() {
			if s.owner.Closed {
				return
			}
			if result.Outcome == filemenu.Invoked {
				s.owner.RefreshAll()
			}
			if result.Outcome == filemenu.Failed || result.Outcome == filemenu.Unavailable {
				showFileMenuError(result.Error)
			}
		})
	}()
}
