//go:build windows

package panel

import (
	"errors"
	"fmt"
	"github.com/unxed/f4/internal/sysinfo"
	"github.com/unxed/f4/internal/winshell"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
	"io/fs"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
	"time"
)

func TestWindowsLocationsDriveItemUsesWindowsLogo(t *testing.T) {
	menu := vtui.NewVMenu(" Locations ")
	if !addWindowsLocationsDriveItem(nil, 0, menu) {
		t.Fatal("Windows locations drive item was not added")
	}
	if len(menu.Items) != 1 {
		t.Fatalf("Windows locations item count = %d, want 1", len(menu.Items))
	}
	if got := menu.Items[0].Icon; got != sysinfo.DriveMenuIconWindows {
		t.Fatalf("Windows locations icon = %q, want %q", got, sysinfo.DriveMenuIconWindows)
	}
	if !menu.HasSubmenu(0) || menu.Items[0].SubmenuFrame == nil {
		t.Fatalf("Windows locations item is not a semantic submenu: %#v", menu.Items[0])
	}
	if menu.Items[0].Shortcut != "" {
		t.Fatalf("Windows locations uses a painted shortcut instead of submenu semantics: %q",
			menu.Items[0].Shortcut)
	}
}

func TestWindowsLocationsSemanticIcons(t *testing.T) {
	menu := &windowsLocationsMenu{
		VMenu:       vtui.NewVMenu("Locations"),
		folderIcons: map[string]string{`d:\archiv\bilder`: "image"},
	}
	for _, tt := range []struct {
		uri, path, want string
	}{
		{"windows://home/", "", "house"},
		{"windows://gallery/", "", "images"},
		{"windows://this-pc/", "", "monitor"},
		{"windows://network/", "", "network"},
		{"windows://linux/", "", "square-terminal"},
		{"windows://recycle-bin/", "", "trash-2"},
		{"windows://downloads/", "", "arrow-down-to-line"},
		{"windows://local/C:/", `C:\`, "hard-drive"},
		{"windows://local/D:/Archiv/Bilder/", `D:\Archiv\Bilder\`, "image"},
		{"windows://local/D:/Home/", `D:\Home`, "folder"},
		{"windows://network/server/share/", `\\server\share`, "network"},
	} {
		node := winshell.Node{URI: tt.uri, Name: "A & B", Folder: true, FileSystemPath: tt.path, Pinned: true}
		menu.rebuild([]windowsLocationRow{{node: node, depth: 2}})
		item := menu.Items[0]
		if item.Icon != tt.want || item.Details["name"] != node.Name || item.Details["kind"] != "windowsLocation" ||
			item.Details["depth"] != "2" || item.Details["pinned"] != "true" || item.Details["expanded"] != "" {
			t.Errorf("%s: icon = %q, want %q, details = %v", tt.uri, item.Icon, tt.want, item.Details)
		}
		if !strings.HasSuffix(item.Text, " A && B") || item.Shortcut != "⌖" {
			t.Errorf("lost terminal fallback: %q, %q", item.Text, item.Shortcut)
		}
	}
	menu.rebuild([]windowsLocationRow{{loading: true}, {node: winshell.Node{Separator: true}}, {loading: true, depth: 1, parentURI: "windows://home/"}})
	if menu.Items[0].ID != "locations-loading" || menu.Items[1].Details != nil ||
		menu.Items[2].Icon != "loader-circle" || !menu.Items[2].Disabled || menu.Items[2].Details["depth"] != "1" {
		t.Fatalf("invalid loading/section rows: %+v", menu.Items)
	}
}

func TestWindowsLocationsSemanticTreeToggle(t *testing.T) {
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(100, 30)
	vtui.FrameManager.Init(screen)
	t.Cleanup(func() { vtui.FrameManager.Init(vtui.NewSilentScreenBuf()) })

	const uri = "windows://local/D:/"
	menu := &windowsLocationsMenu{
		VMenu: vtui.NewVMenu("Locations"), parent: vtui.NewVMenu("Drives"),
		roots: []winshell.Node{
			{URI: uri, Name: "D:", FileSystemPath: `D:\`, Folder: true, Pinned: true},
			{URI: "windows://this-pc/", Name: "PC", Folder: true, HasChildren: true},
		},
		children: map[string][]winshell.Node{
			"windows://this-pc/": {{URI: uri, Name: "D:", FileSystemPath: `D:\`, Folder: true, HasChildren: true}},
			uri:                  {{URI: uri + "Test/", Name: "Test", Folder: true}},
		},
		expanded: map[string]bool{"windows://this-pc/": true},
	}
	menu.SetId("windows-locations-test")
	vtui.FrameManager.PushMenu(menu)
	menu.rebuildFromModel("")
	toggle := map[string]any{"action": "menu.toggleLocation", "target": vtui.SemanticID(menu), "index": 2, "uri": "stale"}
	if menu.HandleSemanticAction(toggle) {
		t.Fatal("accepted a click from a stale row")
	}
	toggle["uri"] = uri
	if !vtui.FrameManager.HandleSemanticAction(toggle) || len(menu.Items) != 4 ||
		menu.Items[2].Details["expanded"] != "true" || menu.Items[3].Details["depth"] != "2" || menu.SelectPos != 2 {
		t.Fatalf("expanding selected the pinned duplicate or created extra children: %d %+v", menu.SelectPos, menu.Items)
	}
	if !vtui.FrameManager.HandleSemanticAction(toggle) || len(menu.Items) != 3 ||
		menu.Items[2].Details["expanded"] != "false" || menu.IsDone() {
		t.Fatalf("collapse did not keep the menu open: %+v", menu.Items)
	}
}

func TestWindowsLocationsDriveSubmenuUsesNativeCascadeAndWrapperActions(t *testing.T) {
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(100, 30)
	vtui.FrameManager.Init(screen)
	t.Cleanup(func() { vtui.FrameManager.Init(vtui.NewSilentScreenBuf()) })

	root := vtui.NewVMenu(" Drives ")
	root.SetId("drive-menu-test")
	root.SetPosition(4, 3, 29, 10)
	child := &windowsLocationsMenu{
		VMenu:    vtui.NewVMenu(" Windows locations "),
		parent:   root,
		expanded: make(map[string]bool),
	}
	child.SetId("windows-locations-test")
	child.rebuild([]windowsLocationRow{{node: winshell.Node{
		URI: "shell:test", Name: "Not a folder",
	}}})

	previousFactory := windowsLocationsSubmenuFactory
	windowsLocationsSubmenuFactory = func(_ *PanelsFrame, panelIdx int, parent *vtui.VMenu) vtui.Frame {
		if panelIdx != 1 || parent != root {
			t.Fatalf("submenu factory arguments = panel %d, parent %p; want 1, %p",
				panelIdx, parent, root)
		}
		return child
	}
	t.Cleanup(func() { windowsLocationsSubmenuFactory = previousFactory })

	addWindowsLocationsDriveItem(nil, 1, root)
	vtui.FrameManager.PushMenu(root)
	if !root.OpenSubmenuByPointer(0) {
		t.Fatal("pointer failed to open the Windows cascade")
	}
	child.rebuild(child.rows)
	if child.SelectPos != -1 {
		t.Fatalf("refresh selected Windows location %d before pointer entry", child.SelectPos)
	}
	root.CloseSubmenu()
	if !root.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RIGHT}) {
		t.Fatal("Right did not open the Windows cascade")
	}
	if child.SelectPos != 0 {
		t.Fatalf("keyboard reopening selected Windows location %d, want 0", child.SelectPos)
	}
	if got := vtui.FrameManager.GetTopFrame(); got != child {
		t.Fatalf("submenu pushed %T instead of the custom Windows frame", got)
	}
	if root.Items[0].SubmenuFrame == nil {
		t.Fatal("drive entry lost its submenu factory")
	}

	// A semantic click must go through windowsLocationsMenu.ProcessKey, not
	// directly through the embedded VMenu. This non-folder row is deliberately
	// a no-op; base VMenu activation would incorrectly mark the child done.
	if !vtui.FrameManager.HandleSemanticAction(map[string]any{
		"action": "menu.activate", "target": vtui.SemanticID(child), "index": 0,
	}) {
		t.Fatal("semantic child activation was not handled")
	}
	if child.IsDone() || root.IsDone() {
		t.Fatalf("wrapper action bypassed: root done=%v child done=%v",
			root.IsDone(), child.IsDone())
	}

	if !child.ProcessKey(&vtinput.InputEvent{
		Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_ESCAPE,
	}) {
		t.Fatal("Escape was not handled by Windows submenu")
	}
	if vtui.FrameManager.GetTopFrame() != root || root.IsDone() || !child.IsDone() {
		t.Fatalf("Escape did not restore the drive menu: top=%T rootDone=%v childDone=%v",
			vtui.FrameManager.GetTopFrame(), root.IsDone(), child.IsDone())
	}
}

func TestWindowsLocationsMenuResolvesThemeAtRenderTime(t *testing.T) {
	indices := []int{
		vtui.ColMenuText,
		vtui.ColMenuSelectedText,
		vtui.ColMenuHighlight,
		vtui.ColMenuSelectedHighlight,
		vtui.ColMenuBox,
		vtui.ColMenuTitle,
	}
	original := make(map[int]uint64, len(indices))
	for _, index := range indices {
		original[index] = vtui.Palette[index]
	}
	defer func() {
		for index, value := range original {
			vtui.Palette[index] = value
		}
	}()

	menu := &windowsLocationsMenu{
		VMenu:    vtui.NewVMenu(" Locations "),
		expanded: make(map[string]bool),
	}
	configureWindowsShellMenu(menu.VMenu)
	rows := make([]windowsLocationRow, 0, 8)
	for index, name := range []string{"Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot", "Golf", "Hotel"} {
		rows = append(rows, windowsLocationRow{node: winshell.Node{
			URI: winshell.URIFromParsingName(name), ParsingName: name, Name: name, Folder: true,
		}, depth: index % 2})
	}
	menu.rebuild(rows)
	menu.SetPosition(2, 2, 29, 7)
	menu.SetSelectPos(1)

	assertRender := func(normal, selected, box uint64) {
		t.Helper()
		scr := vtui.NewScreenBuf()
		scr.AllocBuf(40, 12)
		menu.Show(scr)
		if got := scr.GetCell(menu.X1+2, menu.Y1+1).Attributes; got != normal {
			t.Fatalf("normal row attr = %#x, want %#x", got, normal)
		}
		if got := scr.GetCell(menu.X1+2, menu.Y1+2).Attributes; got != selected {
			t.Fatalf("selected row attr = %#x, want %#x", got, selected)
		}
		if got := scr.GetCell(menu.X1, menu.Y1).Attributes; got != box {
			t.Fatalf("border attr = %#x, want %#x", got, box)
		}
		if got := scr.GetCell(menu.X2, menu.Y1+1).Attributes; got != box {
			t.Fatalf("scrollbar attr = %#x, want menu box %#x", got, box)
		}
	}

	firstNormal := vtui.SetRGBBoth(0, 0x101112, 0x202122)
	firstSelected := vtui.SetRGBBoth(0, 0x303132, 0x404142)
	firstBox := vtui.SetRGBBoth(0, 0x505152, 0x606162)
	vtui.Palette[vtui.ColMenuText] = firstNormal
	vtui.Palette[vtui.ColMenuSelectedText] = firstSelected
	vtui.Palette[vtui.ColMenuBox] = firstBox
	assertRender(firstNormal, firstSelected, firstBox)

	secondNormal := vtui.SetRGBBoth(0, 0x717273, 0x818283)
	secondSelected := vtui.SetRGBBoth(0, 0x919293, 0xa1a2a3)
	secondBox := vtui.SetRGBBoth(0, 0xb1b2b3, 0xc1c2c3)
	vtui.Palette[vtui.ColMenuText] = secondNormal
	vtui.Palette[vtui.ColMenuSelectedText] = secondSelected
	vtui.Palette[vtui.ColMenuBox] = secondBox
	assertRender(secondNormal, secondSelected, secondBox)
}

func TestShellContextMenuUsesSelectedHighlightTheme(t *testing.T) {
	originalText := vtui.Palette[vtui.ColMenuSelectedText]
	originalHighlight := vtui.Palette[vtui.ColMenuSelectedHighlight]
	defer func() {
		vtui.Palette[vtui.ColMenuSelectedText] = originalText
		vtui.Palette[vtui.ColMenuSelectedHighlight] = originalHighlight
	}()

	menu := &shellContextMenu{VMenu: vtui.NewVMenu("")}
	configureWindowsShellMenu(menu.VMenu)
	menu.AddItem(vtui.MenuItem{Text: "&Open"})
	menu.rows = []shellContextRow{{command: winshell.ContextCommand{ID: 1, Text: "&Open", Enabled: true}}}
	menu.SetPosition(1, 1, 20, 4)
	menu.SetSelectPos(0)

	for pass, colors := range [][2]uint64{
		{vtui.SetRGBBoth(0, 0x112233, 0x223344), vtui.SetRGBBoth(0, 0x334455, 0x223344)},
		{vtui.SetRGBBoth(0, 0x556677, 0x667788), vtui.SetRGBBoth(0, 0x778899, 0x667788)},
	} {
		vtui.Palette[vtui.ColMenuSelectedText] = colors[0]
		vtui.Palette[vtui.ColMenuSelectedHighlight] = colors[1]
		scr := vtui.NewScreenBuf()
		scr.AllocBuf(24, 8)
		menu.Show(scr)
		if got := scr.GetCell(menu.X1+2, menu.Y1+1).Attributes; got != colors[1] {
			t.Fatalf("pass %d selected hotkey attr = %#x, want %#x", pass, got, colors[1])
		}
	}
}

func assertWarningDialogResolvesThemeAtRenderTime(t *testing.T, dialog *vtui.Window, wantButtons int) {
	t.Helper()
	indices := []int{
		vtui.ColWarnText,
		vtui.ColWarnBox,
		vtui.ColWarnButton,
		vtui.ColWarnSelectedButton,
		vtui.ColWarnHighlightButton,
		vtui.ColWarnHighlightSelectedButton,
	}
	original := make(map[int]uint64, len(indices))
	for _, index := range indices {
		original[index] = vtui.Palette[index]
	}
	defer func() {
		for index, value := range original {
			vtui.Palette[index] = value
		}
	}()

	defer dialog.SetExitCode(-1)

	var text *vtui.Text
	var buttons []*vtui.Button
	for _, child := range dialog.GetChildren() {
		switch control := child.(type) {
		case *vtui.Text:
			if text == nil {
				text = control
			}
		case *vtui.Button:
			buttons = append(buttons, control)
		}
	}
	if text == nil || len(buttons) != wantButtons {
		t.Fatalf("warning dialog controls: text=%v buttons=%d, want %d", text != nil, len(buttons), wantButtons)
	}
	dialog.SetFocusedItem(buttons[0])

	containsAttr := func(scr *vtui.ScreenBuf, control interface{ GetPosition() (int, int, int, int) }, attr uint64) bool {
		x1, y1, x2, _ := control.GetPosition()
		for x := x1; x <= x2; x++ {
			if scr.GetCell(x, y1).Attributes == attr {
				return true
			}
		}
		return false
	}
	assertRender := func(textAttr, boxAttr, normalButton, selectedButton, normalHighlight, selectedHighlight uint64) {
		t.Helper()
		scr := vtui.NewScreenBuf()
		scr.AllocBuf(100, 30)
		dialog.Show(scr)
		tx, ty, _, _ := text.GetPosition()
		if got := scr.GetCell(tx, ty).Attributes; got != textAttr {
			t.Fatalf("dialog text attr = %#x, want %#x", got, textAttr)
		}
		if got := scr.GetCell(dialog.X1, dialog.Y1).Attributes; got != boxAttr {
			t.Fatalf("dialog border attr = %#x, want %#x", got, boxAttr)
		}
		selected := buttons[0]
		selected.SetFocus(true)
		bx, by, _, _ := selected.GetPosition()
		if got := scr.GetCell(bx, by).Attributes; got != selectedButton {
			t.Fatalf("selected button attr = %#x, want %#x", got, selectedButton)
		}
		if !containsAttr(scr, selected, selectedHighlight) {
			t.Fatalf("selected button does not use highlight attr %#x", selectedHighlight)
		}

		normal := selected
		if len(buttons) > 1 {
			normal = buttons[1]
		} else {
			normal.SetFocus(false)
			scr = vtui.NewScreenBuf()
			scr.AllocBuf(100, 30)
			dialog.Show(scr)
		}
		bx, by, _, _ = normal.GetPosition()
		expectedNormalButton := normalButton
		if normal.IsEnterDefault() {
			expectedNormalButton = normalHighlight
		}
		if got := scr.GetCell(bx, by).Attributes; got != expectedNormalButton {
			t.Fatalf("normal button attr = %#x, want %#x", got, expectedNormalButton)
		}
		if !containsAttr(scr, normal, normalHighlight) {
			t.Fatalf("normal button does not use highlight attr %#x", normalHighlight)
		}
		selected.SetFocus(true)
	}

	first := []uint64{
		vtui.SetRGBBoth(0, 0x101112, 0x202122),
		vtui.SetRGBBoth(0, 0x303132, 0x404142),
		vtui.SetRGBBoth(0, 0x505152, 0x606162),
		vtui.SetRGBBoth(0, 0x707172, 0x808182),
		vtui.SetRGBBoth(0, 0x909192, 0xa0a1a2),
		vtui.SetRGBBoth(0, 0xb0b1b2, 0xc0c1c2),
	}
	for index, paletteIndex := range indices {
		vtui.Palette[paletteIndex] = first[index]
	}
	assertRender(first[0], first[1], first[2], first[3], first[4], first[5])

	second := append([]uint64(nil), first...)
	for index := range second {
		second[index] = vtui.SetRGBBoth(0, uint32(0x111111+index*0x10101), uint32(0xd0d0d0-index*0x10101))
		vtui.Palette[indices[index]] = second[index]
	}
	if reflect.DeepEqual(first, second) {
		t.Fatal("test palettes unexpectedly match")
	}
	assertRender(second[0], second[1], second[2], second[3], second[4], second[5])
}

func TestGalleryIndexingDialogResolvesThemeAtRenderTime(t *testing.T) {
	screen := vtui.NewScreenBuf()
	screen.AllocBuf(100, 30)
	vtui.FrameManager.Init(screen)
	assertWarningDialogResolvesThemeAtRenderTime(t, showGalleryIndexingRequired(nil), 2)
}

func TestWindowsLocationNavigationErrorPreservesMissingFolderReason(t *testing.T) {
	target := filepath.Join(t.TempDir(), "Idea Creative")
	err := windowsLocationNavigationError(winshell.Node{FileSystemPath: target}, target)
	if !errors.Is(err, fs.ErrNotExist) {
		t.Fatalf("navigation error = %v, want missing-path error", err)
	}
}

func TestWindowsLocationAccessErrorDialogShowsReasonAndResolvesThemeAtRenderTime(t *testing.T) {
	screen := vtui.NewScreenBuf()
	screen.AllocBuf(100, 30)
	vtui.FrameManager.Init(screen)

	const target = `C:\Users\xs\Downloads\Idea Creative\Idea Creative`
	const reason = "The system cannot find the path specified."
	dialog := showWindowsLocationAccessError(
		winshell.Node{Name: "Idea Creative", FileSystemPath: target},
		target,
		errors.New(reason),
	)
	if got := dialog.GetTitle(); got != " Idea Creative " {
		t.Fatalf("dialog title = %q, want %q", got, " Idea Creative ")
	}
	var lines []string
	for _, child := range dialog.GetChildren() {
		if text, ok := child.(*vtui.Text); ok {
			lines = append(lines, text.GetText())
		}
	}
	message := strings.Join(lines, "\n")
	if !strings.Contains(message, target) || !strings.Contains(message, reason) {
		t.Fatalf("dialog message = %q, want path %q and reason %q", message, target, reason)
	}

	assertWarningDialogResolvesThemeAtRenderTime(t, dialog, 1)
}

func TestGalleryIndexingDialogOpensIndexingOptions(t *testing.T) {
	screen := vtui.NewScreenBuf()
	screen.AllocBuf(100, 30)
	vtui.FrameManager.Init(screen)

	originalRunner := DefaultExternalUICommandRunner
	defer func() { DefaultExternalUICommandRunner = originalRunner }()
	type invocation struct {
		command string
		args    []string
		dir     string
	}
	called := make(chan invocation, 1)
	DefaultExternalUICommandRunner = func(command string, args []string, dir string) error {
		called <- invocation{command: command, args: append([]string(nil), args...), dir: dir}
		return nil
	}

	dialog := showGalleryIndexingRequired(nil)
	dialog.SetExitCode(0)
	select {
	case got := <-called:
		want := invocation{command: "control.exe", args: []string{"/name", "Microsoft.IndexingOptions"}}
		if !reflect.DeepEqual(got, want) {
			t.Fatalf("indexing settings invocation = %#v, want %#v", got, want)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("indexing settings command was not invoked")
	}
}

func TestWindowsLocationsSemanticClickNavigatesPanel(t *testing.T) {
	for _, panelIdx := range []int{0, 1} {
		t.Run(fmt.Sprintf("panel-%d", panelIdx), func(t *testing.T) {
			t.Cleanup(swapFrameManager(t))
			screen := vtui.NewSilentScreenBuf()
			screen.AllocBuf(100, 30)
			vtui.FrameManager.Init(screen)
			start, target := t.TempDir(), t.TempDir()
			fsp := NewFileSystemPanel(0, 0, 40, 20, vfs.NewOSVFS(start))
			waitForLoad(t, fsp)
			t.Cleanup(func() {
				if fsp.CancelLoad != nil {
					fsp.CancelLoad()
				}
			})
			pf := &PanelsFrame{ActiveIdx: 1 - panelIdx}
			pf.Panels[panelIdx] = fsp
			root := vtui.NewVMenu(" Drives ")
			root.SetId("windows-navigation-drives")
			child := &windowsLocationsMenu{
				VMenu: vtui.NewVMenu(" Windows locations "), pf: pf, panelIdx: panelIdx,
				parent: root, expanded: make(map[string]bool),
			}
			child.SetId("windows-navigation-locations")
			child.rebuild([]windowsLocationRow{{node: winshell.Node{
				URI: "shell:test-folder", Name: "Folder", Folder: true, FileSystemPath: target,
			}}})
			root.AddItem(vtui.MenuItem{Text: "Windows locations", SubmenuFrame: func() vtui.Frame { return child }})
			vtui.FrameManager.PushMenu(root)
			if !root.OpenSubmenu(0) {
				t.Fatal("could not open locations submenu")
			}
			if !vtui.FrameManager.HandleSemanticAction(map[string]any{
				"action": "menu.activate", "target": vtui.SemanticID(child), "index": 0,
			}) {
				t.Fatal("Qt folder click was not handled")
			}
			deadline := time.After(3 * time.Second)
			for filepath.Clean(fsp.Vfs.GetPath()) != filepath.Clean(target) {
				select {
				case task := <-vtui.FrameManager.TaskChan:
					task()
				case <-deadline:
					t.Fatalf("panel remained at %q, want %q", fsp.Vfs.GetPath(), target)
				}
			}
			if !child.IsDone() || !root.IsDone() {
				t.Fatal("navigation left menu cascade open")
			}
		})
	}
}
