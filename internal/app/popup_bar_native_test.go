package app

import (
	"testing"

	"github.com/unxed/f4/internal/nativeui"
	"github.com/unxed/f4/internal/paneltest"
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtui"
)

// Native rendering can publish a scene between input events without ever
// drawing the terminal grid. Both exporters must resolve the top popup there.
func TestPopupKeyBarNativeSceneFollowsTopFrameWithoutPaint(t *testing.T) {
	defer paneltest.SwapFrameManager(t)()
	fm := vtui.FrameManager
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(80, 25)
	fm.Init(scr)
	fm.KeyBar = vtui.NewKeyBar()
	fm.KeyBar.SetVisible(true)
	fm.KeyBar.Normal[2] = "View"
	installPopupBar()

	check := func(want string) {
		t.Helper()
		state, ok := nativeui.BuildAppMenuState(nil)
		if !ok {
			t.Fatal("menu projection unavailable")
		}
		for _, scene := range []map[string]any{fm.ExportSemanticScene(), state} {
			keyBar, ok := scene["keyBar"].(map[string]any)
			if !ok {
				t.Fatalf("missing bar: %#v", scene)
			}
			if got := semantic.AppBool(keyBar["popup"]); got != (want != "") {
				t.Fatalf("popup state = %v when expecting %q", got, want)
			}
			if want == "" {
				continue
			}
			items := semantic.AppMapSlice(keyBar["items"])
			if len(items) != 12 || items[2]["text"] != want || len(semantic.AppMapSlice(keyBar["shortcuts"])) == 0 {
				t.Fatalf("wrong popup shortcuts for %q: %#v", want, keyBar)
			}
		}
	}
	check("")
	parent := vtui.NewVMenu("Outer")
	fm.PushMenu(parent)
	popupkeys.Bind(parent, func() []popupkeys.Action {
		return []popupkeys.Action{{Key: "F3", Label: "Outer action", Icon: "search"}}
	})
	check("Outer action")
	child := vtui.NewVMenu("Inner")
	fm.PushMenu(child)
	popupkeys.Bind(child, func() []popupkeys.Action {
		return []popupkeys.Action{{Key: "F3", Label: "Inner action", Icon: "pencil"}}
	})
	check("Inner action")
	fm.Pop()
	check("Outer action")
	fm.Pop()
	check("")
}
