package vtui

import (
	"fmt"
	"github.com/mattn/go-runewidth"
	"github.com/unxed/vtinput"
	"strings"
)

const SemanticSceneVersion = 2

// SemanticSceneAdapter позволяет приложению (например, f4) модифицировать
// сгенерированную сцену перед ее отправкой рендереру.
type SemanticSceneAdapter func(ctx *SemanticContext, baseScene map[string]any) map[string]any

var AppSceneAdapter SemanticSceneAdapter

// SemanticID генерирует уникальный ID для элемента.
func SemanticID(v any) string {
	if v == nil {
		return ""
	}
	if el, ok := v.(UIElement); ok {
		if id := el.GetId(); id != "" {
			return "id:" + id
		}
	}
	return fmt.Sprintf("%T:%p", v, v)
}

// ExportSemanticScene обходит все текущие экраны и фреймы, собирая полное дерево.
func (fm *frameManager) ExportSemanticScene() map[string]any {
	if fm == nil || fm.scr == nil {
		return nil
	}

	ctx := &SemanticContext{
		Width:        fm.scr.width,
		Height:       fm.scr.height,
		ActiveScreen: fm.ActiveIdx,
	}

	fm.SyncCurrentScreen()
	numbers := fm.WorkspaceTabNumbers()
	screens := make([]map[string]any, 0, len(fm.Screens))
	for i, screen := range fm.Screens {
		frames := make([]map[string]any, 0, len(screen.Frames))
		for _, frame := range screen.Frames {
			if node := semanticFrame(ctx, frame); node != nil {
				frames = append(frames, node)
			}
		}
		screens = append(screens, map[string]any{
			"index":       i,
			"number":      numbers[i],
			"active":      i == fm.ActiveIdx,
			"title":       screen.GetTitle(),
			"progress":    screen.GetProgress(),
			"attention":   screen.NeedsAttention(),
			"transparent": screen.Transparent,
			"frames":      frames,
		})
	}

	scene := map[string]any{
		"type":         "scene",
		"version":      SemanticSceneVersion,
		"width":        fm.scr.width,
		"height":       fm.scr.height,
		"activeScreen": fm.ActiveIdx,
		"screens":      screens,
	}

	if fm.ActiveIdx >= 0 && fm.ActiveIdx < len(screens) {
		scene["frames"] = screens[fm.ActiveIdx]["frames"]
	}

	if mb := fm.GetActiveMenuBar(); mb != nil {
		scene["menuBar"] = semanticMenuBar(mb)
	}
	fm.exportKeyBar(scene, false)
	if fm.currentToast != nil {
		scene["toast"] = map[string]any{"message": fm.currentToast.Message}
	}
	if len(fm.Screens) > 1 {
		scene["workspaceCount"] = len(fm.Screens)
	}
	scene["workspaceTabs"] = fm.semanticWorkspaceTabsWithNumbers(numbers)

	if AppSceneAdapter != nil {
		if adapted := AppSceneAdapter(ctx, scene); adapted != nil {
			return adapted
		}
	}
	return scene
}

// ExportSemanticSceneHeader exports only bounded global chrome. It resolves
// chrome ownership/labels from the active stack but never calls application
// SemanticProvider methods, so its cost is independent of catalogs/documents.
func (fm *frameManager) ExportSemanticSceneHeader() map[string]any {
	if fm == nil || fm.scr == nil {
		return nil
	}
	fm.SyncCurrentScreen()
	fm.refreshKeyBarOwner()
	scene := map[string]any{
		"type":          "scene",
		"version":       SemanticSceneVersion,
		"width":         fm.scr.width,
		"height":        fm.scr.height,
		"activeScreen":  fm.ActiveIdx,
		"workspaceTabs": fm.semanticWorkspaceTabs(),
	}
	if mb := fm.GetActiveMenuBar(); mb != nil {
		scene["menuBar"] = semanticMenuBar(mb)
	}
	fm.exportKeyBar(scene, true)
	if fm.currentToast != nil {
		scene["toast"] = map[string]any{"message": fm.currentToast.Message}
	}
	if len(fm.Screens) > 1 {
		scene["workspaceCount"] = len(fm.Screens)
	}
	return scene
}

func (fm *frameManager) semanticWorkspaceTabs() map[string]any {
	return fm.semanticWorkspaceTabsWithNumbers(fm.WorkspaceTabNumbers())
}

