package app

import (
	"github.com/unxed/f4/internal/dialog"
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// installPopupBar uses the same active frame for painting, hit testing and
// native presentation. The toolkit owns the ordinary panels/editor/viewer bar.
func installPopupBar() {
	fm := vtui.FrameManager
	var bar popupkeys.Bar
	filter := fm.EventFilter
	fm.EventFilter = func(e *vtinput.InputEvent) bool {
		bar.Observe(e)
		if bar.Mouse(e, fm.GetTopFrame()) {
			return true
		}
		return filter != nil && filter(e)
	}
	after := fm.AfterFrameShow
	fm.AfterFrameShow = func(scr *vtui.ScreenBuf, shown vtui.Frame) {
		if after != nil {
			after(scr, shown)
		}
		if fm.KeyBar == nil || fm.HideBars {
			return
		}
		frames := fm.GetActiveFrames(fm.ActiveIdx)
		if n := len(frames); n >= 2 && frames[n-2] == shown {
			popupkeys.Fit(frames[n-1], scr.Width(), scr.Height())
		}
	}
	paint := fm.OnRender
	fm.OnRender = func(scr *vtui.ScreenBuf) {
		if paint != nil {
			paint(scr)
		}
		popupkeys.Prune()
		top := fm.GetTopFrame()
		if top == nil || fm.KeyBar == nil || !fm.KeyBar.IsVisible() || fm.HideBars {
			bar.Clear()
			return
		}
		if m := fm.GetActiveMenuBar(); m != nil && m.Active && top.GetType() != vtui.TypeMenu && (!top.IsModal() || top.GetMenuBar() == m) {
			bar.Draw(scr, top, popupkeys.MenuBarActions())
			return
		}
		_, help := top.(*vtui.HelpView)
		_, markdown := top.(interface{ MarkdownSearchTopic() *vtui.HelpTopic })
		if help || markdown {
			bar.Draw(scr, top, dialog.HelpPopupKeys(top))
			return
		}
		actions, ok := popupkeys.Resolve(top)
		if !ok {
			bar.Clear()
			return
		}
		bar.Draw(scr, top, actions)
	}
	adapter := vtui.AppSceneAdapter
	vtui.AppSceneAdapter = func(ctx *vtui.SemanticContext, scene map[string]any) map[string]any {
		bar.DecorateScene(scene)
		if adapter != nil {
			return adapter(ctx, scene)
		}
		return scene
	}
}
