package panel

import (
	"context"
	"slices"
	"strconv"
	"time"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/vtui"
)

type fileMenuRun func(context.Context, filemenu.Request) filemenu.Result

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
		item := vtui.MenuItem{Text: entry.Label, Disabled: entry.Disabled}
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