func (fm *frameManager) semanticWorkspaceTabsWithNumbers(numbers []int) map[string]any {
	mode := "multiple"
	switch fm.WorkspaceTabMode {
	case WorkspaceTabsAlways:
		mode = "always"
	case WorkspaceTabsOnCtrl, WorkspaceTabsWhileCtrl:
		mode = "ctrl"
	}

	hits := make(map[int]workspaceTabHit, len(fm.workspaceTabHits))
	for _, hit := range fm.workspaceTabHits {
		hits[hit.index] = hit
	}
	tabs := make([]map[string]any, 0, len(fm.Screens))
	for i, screen := range fm.Screens {
		tooltip := screen.GetMenuInfo()
		tab := map[string]any{
			"id":                fmt.Sprintf("workspace-tab-%d", screen.Number),
			"kind":              "tab",
			"index":             i,
			"number":            numbers[i],
			"text":              screen.getTabContentTitle(),
			"marker":            screen.GetTabMarker(),
			"tooltipPrimary":    strings.TrimSpace(tooltip.Primary),
			"tooltipSecondary":  strings.TrimSpace(tooltip.Secondary),
			"shortcutAvailable": fm.WorkspaceAltNumberSwitch && numbers[i] >= 1 && numbers[i] <= 10,
			"active":            i == fm.ActiveIdx,
			"selected":          i == fm.ActiveIdx,
			"attention":         screen.NeedsAttention(),
			"progress":          screen.GetProgress(),
			"visible":           fm.workspaceTabsVisible(),
			"action":            "workspace.activate",
			"closable":          true,
			"closeAction":       "workspace.close",
		}
		if screen.TabName != "" {
			tab["customName"] = screen.TabName
		}
		if screen.TabIcon != "" {
			tab["customIcon"] = screen.TabIcon
		}
		if screen.tabGroup != 0 {
			tab["groupId"] = fmt.Sprintf("group-%d", screen.tabGroup)
		}
		// Export the typed surface identity in the shared tab model itself.
		// Header-only/incremental scene exports do not include serialized
		// screen frames, so deriving this only in an application adapter would
		// make those updates fall back to the panels icon.
		for frameIndex := len(screen.Frames) - 1; frameIndex >= 0; frameIndex-- {
			provider, ok := screen.Frames[frameIndex].(WorkspaceTabSurfaceProvider)
			if !ok {
				continue
			}
			if surfaceKind := strings.TrimSpace(provider.GetWorkspaceTabSurfaceKind()); surfaceKind != "" {
				tab["surfaceKind"] = surfaceKind
				// A temporary prompt must not replace its workspace's icon.
				if surfaceKind == "dialog" {
					continue
				}
				break
			}
		}
		if hit, ok := hits[i]; ok {
			tab["x"] = hit.x1
			tab["y"] = 0
			tab["w"] = hit.x2 - hit.x1 + 1
			tab["h"] = 1
		}
		tabs = append(tabs, tab)
	}

	counterText := fm.workspaceCounterText()
	counterWidth := runewidth.StringWidth(counterText)
	counter := map[string]any{
		"id":      "workspace-counter",
		"kind":    "status",
		"text":    counterText,
		"current": fm.ActiveIdx + 1,
		"total":   len(fm.Screens),
		"visible": len(fm.Screens) > 1,
		"action":  "workspace.menu",
		"y":       0,
		"h":       1,
	}
	if fm.scr != nil && counterWidth > 0 {
		counter["x"] = fm.scr.width - counterWidth
		counter["w"] = counterWidth
	}

	newTab := map[string]any{
		"id":      "workspace-new",
		"kind":    "button",
		"text":    "+",
		"visible": fm.workspaceTabsVisible() && fm.workspaceNewTabX >= 0,
		"action":  "workspace.new",
		"y":       0,
		"w":       1,
		"h":       1,
	}
	if fm.workspaceNewTabX >= 0 {
		newTab["x"] = fm.workspaceNewTabX
	}

	width := 0
	if fm.scr != nil {
		width = fm.scr.width - counterWidth
		if width < 0 {
			width = 0
		}
	}
	return map[string]any{
		"id":          "workspace-tabs",
		"kind":        "tablist",
		"visible":     fm.workspaceTabsVisible(),
		"hidden":      fm.workspaceTabsHidden,
		"mode":        mode,
		"reserved":    fm.WorkspaceTopInset() > 0,
		"x":           0,
		"y":           0,
		"w":           width,
		"h":           1,
		"activeIndex": fm.ActiveIdx,
		"activeNumber": func() int {
			if fm.ActiveIdx >= 0 && fm.ActiveIdx < len(fm.Screens) {
				return numbers[fm.ActiveIdx]
			}
			return 0
		}(),
		"tabs":    tabs,
		"newTab":  newTab,
		"counter": counter,
	}
}

