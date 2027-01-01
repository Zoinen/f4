package filemenu

import (
	"fmt"
	"os"
	"strconv"
	"strings"
	"syscall"
	"unsafe"

	"github.com/zzl/go-win32api/v2/win32"
)

func (s *shellSession) closeTextMenu() {
	if s.textMenu != nil {
		s.textMenu.close()
		s.textMenu = nil
	}
	s.textCommands = nil
}

// Materialize extension submenus on the helper's STA while the originating
// IContextMenu remains alive. Command IDs are meaningful only for this menu.
func readShellEntries(m *shellMenu) ([]Entry, map[uint32]bool, error) {
	commands := make(map[uint32]bool)
	seen := make(map[win32.HMENU]bool)
	icons := menuBitmaps{remaining: 256 << 10, copied: make(map[win32.HBITMAP]string)}
	remaining := 2048
	scope := "files"
	for i, file := range m.files {
		directory := file.IsDir()
		if file.Mode()&os.ModeSymlink != 0 && i < len(m.paths) {
			if target, err := os.Stat(m.paths[i]); err == nil {
				directory = target.IsDir()
			}
		}
		kind := "files"
		if directory {
			kind = "folders"
		}
		if i == 0 {
			scope = kind
		} else if scope != kind {
			scope = "mixed"
		}
	}
	var read func(win32.HMENU, int, int, string) ([]Entry, error)
	read = func(menu win32.HMENU, index, depth int, path string) ([]Entry, error) {
		if depth > 12 || seen[menu] {
			return nil, fmt.Errorf("Shell menu nesting is too deep")
		}
		seen[menu] = true
		if m.menu3 != nil {
			var result win32.LRESULT
			m.menu3.HandleMenuMsg2(win32.WM_INITMENUPOPUP, win32.WPARAM(menu), win32.LPARAM(index), &result)
		} else if m.menu2 != nil {
			m.menu2.HandleMenuMsg(win32.WM_INITMENUPOPUP, win32.WPARAM(menu), win32.LPARAM(index))
		}
		count, _ := win32.GetMenuItemCount(menu)
		if count < 0 {
			return nil, fmt.Errorf("Cannot read shell menu")
		}
		var entries []Entry
		for i := int32(0); i < count; i++ {
			remaining--
			if remaining < 0 {
				return nil, fmt.Errorf("Shell menu is too large")
			}
			var label [4096]uint16
			info := win32.MENUITEMINFOW{FMask: win32.MIIM_STRING | win32.MIIM_STATE | win32.MIIM_ID | win32.MIIM_SUBMENU |
				win32.MIIM_FTYPE | win32.MIIM_BITMAP | win32.MIIM_CHECKMARKS,
				DwTypeData: &label[0], Cch: uint32(len(label))}
			info.CbSize = uint32(unsafe.Sizeof(info))
			if ok, _ := win32.GetMenuItemInfoW(menu, uint32(i), 1, &info); ok == 0 {
				return nil, fmt.Errorf("Cannot read shell menu item")
			}
			entry := Entry{ID: strconv.FormatUint(uint64(info.WID), 10), Label: syscall.UTF16ToString(label[:]),
				Disabled: info.FState&win32.MFS_DISABLED != 0, Separator: info.FType&win32.MFT_SEPARATOR != 0}
			// vtui uses the same ampersand mnemonic syntax as Windows.
			entry.Label = strings.SplitN(entry.Label, "\t", 2)[0]
			if !entry.Separator {
				var verb [2048]uint16
				if info.WID > 0 && info.WID <= 0x7fff && m.menu != nil &&
					m.menu.GetCommandString(uintptr(info.WID-1), win32.GCS_VERBW, nil, (*byte)(unsafe.Pointer(&verb[0])), uint32(len(verb))) >= 0 {
					if value := syscall.UTF16ToString(verb[:]); value != "" {
						entry.Key = "windows:verb:" + strings.ToLower(value)
						if path != "" {
							entry.Key = path + "/" + entry.Key
						}
					}
				}
				if entry.Key == "" {
					entry.Key = "windows:" + captionKey(scope+"/"+path, entry.Label)
					entry.Weak = true
				}
			}
			if info.FState&win32.MFS_CHECKED != 0 {
				entry.Label = "[x] " + entry.Label
			}
			entry.Weak = entry.Weak || strings.Contains(path, "caption:")
			if info.HSubMenu != 0 {
				entry.Container = true
				var err error
				entry.Children, err = read(info.HSubMenu, int(i), depth+1, entry.Key)
				if err != nil {
					return nil, err
				}
			} else if !entry.Disabled && !entry.Separator && info.WID > 0 && info.WID <= 0x7fff && entry.Label != "" {
				commands[info.WID] = true
			}
			if !entry.Separator && entry.Label == "" {
				continue
			} // owner-drawn items without readable text
			if !entry.Separator {
				entry.Icon = icons.read(info)
			}
			entries = append(entries, entry)
		}
		return entries, nil
	}
	entries, err := read(m.popup, 0, 0, "")
	disambiguate(entries)
	return entries, commands, err
}
