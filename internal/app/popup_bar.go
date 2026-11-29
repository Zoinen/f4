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
	active := func() (vtui.Frame, []popupkeys.Action) {
		popupkeys.Prune()
		top := fm.GetTopFrame()
		if top == nil || fm.KeyBar == nil || !fm.KeyBar.IsVisible() || fm.HideBars {
			return nil, nil
		}
		if m := fm.GetActiveMenuBar(); m != nil && m.Active && top.GetType() != vtui.TypeMenu && (!top.IsModal() || top.GetMenuBar() == m) {
			return top, popupkeys.MenuBarActions()
		}
		_, help := top.(*vtui.HelpView)
		_, markdown := top.(interface{ MarkdownSearchTopic() *vtui.HelpTopic })
		if help || markdown {
			return top, dialog.HelpPopupKeys(top)
		}
		actions, ok := popupkeys.ResolveBar(top)
		if !ok {
			return nil, nil
		}
		return top, actions
	}
	paint := fm.OnRender
	fm.OnRender = func(scr *vtui.ScreenBuf) {
		if paint != nil {
			paint(scr)
		}
		if top, actions := active(); top != nil {
			bar.Draw(scr, top, actions)
		} else {
			bar.Clear()
		}
	}
	fm.ExportPopupKeyBar = func(scene map[string]any) bool {
		if top, actions := active(); top != nil {
			bar.Update(top, actions)
			bar.DecorateScene(scene)
			return true
		}
		return false
	}
}