// HandleSemanticAction глобально маршрутизирует семантические действия во vtui
func (fm *frameManager) HandleSemanticAction(action map[string]any) bool {
	if fm == nil || action == nil {
		return false
	}
	if kind, _ := action["kind"].(string); kind == "command" {
		return fm.EmitCommand(semanticInt(action["command"]), action["args"])
	}
	actionName := semanticString(action["action"])
	target := semanticString(action["target"])
	if actionName == "toast.dismiss" && (target == "" || target == "toast") {
		return fm.DismissToast()
	}
	if actionName == "workspace.new" || ((actionName == "activate" || actionName == "control.activate") && target == "workspace-new") {
		return fm.EmitCommand(CmResize, "fork")
	}
	if actionName == "workspace.menu" || ((actionName == "activate" || actionName == "control.activate") && target == "workspace-counter") {
		fm.showScreensMenu()
		fm.Redraw()
		return true
	}
	if actionName == "workspace.close" || actionName == "tab.close" || (actionName == "close" && strings.HasPrefix(target, "workspace-tab-")) {
		idx := -1
		if raw, ok := action["index"]; ok {
			idx = semanticInt(raw)
		} else {
			for i, screen := range fm.Screens {
				if target == fmt.Sprintf("workspace-tab-%d", screen.Number) {
					idx = i
					break
				}
			}
		}
		if idx >= 0 && idx < len(fm.Screens) {
			fm.CloseScreen(idx)
			return true
		}
		return false
	}
	if actionName == "workspace.rename" || actionName == "workspace.setIcon" {
		value, ok := action["value"].(string)
		if !ok || strings.ContainsAny(value, "\x00\r\n") {
			return false
		}
		for _, screen := range fm.Screens {
			if target != fmt.Sprintf("workspace-tab-%d", screen.Number) {
				continue
			}
			if actionName == "workspace.rename" {
				screen.TabName = strings.TrimSpace(value)
			} else {
				screen.TabIcon = strings.TrimSpace(value)
			}
			fm.Redraw()
			return true
		}
		return false
	}
	if actionName == "workspace.move" {
		after, _ := action["after"].(bool)
		detach, _ := action["detach"].(bool)
		return fm.reorderWorkspaceTabs(target, semanticString(action["anchor"]), after, detach)
	}
	if actionName == "workspace.activatePrevious" {
		if fm.ActiveIdx < 0 || fm.ActiveIdx >= len(fm.Screens) ||
			target != fmt.Sprintf("workspace-tab-%d", fm.Screens[fm.ActiveIdx].Number) {
			return false
		}
		fm.switchPreviousScreen()
		return true
	}
	if actionName == "workspace.activate" || actionName == "tab.activate" ||
		((actionName == "activate" || actionName == "control.activate") && strings.HasPrefix(target, "workspace-tab-")) {
		idx := -1
		if raw, ok := action["index"]; ok {
			idx = semanticInt(raw)
		} else {
			for i, screen := range fm.Screens {
				if target == fmt.Sprintf("workspace-tab-%d", screen.Number) {
					idx = i
					break
				}
			}
		}
		if idx >= 0 && idx < len(fm.Screens) {
			fm.SwitchScreen(idx)
			return true
		}
		return false
	}
	if semanticString(action["action"]) == "menu_bar_activate" || semanticString(action["action"]) == "menuBar.activate" {
		if mb := fm.GetActiveMenuBar(); mb != nil {
			idx := semanticInt(action["index"])
			if idx >= 0 && idx < len(mb.Items) {
				mb.Active = true
				mb.ActivateSubMenu(idx)
				fm.Redraw()
				return true
			}
		}
	}

	activeIdx := fm.ActiveIdx
	frames := fm.GetActiveFrames(activeIdx)

	target = semanticString(action["target"])
	for i := len(frames) - 1; i >= 0; i-- {
		if target == "" {
			if h, ok := frames[i].(SemanticActionHandler); ok && h.HandleSemanticAction(action) {
				fm.Redraw()
				return true
			}
		} else {
			if h, ok := frames[i].(SemanticActionHandler); ok {
				if h.HandleSemanticAction(action) {
					fm.Redraw()
					return true
				}
			}
		}
	}
	return false
}

func semanticFrame(ctx *SemanticContext, frame Frame) map[string]any {
	if frame == nil {
		return nil
	}
	if sp, ok := frame.(SemanticProvider); ok {
		if node := sp.SemanticNode(ctx); node != nil {
			return node
		}
	}

	x1, y1, x2, y2 := frame.GetPosition()
	base := map[string]any{
		"id":       SemanticID(frame),
		"title":    strings.TrimSpace(frame.GetTitle()),
		"type":     int(frame.GetType()),
		"x":        x1,
		"y":        y1,
		"w":        x2 - x1 + 1,
		"h":        y2 - y1 + 1,
		"modal":    frame.IsModal(),
		"busy":     frame.IsBusy(),
		"progress": frame.GetProgress(),
		"shadow":   frame.HasShadow(),
	}

	base["kind"] = "fallback"
	base["fallback"] = true
	base["reason"] = fmt.Sprintf("unsupported frame %T", frame)
	return base
}

// Рекурсивный экспорт потомков для контейнеров
func semanticChildren(ctx *SemanticContext, children []UIElement) []map[string]any {
	var nodes []map[string]any
	for _, child := range children {
		if child == nil {
			continue
		}
		if sp, ok := child.(SemanticProvider); ok {
			if node := sp.SemanticNode(ctx); node != nil {
				node["visible"] = semanticElementVisible(child)
				if alignment := semanticElementHorizontalAlignment(child); alignment != "" {
					node["horizontalAlignment"] = alignment
				}
				nodes = append(nodes, node)
				continue
			}
		}
		x1, y1, x2, y2 := child.GetPosition()
		node := map[string]any{
			"horizontalAlignment": semanticElementHorizontalAlignment(child),
			"id":                  SemanticID(child),
			"kind":                "widget",
			"x":                   x1,
			"y":                   y1,
			"w":                   x2 - x1 + 1,
			"h":                   y2 - y1 + 1,
			"visible":             semanticElementVisible(child),
			"focused":             child.IsFocused(),
			"disabled":            child.IsDisabled(),
		}
		// Auto-generated IDs are local to a container. Read passive controls
		// here, while we have the exact element that owns the displayed text.
		switch el := child.(type) {
		case *Text:
			node["kind"], node["text"], node["hotkey"] = "text", el.cleanText, stringOrEmpty(el.hotkey)
		case *DynamicText:
			node["kind"], node["text"], node["hotkey"] = "text", el.cleanText, stringOrEmpty(el.hotkey)
		case *VText:
			node["kind"], node["text"] = "text", el.Content
		case *Separator:
			node["kind"], node["text"] = "separator", el.GetText()
		}
		nodes = append(nodes, node)
	}
	return nodes
}

