package panel

import (
	"strings"
	"testing"

	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func driveMenuDialogSetup(t *testing.T) (*PanelsFrame, *DriveMenuFrame, string) {
	t.Helper()
	t.Cleanup(swapFrameManager(t))
	old := driveMenuWatchEvery
	driveMenuWatchEvery = 0
	t.Cleanup(func() { driveMenuWatchEvery = old })
	pf, _, place := driveMenuSectionsSetup(t, nil)
	menu := vtui.FrameManager.GetTopFrame().(*DriveMenuFrame)
	for i, item := range menu.Items {
		if strings.HasPrefix(item.Text, "&3 ") {
			menu.SetSelectPos(i)
			return pf, menu, place
		}
	}
	t.Fatal("missing bookmark 3")
	return nil, nil, ""
}

func checkDriveMenuStack(t *testing.T, parent *DriveMenuFrame, children ...vtui.Frame) {
	t.Helper()
	frames := openFrames()
	if parent == nil || len(frames) != 1+len(children) || frames[0] != parent || parent.IsDone() {
		t.Fatalf("want live drive menu with %d children, got %T stack %v", len(children), vtui.FrameManager.GetTopFrame(), frames)
	}
	for i, child := range children {
		if frames[i+1] != child || child.IsDone() {
			t.Fatalf("child %d = %T, want live %T", i, frames[i+1], child)
		}
	}
}

func TestDriveMenuDialogsPreserveParentOnCancel(t *testing.T) {
	for _, key := range []string{"Ins", "CtrlN", "F4"} {
		t.Run(key, func(t *testing.T) {
			_, menu, _ := driveMenuDialogSetup(t)
			menu.TopPos = menu.SelectPos - 1
			pos, top := menu.SelectPos, menu.TopPos
			menu.ProcessKey(nativeKeyEvent(key))
			settleFrames(t)
			child := vtui.FrameManager.GetTopFrame()
			checkDriveMenuStack(t, menu, child)
			if PressDriveMenuKey("Esc") {
				t.Fatal("Esc reached the parent through a modal dialog")
			}
			if key == "F4" {
				if b, ok := child.(*BookmarksFrame); !ok || b.SelectPos != 3 {
					t.Fatalf("expected bookmarks on slot 3, got %T", child)
				}
			} else if _, ok := child.(*driveBookmarkEditDialog); !ok {
				t.Fatalf("expected link editor, got %T", child)
			}
			child.ProcessKey(keyEvent(vtinput.VK_ESCAPE, 0))
			settleFrames(t)
			drainDriveMenuTasks()
			checkDriveMenuStack(t, menu)
			if menu.SelectPos != pos || menu.TopPos != top {
				t.Fatalf("position changed from %d/%d to %d/%d", pos, top, menu.SelectPos, menu.TopPos)
			}
		})
	}
}

func TestDriveMenuLinkEditorSurvivesDriveRefresh(t *testing.T) {
	pf, menu, place := driveMenuDialogSetup(t)
	menu.ProcessKey(keyEvent(vtinput.VK_INSERT, 0))
	settleFrames(t)
	editor := vtui.FrameManager.GetTopFrame().(*driveBookmarkEditDialog)
	checkDriveMenuStack(t, menu, editor)
	pf.refreshDriveMenuIfChanged(menu.VMenu, "before", "after")
	rebuilt := openDriveMenu()
	if rebuilt == nil || rebuilt == menu {
		t.Fatal("drive list change did not refresh the parent")
	}
	checkDriveMenuStack(t, rebuilt, editor)
	editor.finish(true, DriveBookmark{Name: "Test link", Path: place})
	settleFrames(t)
	menu = openDriveMenu()
	checkDriveMenuStack(t, menu)
	for i, item := range menu.Items {
		if strings.Contains(item.Text, "Test link") {
			menu.SetSelectPos(i)
			menu.ProcessKey(keyEvent(vtinput.VK_F4, 0))
			settleFrames(t)
			editor = vtui.FrameManager.GetTopFrame().(*driveBookmarkEditDialog)
			checkDriveMenuStack(t, menu, editor)
			editor.ProcessKey(keyEvent(vtinput.VK_ESCAPE, 0))
			settleFrames(t)
			checkDriveMenuStack(t, menu)
			return
		}
	}
	t.Fatal("saved link missing from drive menu")
}

func TestDriveMenuUpdatesUnderBookmarks(t *testing.T) {
	_, menu, _ := driveMenuDialogSetup(t)
	menu.ProcessKey(keyEvent(vtinput.VK_F4, 0))
	settleFrames(t)
	bookmarks := vtui.FrameManager.GetTopFrame().(*BookmarksFrame)
	checkDriveMenuStack(t, menu, bookmarks)
	bookmarks.ProcessKey(keyEvent(vtinput.VK_DELETE, 0))
	settleFrames(t)
	menu = openDriveMenu()
	checkDriveMenuStack(t, menu, bookmarks)
	for _, item := range menu.Items {
		if strings.HasPrefix(item.Text, "&3 ") {
			t.Fatal("cleared slot still shown in drive menu")
		}
	}
	bookmarks.ProcessKey(keyEvent(vtinput.VK_ESCAPE, 0))
	settleFrames(t)
	drainDriveMenuTasks()
	checkDriveMenuStack(t, menu)
}
