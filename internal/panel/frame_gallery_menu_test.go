package panel

import (
	"slices"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/appcmd"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/vtui"
)

type galleryMenuRenderer struct {
	vtui.SurfaceRenderer
	native bool
}

func (r galleryMenuRenderer) NativeSemanticSurfaceActive() bool { return r.native }

type panelModeRenderer struct{ searchFirstActivationRenderer }

func (*panelModeRenderer) NativeSemanticSurfaceActive() bool { return true }

func TestNativeSideMenuPanelModes(t *testing.T) {
	defer swapFrameManager(t)()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := setupMockPanelsFrame(t)
	defer pf.Close()
	screen := vtui.FrameManager.Screen()
	old, presentation, modes := screen.Renderer, config.App.GuiPresentation, panelViewModes
	defer func() { screen.Renderer, config.App.GuiPresentation, panelViewModes = old, presentation, modes }()
	renderer := &panelModeRenderer{}
	screen.Renderer, config.App.GuiPresentation = renderer, config.GuiPresentationGUI
	panelViewModes.loaded = true
	panelViewModes.overrides = [PanelViewModeCount]*PanelViewSettings{}
	pf.ResizeConsole(180, 40)
	for side, commands := range [][]int{
		{appcmd.CmLeftBrief, appcmd.CmLeftMedium, appcmd.CmLeftDetailed, appcmd.CmLeftWide},
		{appcmd.CmRightBrief, appcmd.CmRightMedium, appcmd.CmRightDetailed, appcmd.CmRightWide},
	} {
		if side == 0 {
			commands = append(commands, leftViewModeCommands[:]...)
		} else {
			commands = append(commands, rightViewModeCommands[:]...)
		}
		fp := pf.Panels[side].(*FileSystemPanel)
		other := pf.Panels[1-side].(*FileSystemPanel)
		other.SetGalleryLayout(GalleryLayoutIcons, 0)
		for i, command := range commands {
			mode, _ := ViewModeForKey((i + 1) % 10)
			pf.ActiveIdx = 1 - side
			renderer.invalidations = 0
			if !pf.HandleCommand(command, nil) || renderer.invalidations == 0 {
				t.Errorf("side %d mode %d allowed a menu-only update", side, mode.Key())
			}
			model := fp.SemanticPanelModel(nil, side, side == pf.ActiveIdx)
			spec := DefaultPanelViewSettings(mode)
			perStripe, stripes := panelColumnStripes(spec.Columns)
			want := "details"
			if stripes > 1 {
				want = "columns"
			}
			if model.GalleryLayoutMode != want || (stripes > 1 && model.GalleryColumnCount != stripes) ||
				pf.Wide != spec.FullScreen || other.GalleryLayoutMode != GalleryLayoutIcons {
				t.Errorf("side %d mode %d got %s x%d wide=%v", side, mode.Key(), model.GalleryLayoutMode, model.GalleryColumnCount, pf.Wide)
			}
			if mode >= ViewModeWide {
				if len(model.GalleryColumns) != perStripe {
					t.Errorf("mode %d columns = %+v, want %d", mode.Key(), model.GalleryColumns, perStripe)
					continue
				}
				for j, col := range model.GalleryColumns {
					if col.Title != panelColumnTitle(spec.Columns[j].Type) {
						t.Errorf("mode %d column %d = %+v", mode.Key(), j, col)
					}
				}
			}
			bar := pf.GetMenuBar()
			for _, item := range bar.Items[side*(len(bar.Items)-1)].SubItems {
				if slices.Contains(commands, item.Command) && strings.HasPrefix(item.Text, "√") != (item.Command == command) {
					t.Errorf("mode %d incorrect checkmark on side %d: %q", mode.Key(), side, item.Text)
				}
			}
		}
	}
}