func semanticElementHorizontalAlignment(element UIElement) string {
	if aligned, ok := element.(interface{ semanticHorizontalAlignment() string }); ok {
		return aligned.semanticHorizontalAlignment()
	}
	return ""
}

func semanticElementVisible(element UIElement) bool {
	if state, ok := element.(interface {
		semanticVisibility() (visible, explicit bool)
	}); ok {
		visible, explicit := state.semanticVisibility()
		if !explicit {
			// Group.Show makes untouched children visible.  A semantic scene can
			// be published immediately after Push, before that first cell render,
			// so the zero-value physical flag is not a hidden-state declaration.
			return true
		}
		return visible
	}
	return element.IsVisible()
}

func handleSemanticChildrenAction(children []UIElement, target string, action map[string]any) bool {
	for _, child := range children {
		if SemanticID(child) == target {
			if h, ok := child.(SemanticActionHandler); ok {
				return h.HandleSemanticAction(action)
			}
		}
		if c, ok := child.(Container); ok {
			if handleSemanticChildrenAction(c.GetChildren(), target, action) {
				return true
			}
		}
	}
	return false
}

// --- Реализация семантики для базовых компонентов vtui ---
//
// A disabled control ignores semantic actions exactly as it ignores the
// keyboard and the mouse: an external GUI or an automation script must not be
// able to toggle, select, edit or focus what the user cannot. SetDisabled drops
// focus for the same reason, so "focus" on a disabled control is refused too.

func (w *Window) GetWorkspaceTabSurfaceKind() string {
	if w.Modal {
		return "dialog"
	}
	return ""
}

func (w *Window) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := w.GetPosition()
	kind := "window"
	if w.Modal {
		kind = "dialog"
	}
	node := map[string]any{
		"id":        SemanticID(w),
		"kind":      kind,
		"title":     strings.TrimSpace(w.GetTitle()),
		"x":         x1,
		"y":         y1,
		"w":         x2 - x1 + 1,
		"h":         y2 - y1 + 1,
		"modal":     w.Modal,
		"busy":      w.IsBusy(),
		"progress":  w.GetProgress(),
		"shadow":    w.HasShadow(),
		"showClose": w.ShowClose,
		"showZoom":  w.ShowZoom,
		"isWarning": w.IsWarning,
		"bodyIcon":  w.BodyIcon,
	}
	if w.SemanticLayout != "" {
		node["layout"] = w.SemanticLayout
	}
	if w.rootGroup != nil {
		children := semanticChildren(ctx, w.rootGroup.GetChildren())
		if w.messageText != nil {
			// Export one original paragraph block; console labels are presentation
			// artifacts, including any truncation imposed by terminal height.
			body := map[string]any{"id": SemanticID(w) + "-message", "kind": "text",
				"text": *w.messageText, "wrapText": true, "visible": true, "horizontalAlignment": "center",
				"x": x1 + 2, "y": y1 + 1, "w": max(1, x2-x1-3), "h": 1}
			semantic := []map[string]any{body}
			firstButtonY := -1
			for _, child := range children {
				if child["kind"] != "button" {
					continue
				}
				if firstButtonY < 0 {
					firstButtonY = semanticInt(child["y"])
				}
				child["y"] = y1 + 3 + semanticInt(child["y"]) - firstButtonY
				semantic = append(semantic, child)
			}
			children = semantic
		}
		node["children"] = children
	}
	return node
}

func (w *Window) HandleSemanticAction(action map[string]any) bool {
	target := semanticString(action["target"])
	if SemanticID(w) == target {
		switch semanticString(action["action"]) {
		case "close", "dialog.close", "window.close":
			w.Close()
			return true
		case "dialog.geometry", "window.geometry":
			newWidth := semanticInt(action["w"])
			newHeight := semanticInt(action["h"])
			positionOnly, _ := action["positionOnly"].(bool)
			if !positionOnly && (newWidth < 1 || newHeight < 1) {
				return false
			}
			x1, y1, _, _ := w.GetPosition()
			if !positionOnly {
				w.ChangeSize(newWidth, newHeight)
			}
			w.MoveRelative(semanticInt(action["x"])-x1,
				semanticInt(action["y"])-y1)
			return true
		}
	}
	if w.rootGroup != nil {
		return w.rootGroup.HandleSemanticAction(action)
	}
	return false
}

// A group remembers a local focus target even if another branch owns the
// keyboard. Suppress active decorations in the snapshot only, keeping the
// cursor and selection range for when the user returns to this group.
func clearSemanticFocus(children []map[string]any) {
	for _, child := range children {
		if child["focused"] == true {
			child["focused"] = false
		}
		if child["selectionActive"] == true {
			child["selectionActive"] = false
		}
		if nested, ok := child["children"].([]map[string]any); ok {
			clearSemanticFocus(nested)
		}
	}
}

func (g *Group) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := g.GetPosition()
	children := semanticChildren(ctx, g.GetChildren())
	if !g.IsFocused() {
		clearSemanticFocus(children)
	}
	return map[string]any{
		"id":       SemanticID(g),
		"kind":     "group",
		"x":        x1,
		"y":        y1,
		"w":        x2 - x1 + 1,
		"h":        y2 - y1 + 1,
		"visible":  g.IsVisible(),
		"focused":  g.IsFocused(),
		"children": children,
	}
}

// SemanticNode preserves the visual frame metadata that distinguishes a
// GroupBox from the borderless Group embedded inside it.  Without this
// override Go promotes Group.SemanticNode, so semantic frontends receive the
// children but cannot render either the box or its caption.
func (gb *GroupBox) SemanticNode(ctx *SemanticContext) map[string]any {
	node := gb.Group.SemanticNode(ctx)
	node["title"] = strings.TrimSpace(gb.cleanText)
	node["hotkey"] = stringOrEmpty(gb.hotkey)
	node["bordered"] = true
	return node
}

// Semantic control interactions bypass the console mouse focus path.
func semanticActionMovesFocus(action string) bool {
	switch action {
	case "focus", "control.focus", "open", "control.open",
		"activate", "control.activate", "toggle", "control.toggle", "select", "control.select", "control.sort", "control.search":
		return true
	}
	return false
}

func (g *Group) HandleSemanticAction(action map[string]any) bool {
	target := semanticString(action["target"])
	actionName := semanticString(action["action"])
	if SemanticID(g) == target {
		switch actionName {
		case "focus", "control.focus":
			g.SetFocus(true)
			return true
		}
	}

	for index, child := range g.items {
		if SemanticID(child) == target {
			if h, ok := child.(SemanticActionHandler); ok {
				// Semantic mouse actions bypass Group.ProcessMouse, which is
				// normally responsible for moving the focus index. Qt control
				// interactions must therefore perform that transfer here,
				// before the control handles the action.
				if semanticActionMovesFocus(actionName) &&
					child.CanFocus() && !child.IsDisabled() {
					g.setFocus(index)
				}
				return h.HandleSemanticAction(action)
			}
		}
		if c, ok := child.(Container); ok {
			// A semantic action routed from Qt bypasses the normal mouse path at
			// every level of a nested dialog. Let nested focus containers update
			// their own focus index first, then select that container in this
			// group so subsequent keyboard events reach the same control.
			if h, ok := child.(SemanticActionHandler); ok &&
				h.HandleSemanticAction(action) {
				if semanticActionMovesFocus(actionName) &&
					child.CanFocus() && !child.IsDisabled() {
					g.setFocus(index)
				}
				return true
			}
			if handleSemanticChildrenAction(c.GetChildren(), target, action) {
				return true
			}
		}
	}
	return false
}

func (b *Button) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := b.GetPosition()
	return map[string]any{
		"id":       SemanticID(b),
		"kind":     "button",
		"x":        x1,
		"y":        y1,
		"w":        x2 - x1 + 1,
		"h":        y2 - y1 + 1,
		"visible":  b.IsVisible(),
		"focused":  b.IsFocused(),
		"disabled": b.IsDisabled(),
		"text":     b.caption,
		"hotkey":   stringOrEmpty(b.hotkey),
		"default":  b.IsEnterDefault(),
	}
}

func (b *Button) HandleSemanticAction(action map[string]any) bool {
	if b.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "activate", "control.activate":
		return b.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
	case "focus", "control.focus":
		b.SetFocus(true)
		return true
	}
	return false
}

func (cb *Checkbox) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := cb.GetPosition()
	return map[string]any{
		"id":         SemanticID(cb),
		"kind":       "checkbox",
		"x":          x1,
		"y":          y1,
		"w":          x2 - x1 + 1,
		"h":          y2 - y1 + 1,
		"visible":    cb.IsVisible(),
		"focused":    cb.IsFocused(),
		"disabled":   cb.IsDisabled(),
		"text":       cb.cleanText,
		"hotkey":     stringOrEmpty(cb.hotkey),
		"state":      cb.State,
		"threeState": cb.ThreeState,
	}
}

func (cb *Checkbox) HandleSemanticAction(action map[string]any) bool {
	if cb.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "toggle", "control.toggle":
		cb.Toggle()
		return true
	case "focus", "control.focus":
		cb.SetFocus(true)
		return true
	}
	return false
}

func (cg *CheckGroup) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := cg.GetPosition()
	return map[string]any{
		"id":         SemanticID(cg),
		"kind":       "checkGroup",
		"x":          x1,
		"y":          y1,
		"w":          x2 - x1 + 1,
		"h":          y2 - y1 + 1,
		"visible":    cg.IsVisible(),
		"focused":    cg.IsFocused(),
		"disabled":   cg.IsDisabled(),
		"items":      cg.Items,
		"states":     cg.States,
		"focusIndex": cg.focusIdx,
		"columns":    cg.Columns,
	}
}

func (cg *CheckGroup) HandleSemanticAction(action map[string]any) bool {
	if cg.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "select", "control.select":
		idx := semanticInt(action["index"])
		if idx >= 0 && idx < len(cg.Items) {
			cg.focusIdx = idx
			cg.States[idx] = !cg.States[idx]
			cg.NotifyChange()
			return true
		}
	case "focus", "control.focus":
		cg.SetFocus(true)
		return true
	}
	return false
}

func (rg *RadioGroup) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := rg.GetPosition()
	return map[string]any{
		"id":         SemanticID(rg),
		"kind":       "radioGroup",
		"x":          x1,
		"y":          y1,
		"w":          x2 - x1 + 1,
		"h":          y2 - y1 + 1,
		"visible":    rg.IsVisible(),
		"focused":    rg.IsFocused(),
		"disabled":   rg.IsDisabled(),
		"items":      rg.Items,
		"selected":   rg.Selected,
		"focusIndex": rg.focusIdx,
		"columns":    rg.Columns,
	}
}