func TestPanelSortMenuIconsMatchPathDropdown(t *testing.T) {
	defer swapFrameManager(t)()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := setupMockPanelsFrame(t)
	defer pf.Close()
	bar := pf.GetMenuBar()
	for _, tc := range []struct {
		name     string
		commands [2]int
		icon     string
	}{
		{"name", [2]int{appcmd.CmLeftSortName, appcmd.CmRightSortName}, "arrow-down-a-z"},
		{"extension", [2]int{appcmd.CmLeftSortExt, appcmd.CmRightSortExt}, "file-type"},
		{"time", [2]int{appcmd.CmLeftSortTime, appcmd.CmRightSortTime}, "clock-3"},
		{"size", [2]int{appcmd.CmLeftSortSize, appcmd.CmRightSortSize}, "arrow-down-wide-narrow"},
		{"unsorted", [2]int{appcmd.CmLeftSortUnsorted, appcmd.CmRightSortUnsorted}, "list"},
		{"groups", [2]int{appcmd.CmLeftSortGroups, appcmd.CmRightSortGroups}, "list"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			for side, menuIndex := range []int{0, len(bar.Items) - 1} {
				found := false
				for _, item := range bar.Items[menuIndex].SubItems {
					if item.Command == tc.commands[side] {
						found = true
						if item.Icon != tc.icon {
							t.Errorf("side %d icon = %q, want %q", side, item.Icon, tc.icon)
						}
					}
				}
				if !found {
					t.Errorf("side %d missing sort command %d", side, tc.commands[side])
				}
			}
		})
	}
}

func TestPanelGalleryMenusFollowFrontendAndTargetSide(t *testing.T) {
	defer swapFrameManager(t)()
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := setupMockPanelsFrame(t)
	defer pf.Close()
	screen := vtui.FrameManager.Screen()
	renderer, presentation := screen.Renderer, config.App.GuiPresentation
	defer func() { screen.Renderer = renderer; config.App.GuiPresentation = presentation }()
	for _, tc := range []struct {
		name         string
		native       bool
		presentation config.GuiPresentationMode
		want         bool
	}{
		{"terminal", false, config.GuiPresentationGUI, false},
		{"qml-text", true, config.GuiPresentationText, false},
		{"qml-gui", true, config.GuiPresentationGUI, true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			screen.Renderer = galleryMenuRenderer{SurfaceRenderer: renderer, native: tc.native}
			config.App.GuiPresentation = tc.presentation
			for side, commands := range [2][]int{
				{appcmd.CmLeftIcons, appcmd.CmLeftGrid, appcmd.CmLeftGallery},
				{appcmd.CmRightIcons, appcmd.CmRightGrid, appcmd.CmRightGallery},
			} {
				for index, command := range commands {
					bar := pf.GetMenuBar()
					menuIndex := 0
					if side == 1 {
						menuIndex = len(bar.Items) - 1
					}
					found := false
					for _, item := range bar.Items[menuIndex].SubItems {
						found = found || item.Command == command
					}
					if found != tc.want {
						t.Fatalf("side %d command %d present=%v, want %v", side, command, found, tc.want)
					}
					if !tc.want {
						continue
					}
					other := pf.Panels[1-side].(*FileSystemPanel)
					before := other.GalleryLayoutMode
					if !pf.HandleCommand(command, nil) {
						t.Fatal("menu command was not handled")
					}
					want := []GalleryLayoutMode{GalleryLayoutIcons, GalleryLayoutGrid, GalleryLayoutMasonry}[index]
					if pf.Panels[side].(*FileSystemPanel).GalleryLayoutMode != want || other.GalleryLayoutMode != before {
						t.Fatalf("command %d did not select only side %d", command, side)
					}
					for _, item := range pf.GetMenuBar().Items[menuIndex].SubItems {
						if item.Command == command && item.Icon != []string{"images", "grid-3x3", "layout-dashboard"}[index] {
							t.Fatalf("incorrect mode icon: %#v", item)
						}
						if item.Command == command && !strings.HasPrefix(item.Text, "√") {
							t.Fatalf("missing checkmark: %#v", item)
						}
					}
				}
			}
		})
	}
}