func (rg *RadioGroup) HandleSemanticAction(action map[string]any) bool {
	if rg.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "select", "control.select":
		idx := semanticInt(action["index"])
		if idx >= 0 && idx < len(rg.Items) {
			rg.focusIdx = idx
			if rg.Selected != idx {
				rg.Selected = idx
				if rg.OnChange != nil {
					rg.OnChange(idx)
				}
				rg.FireAction(nil, idx)
			}
			return true
		}
	case "focus", "control.focus":
		rg.SetFocus(true)
		return true
	}
	return false
}

// ListBox retains its single-column semantic contract independently of Table.
func (lb *ListBox) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := lb.GetPosition()
	items := append([]string{}, lb.Items...)
	if provider := lb.GetRowProvider(); provider != nil {
		items = make([]string, provider.RowCount())
		for i := range items {
			if row := provider.Row(i); len(row) > 0 {
				items[i] = row[0]
			}
		}
	}
	return map[string]any{
		"id": SemanticID(lb), "kind": "listBox",
		"x": x1, "y": y1, "w": x2 - x1 + 1, "h": y2 - y1 + 1,
		"visible": lb.IsVisible(), "focused": lb.IsFocused(),
		"disabled": lb.IsDisabled(), "items": items,
		"cursor": lb.SelectPos, "top": lb.TopPos,
	}
}

func (lb *ListBox) HandleSemanticAction(action map[string]any) bool {
	if lb.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "select", "control.select":
		idx := semanticInt(action["index"])
		if idx >= 0 && idx < lb.ItemCount {
			previous := lb.SelectPos
			lb.SetSelectPos(idx)
			if lb.SelectPos != previous && lb.OnSelect != nil {
				lb.OnSelect(lb.SelectPos)
			}
			return true
		}
	case "focus", "control.focus":
		lb.SetFocus(true)
		return true
	}
	return false
}

func (cb *ComboBox) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := cb.GetPosition()
	var items []map[string]any
	if cb.Menu != nil {
		for i, item := range cb.Menu.Items {
			clean, hotkey, _ := ParseAmpersandString(item.AccentPrefix + item.Text)
			row := map[string]any{
				"index":     i,
				"text":      clean,
				"rawText":   item.AccentPrefix + item.Text,
				"hotkey":    stringOrEmpty(hotkey),
				"shortcut":  item.Shortcut,
				"command":   item.Command,
				"separator": item.Separator,
			}
			if len(item.Details) > 0 {
				row["details"] = item.Details
			}
			items = append(items, row)
		}
	}

	return map[string]any{
		"id":           SemanticID(cb),
		"kind":         "comboBox",
		"x":            x1,
		"y":            y1,
		"w":            x2 - x1 + 1,
		"h":            y2 - y1 + 1,
		"visible":      cb.IsVisible(),
		"focused":      cb.IsFocused(),
		"disabled":     cb.IsDisabled(),
		"text":         cb.Edit.GetText(),
		"dropdownOnly": cb.DropdownOnly,
		"items":        items,
		"selected":     cb.Menu.SelectPos,
	}
}

func (cb *ComboBox) HandleSemanticAction(action map[string]any) bool {
	if cb.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "open", "control.open":
		cb.Open()
		return true
	case "select", "control.select":
		idx := semanticInt(action["index"])
		if cb.Menu != nil && idx >= 0 && idx < len(cb.Menu.Items) {
			cb.Menu.SetSelectPos(idx)
			cb.Edit.SetText(cb.Menu.Items[idx].Text)
			if cb.Menu.OnAction != nil {
				cb.Menu.OnAction(idx)
			}
			return true
		}
	case "focus", "control.focus":
		cb.SetFocus(true)
		return true
	}
	return false
}

func (e *Edit) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := e.GetPosition()
	node := map[string]any{
		"id":       SemanticID(e),
		"kind":     "edit",
		"x":        x1,
		"y":        y1,
		"w":        x2 - x1 + 1,
		"h":        y2 - y1 + 1,
		"visible":  e.IsVisible(),
		"focused":  e.IsFocused(),
		"disabled": e.IsDisabled(),
		"text":     e.GetText(),
		"cursor":   e.curPos,
		"left":     e.leftPos,
		"password": e.PasswordMode,
		// NewEdit starts with a dormant SelectAll range so the first character
		// replaces the default value. It is not painted as an active selection
		// until the control owns semantic focus.
		"selectionActive": e.IsFocused() && e.selStart >= 0 && e.selEnd > e.selStart,
		"selectionStart":  e.selStart,
		"selectionEnd":    e.selEnd,
		"history":         e.ShowHistoryButton,
		"canUndo":         e.CanUndo(),
		"canRedo":         e.CanRedo(),
	}
	if e.blockSelection {
		node["blockSelection"] = true
		node["blockAnchorRow"] = e.blockAnchorRow
		node["blockAnchorColumn"] = e.blockAnchorColumn
		node["blockFocusRow"] = e.blockFocusRow
		node["blockFocusColumn"] = e.blockFocusColumn
	}
	return node
}

func (e *Edit) HandleSemanticAction(action map[string]any) bool {
	if e.IsDisabled() {
		return false
	}
	switch semanticString(action["action"]) {
	case "control.undo":
		return e.Undo()
	case "control.redo":
		return e.Redo()
	case "control.history":
		e.OpenHistory()
		return true
	case "select", "control.select":
		e.undoMerge = false
		anchor := e.semanticCursor(semanticInt(action["anchor"]))
		cursor := e.semanticCursor(semanticInt(action["cursor"]))
		block, _ := action["block"].(bool)
		if block && e.Multiline {
			e.SetMultilineBlockSelection(anchor, cursor)
		} else {
			e.ClearSelection()
			e.selAnchor = anchor
			e.curPos = cursor
			e.endSelection()
			e.ScreenObject.NotifyChange()
		}
		DebugLog("[FIX:edit-native-selection] anchor=%d cursor=%d", e.selAnchor, e.curPos)
		return true
	case "set_text", "control.setText":
		e.ReplaceText(semanticString(action["text"]))
		if e.OnTextChange != nil {
			e.OnTextChange(e.GetText())
		}
		return true
	case "insert_text", "control.insertText":
		e.InsertString(semanticString(action["text"]))
		return true
	case "focus", "control.focus":
		e.SetFocus(true)
		return true
	}
	return false
}

// Native edit positions count runes, matching SemanticNode. Clamp malformed
// offsets and keep pointers outside the interior of a rendered cluster.
func (e *Edit) semanticCursor(offset int) int {
	offset = max(0, min(offset, len(e.text)))
	// Terminal clusters omit line breaks, but a multiline caret may sit on
	// either side of one, including between consecutive empty lines.
	if e.Multiline && offset > 0 && offset < len(e.text) &&
		(e.text[offset] == '\n' || e.text[offset-1] == '\n') {
		return offset
	}
	if offset > 0 && offset < len(e.text) {
		// Adjacent printable ASCII runes are always separate terminal clusters.
		// Native pointer updates must not segment the entire input for this case.
		left, right := e.text[offset-1], e.text[offset]
		if left >= ' ' && left <= '~' && right >= ' ' && right <= '~' {
			return offset
		}
		offset = e.prevClusterBoundary(offset + 1)
	}
	return offset
}

func (pb *ProgressBar) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := pb.GetPosition()
	return map[string]any{
		"id":      SemanticID(pb),
		"kind":    "progressBar",
		"x":       x1,
		"y":       y1,
		"w":       x2 - x1 + 1,
		"h":       y2 - y1 + 1,
		"visible": pb.IsVisible(),
		"percent": pb.Percent,
	}
}

func (sb *ScrollBar) SemanticNode(ctx *SemanticContext) map[string]any {
	x1, y1, x2, y2 := sb.GetPosition()
	return map[string]any{
		"id":      SemanticID(sb),
		"kind":    "scrollBar",
		"x":       x1,
		"y":       y1,
		"w":       x2 - x1 + 1,
		"h":       y2 - y1 + 1,
		"visible": sb.IsVisible(),
		"value":   sb.Value,
		"min":     sb.Min,
		"max":     sb.Max,
	}
}

func (sb *ScrollBar) HandleSemanticAction(action map[string]any) bool {
	switch semanticString(action["action"]) {
	case "scroll", "control.scroll":
		val := semanticInt(action["value"])
		sb.scroll(val)
		return true
	}
	return false
}

func (m *VMenu) HandleSemanticAction(action map[string]any) bool {
	target := semanticString(action["target"])
	if SemanticID(m) == target {
		switch semanticString(action["action"]) {
		case "menu.geometry":
			w := m.windowControl()
			if w == nil || semanticInt(action["w"]) < 1 || semanticInt(action["h"]) < 1 {
				return false
			}
			w.ChangeSize(semanticInt(action["w"]), semanticInt(action["h"]))
			w.MoveRelative(semanticInt(action["x"])-w.X1, semanticInt(action["y"])-w.Y1)
			m.SetPosition(w.X1, w.Y1, w.X2, w.Y2)
			m.SetSelectPos(m.SelectPos)
			return true
		case "close", "menu.close":
			m.Close()
			return true
		case "menu_activate", "menu.activate":
			idx := semanticInt(action["index"])
			if idx >= 0 && idx < len(m.Items) && !m.Items[idx].Separator {
				// A legacy full-list client may request a hidden item. A
				// visible submenu, however, must retain its filtered parent.
				if m.filtering() && rowOfItem(m.visibleRows(), idx) < 0 {
					m.ClearFilter()
				}
				m.SetSelectPos(idx)
				return m.ProcessKey(&vtinput.InputEvent{Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN})
			}
		}
	}
	return false
}

func semanticMenuBar(mb *MenuBar) map[string]any {
	if mb == nil {
		return nil
	}
	items := make([]map[string]any, 0, len(mb.Items))
	for i, item := range mb.Items {
		clean, hotkey, _ := ParseAmpersandString(item.Label)
		itemX := mb.GetItemX(i)

		itemW := 0
		if i < len(mb.Items)-1 {
			itemW = mb.GetItemX(i+1) - itemX
		} else {
			itemW = StringWidth("  " + clean + "  ")
		}

		subItems := make([]map[string]any, 0, len(item.SubItems))
		for j, sub := range item.SubItems {
			subClean, subHotkey, _ := ParseAmpersandString(sub.Text)
			subItem := map[string]any{
				"index":     j,
				"text":      subClean,
				"rawText":   sub.Text,
				"hotkey":    stringOrEmpty(subHotkey),
				"shortcut":  sub.Shortcut,
				"command":   sub.Command,
				"separator": sub.Separator,
			}
			if sub.Icon != "" {
				subItem["icon"] = sub.Icon
			}
			if sub.IconColor != "" {
				subItem["iconColor"] = sub.IconColor
			}
			subItems = append(subItems, subItem)
		}

		category := map[string]any{
			"index":    i,
			"x":        itemX,
			"w":        itemW,
			"text":     clean,
			"rawText":  item.Label,
			"hotkey":   stringOrEmpty(hotkey),
			"command":  item.Command,
			"disabled": false,
			"items":    subItems,
		}
		if item.ID != "" {
			category["id"] = item.ID
		}
		items = append(items, category)
	}
	x1, y1, x2, y2 := mb.GetPosition()
	return map[string]any{
		"id":       SemanticID(mb),
		"kind":     "menuBar",
		"x":        x1,
		"y":        y1,
		"w":        x2 - x1 + 1,
		"h":        y2 - y1 + 1,
		"active":   mb.Active,
		"selected": mb.SelectPos,
		"items":    items,
	}
}

// Popup exporters own every visible button. Resolve the ordinary command
// labels only when that bar will actually cross the native UI boundary.
func (fm *frameManager) exportKeyBar(scene map[string]any, refreshLabels bool) {
	if fm.KeyBar == nil {
		return
	}
	if fm.ExportPopupKeyBar != nil && fm.ExportPopupKeyBar(scene) {
		kb := scene["keyBar"].(map[string]any)
		kb["id"] = SemanticID(fm.KeyBar)
		kb["kind"] = "keyBar"
		_, _, modifier := fm.KeyBar.activeRow()
		kb["modifier"] = modifier
		return
	}
	if refreshLabels {
		fm.refreshKeyBarLabels()
	}
	scene["keyBar"] = semanticKeyBar(fm.KeyBar)
}

func semanticKeyBar(kb *KeyBar) map[string]any {
	labels, disabled, modifier := kb.activeRow()
	variants := []struct {
		modifier string
		labels   KeyBarLabels
		icons    KeyBarIconNames
		disabled KeyBarDisabled
	}{
		{modifier: "normal", labels: kb.Normal, icons: kb.NormalIcons, disabled: kb.NormalDisabled},
		{modifier: "shift", labels: kb.Shift, icons: kb.ShiftIcons, disabled: kb.ShiftDisabled},
		{modifier: "ctrl", labels: kb.Ctrl, icons: kb.CtrlIcons, disabled: kb.CtrlDisabled},
		{modifier: "alt", labels: kb.Alt, icons: kb.AltIcons, disabled: kb.AltDisabled},
		{modifier: "ctrl+shift", labels: kb.CtrlShift, icons: kb.CtrlShiftIcons, disabled: kb.CtrlShiftDisabled},
		{modifier: "alt+shift", labels: kb.AltShift, icons: kb.AltShiftIcons, disabled: kb.AltShiftDisabled},
		{modifier: "ctrl+alt", labels: kb.CtrlAlt, icons: kb.CtrlAltIcons, disabled: kb.CtrlAltDisabled},
	}
	var icons KeyBarIconNames
	for _, variant := range variants {
		if variant.modifier == modifier {
			icons = variant.icons
			break
		}
	}
	items := make([]map[string]any, 0, len(labels))
	for i, label := range labels {
		item := map[string]any{
			"index":    i,
			"key":      fmt.Sprintf("F%d", i+1),
			"text":     label,
			"disabled": disabled[i],
		}
		if icons[i] != "" {
			item["icon"] = icons[i]
		}
		alternatives := make([]map[string]any, 0, len(variants)-1)
		for _, variant := range variants {
			if variant.modifier == modifier || variant.labels[i] == "" {
				continue
			}
			alternative := map[string]any{
				"modifier": variant.modifier,
				"text":     variant.labels[i],
				"disabled": variant.disabled[i],
			}
			if variant.icons[i] != "" {
				alternative["icon"] = variant.icons[i]
			}
			alternatives = append(alternatives, alternative)
		}
		if len(alternatives) > 0 {
			item["alternatives"] = alternatives
		}
		items = append(items, item)
	}
	x1, y1, x2, y2 := kb.GetPosition()
	return map[string]any{
		"id":       SemanticID(kb),
		"kind":     "keyBar",
		"x":        x1,
		"y":        y1,
		"w":        x2 - x1 + 1,
		"h":        y2 - y1 + 1,
		"visible":  kb.IsVisible(),
		"modifier": modifier,
		"items":    items,
	}
}

func stringOrEmpty(r rune) string {
	if r == 0 {
		return ""
	}
	return string(r)
}

func semanticString(v any) string {
	if s, ok := v.(string); ok {
		return s
	}
	return ""
}

func semanticInt(v any) int {
	switch n := v.(type) {
	case int:
		return n
	case int8:
		return int(n)
	case int16:
		return int(n)
	case int32:
		return int(n)
	case int64:
		return int(n)
	case uint:
		return int(n)
	case uint8:
		return int(n)
	case uint16:
		return int(n)
	case uint32:
		return int(n)
	case uint64:
		return int(n)
	case float32:
		return int(n)
	case float64:
		return int(n)
	}
	return 0
}
