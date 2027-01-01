package nativeui

import (
	"fmt"
	"github.com/unxed/f4/internal/cmdline"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/fileops"
	"github.com/unxed/f4/internal/navtrace"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/internal/theme"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtui"
	"maps"
	"reflect"
	"sort"
	"strings"
)

type panelSelectionJournal interface {
	SemanticSelectionPatch(int64) (extui.PanelPatch, bool)
	AcknowledgeSemanticSelection(int64)
}

type appIncrementalScene struct {
	Scene  map[string]any
	Panels map[int]panelSelectionJournal
}

func appSemanticRootFromHeader(header map[string]any) extui.Scene {
	scene := extui.Scene{
		Width:                semantic.Int(header["width"]),
		Height:               semantic.Int(header["height"]),
		ActiveScreen:         semantic.Int(header["activeScreen"]),
		WorkspaceCount:       semantic.Int(header["workspaceCount"]),
		WorkspaceTabs:        appQueueAwareWorkspaceTabs(header),
		Presentation:         string(config.ParseGuiPresentationMode(string(config.App.GuiPresentation))),
		QmlIconSet:           string(config.ParseQmlIconSetMode(string(config.App.QmlIconSet))),
		FileGroupIconCatalog: theme.FileGroupIconCatalog(),
	}
	if menu := semantic.AppMap(header["menuBar"]); menu != nil {
		model := appMenuFromLegacy(menu, "menuBar")
		scene.MenuBar = &model
	}
	if keyBar := semantic.AppMap(header["keyBar"]); keyBar != nil {
		model := appKeyBarFromLegacy(keyBar)
		scene.KeyBar = &model
	}
	if toast := semantic.AppMap(header["toast"]); toast != nil {
		scene.Toast = &extui.ToastModel{Message: semantic.String(toast["message"])}
	}
	return scene
}

func BuildAppIncrementalScene(ctx *vtui.SemanticContext) (*appIncrementalScene, bool) {
	totalStarted := navtrace.SemanticIncrementalStageStart()
	if vtui.FrameManager == nil {
		navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.projection_rejected",
			"reason", "no_frame_manager")
		return nil, false
	}
	started := navtrace.SemanticIncrementalStageStart()
	header := vtui.FrameManager.ExportSemanticSceneHeader()
	navtrace.SemanticIncrementalStageDone("projection.scene_header", started)
	if header == nil {
		navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.projection_rejected",
			"reason", "no_scene_header")
		return nil, false
	}
	if ctx == nil {
		ctx = &vtui.SemanticContext{
			Width: semantic.Int(header["width"]), Height: semantic.Int(header["height"]),
			ActiveScreen: semantic.Int(header["activeScreen"]),
		}
	}
	started = navtrace.SemanticIncrementalStageStart()
	autocompletes := appActiveAutocompleteMenus()
	vmenus := appActiveVMenus()
	navtrace.SemanticIncrementalStageDone("projection.active_menus", started)
	started = navtrace.SemanticIncrementalStageStart()
	scene := appSemanticRootFromHeader(header)
	navtrace.SemanticIncrementalStageDone("projection.root_header", started)

	result := &appIncrementalScene{Panels: make(map[int]panelSelectionJournal)}
	started = navtrace.SemanticIncrementalStageStart()
	frames := vtui.FrameManager.GetActiveFrames(vtui.FrameManager.ActiveIdx)
	navtrace.SemanticIncrementalStageDone("projection.active_frames", started, "frameCount", len(frames))
	for index, frame := range frames {
		// Every vtui screen owns a structural Desktop at the bottom of its
		// stack. It is not an application surface when another frame covers it,
		// and the complete exporter/app adapter likewise does not expose that
		// fallback beside commander panels, documents, queues or dialogs. Keep a
		// lone Desktop unsupported so an actually empty screen still takes the
		// conservative full-scene/cell-grid path.
		if frame.GetType() == vtui.TypeDesktop && len(frames) > 1 {
			continue
		}
		if menu, _ := FrameVMenu(frame); menu != nil {
			continue
		}
		if _, ok := cmdline.AsCompletionMenu(frame); ok {
			continue
		}
		if panels, ok := frame.(*panel.PanelsFrame); ok {
			started = navtrace.SemanticIncrementalStageStart()
			shell, livePanels, valid := panels.SemanticIncrementalShell(ctx)
			navtrace.SemanticIncrementalStageDone("projection.panels_shell", started)
			if !valid {
				navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.projection_rejected",
					"reason", "invalid_panel_header",
					"frameType", fmt.Sprintf("%T", frame))
				return nil, false
			}
			scene.Shell = &shell
			for side, panel := range livePanels {
				result.Panels[side] = panel
			}
			continue
		}
		provider, ok := frame.(vtui.SemanticProvider)
		if !ok {
			navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.projection_rejected",
				"reason", "unsupported_frame",
				"frameType", fmt.Sprintf("%T", frame))
			return nil, false
		}
		started = navtrace.SemanticIncrementalStageStart()
		node := provider.SemanticNode(ctx)
		navtrace.SemanticIncrementalStageDone("projection.surface_node", started,
			"frameType", fmt.Sprintf("%T", frame))
		switch semantic.String(node["kind"]) {
		case "dialog", "window":
			dialog := appDialogFromLegacy(node)
			dialog.StackOrder = index + 1
			scene.Dialogs = append(scene.Dialogs, dialog)
		case "viewer", "editor", "terminal":
			model := appSurfaceFromLegacy(node)
			scene.Surface = &model
		case "operationsQueue":
			model := appOperationsQueueFromLegacy(node)
			model.WorkspaceIndex = scene.ActiveScreen
			appBindOperationsQueueWorkspace(&model, scene.WorkspaceTabs)
			scene.OperationsQueue = &model
		default:
			navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.projection_rejected",
				"reason", "unsupported_node_kind", "kind", semantic.String(node["kind"]),
				"frameType", fmt.Sprintf("%T", frame))
			return nil, false
		}
	}
	started = navtrace.SemanticIncrementalStageStart()
	for _, menu := range vmenus {
		scene.Menus = append(scene.Menus, menu.model())
	}
	appAppendAutocompleteMenus(&scene, autocompletes)
	traceOverlayOrder("incremental", scene)
	navtrace.SemanticIncrementalStageDone("projection.menu_models", started)
	started = navtrace.SemanticIncrementalStageStart()
	if scene.OperationsQueue == nil {
		scene.OperationsQueue = fileops.BackgroundOperationsQueue()
	}
	result.Scene = semantic.CompactAppSemanticScene(scene.ToMap())
	navtrace.SemanticIncrementalStageDone("projection.compact", started)
	navtrace.SemanticIncrementalStageDone("projection.total", totalStarted)
	return result, true
}

var incrementalRootPatchKeys = []string{
	"width", "height", "activeScreen", "workspaceCount", "workspaceTabs",
	"presentation", "qmlIconSet", "fileGroupIconCatalog", "menuBar", "keyBar", "toast", "dialogs",
	"menus", "surface", "operationsQueue",
}

func BuildAppMenuState(_ *vtui.SemanticContext, previous ...map[string]any) (map[string]any, bool) {
	if vtui.FrameManager == nil {
		return nil, false
	}
	header := vtui.FrameManager.ExportSemanticSceneHeader()
	if header == nil {
		return nil, false
	}
	scene := appSemanticRootFromHeader(header)
	var previousMenus []map[string]any
	if len(previous) != 0 {
		previousMenus = semantic.AppMapSlice(previous[0]["menus"])
	}
	var menus []map[string]any
	for _, menu := range appActiveVMenus() {
		var retained map[string]any
		for _, old := range previousMenus {
			if !menu.menu.FilterActive() && menu.menu.SemanticItemsRevision != 0 && old["id"] == vtui.SemanticID(menu.frame) &&
				old["itemsRevision"] == menu.menu.SemanticItemsRevision {
				retained = old
				break
			}
		}
		model := menu.model(retained != nil).ToMap()
		if retained != nil {
			model["items"] = retained["items"]
		}
		menus = append(menus, model)
	}
	appAppendAutocompleteMenus(&scene, appActiveAutocompleteMenus())

	complete := scene.ToMap()
	menus = append(menus, semantic.AppMapSlice(complete["menus"])...)
	if len(menus) != 0 {
		complete["menus"] = menus
	}
	projection := make(map[string]any, len(semantic.SemanticMenuStateRootPatchKeys))
	for _, key := range semantic.SemanticMenuStateRootPatchKeys {
		if value, present := complete[key]; present {
			projection[key] = value
		}
	}
	return projection, true
}

var incrementalShellPatchKeys = []string{
	"id", "kind", "title", "mode", "activePanel", "showPanels",
	"showLeftPanel", "showRightPanel", "wide", "widePanel", "showKeyBar", "hidePanelPathBar",
	"terminalBusy", "terminalActive", "macroRecording", "fallback", "reason",
	"infoPanels", "treePanels", "quickViews", "commandLine", "terminal", "panelLayout", "galleryPageLabels",
}

type semanticSelectionAcknowledgement struct {
	Panel    panelSelectionJournal
	Revision int64
}

// semanticPanelStatePatchKeys is the bounded row-free state contract accepted
// by the Qt host. Other panel fields belong to a full panel snapshot or a
// dedicated catalog operation and must not be sent in state_update.
var semanticPanelStatePatchKeys = map[string]struct{}{
	"id": {}, "kind": {}, "path": {}, "title": {}, "pathIcon": {},
	"canGoBack": {}, "canGoForward": {}, "canGoUp": {},
	"galleryLayoutMode": {}, "sourceKind": {}, "cursorEntryId": {},
	"groupBy": {}, "groupReverse": {}, "groupFoldersSeparately": {},
	"groupsDeferred": {}, "groupTotal": {},
	"sortModeName": {}, "fastFindText": {}, "symlinkTarget": {}, "statusText": {},
	"fastFindMatchColor": {},
	"active":             {}, "previewCapable": {}, "dropAllowed": {},
	"metadataDeferred": {}, "catalogRowsDeferred": {}, "sortReverse": {}, "sortAscending": {},
	"groupFileField": {},
	"fileFieldSort":  {}, "fileFieldFilterAny": {},
	"useSortGroups": {}, "freeSpaceKnown": {},
	"separateFileExtensions": {}, "loading": {},
	"catalogProvisional": {}, "fastFind": {}, "fastFindNoMatch": {}, "showFileInfo": {},
	"side": {}, "galleryColumnCount": {}, "galleryLayoutRevision": {},
	"catalogRevision": {}, "metadataRevision": {}, "selectedCount": {},
	"selectedFiles": {}, "selectedDirectories": {}, "diskTotalSpace": {},
	"totalFiles": {}, "totalDirectories": {}, "selectedSize": {}, "totalSize": {},
	"freeSpace": {}, "totalCount": {},
	"cursor": {}, "galleryDensity": {}, "galleryDensities": {},
	"cursorRevealRevision": {},
	"galleryColumns":       {}, "fileFieldDescriptors": {},
	"fileFieldFilters": {}, "fileFieldPendingCount": {},
	"fastFindMatches": {},
}

func semanticPanelStateForPatchWithDroppedKeys(
	panel map[string]any,
) (map[string]any, []string) {
	if panel == nil {
		return nil, nil
	}
	state := make(map[string]any, len(panel))
	var dropped []string
	for key, value := range panel {
		// Selection revisions are advanced by selection_delta/replace. Keeping
		// them out of state_update makes the two operations independently
		// ordered and lets the frontend reject a stale delta atomically.
		// Retained catalog ranges likewise belong only to panel_catalog.
		if key == "selectionRevision" || key == "catalogDelta" {
			continue
		}
		if _, allowed := semanticPanelStatePatchKeys[key]; !allowed {
			dropped = append(dropped, key)
			continue
		}
		state[key] = value
	}
	// state_update is merged into the frontend's cached row-free panel. The
	// quick-search fields are transient, so an omitted empty map/color would
	// leave the previous query's highlights in that cache. Keep both fields
	// explicit whenever this is a semantic panel state, including the
	// no-match and closed-search states.
	if _, hasFastFind := panel["fastFind"]; hasFastFind {
		if _, present := state["fastFindMatches"]; !present {
			state["fastFindMatches"] = map[string]any{}
		}
		if _, present := state["fastFindMatchColor"]; !present {
			state["fastFindMatchColor"] = ""
		}
	}
	return state, dropped
}

func semanticPanelStateForPatch(panel map[string]any) map[string]any {
	state, _ := semanticPanelStateForPatchWithDroppedKeys(panel)
	return state
}

var semanticPanelStateIdentityKeys = [...]string{
	"id", "kind", "side", "catalogRevision",
	"metadataDeferred", "metadataRevision",
}

func semanticPanelStateDeltaForPatch(previous, current map[string]any) map[string]any {
	if reflect.DeepEqual(previous, current) {
		return nil
	}
	delta := make(map[string]any)
	for key, currentValue := range current {
		if previousValue, present := previous[key]; present && reflect.DeepEqual(previousValue, currentValue) {
			continue
		}
		delta[key] = currentValue
	}
	if _, wasRevealing := previous["cursorRevealRevision"]; wasRevealing {
		if _, isRevealing := current["cursorRevealRevision"]; !isRevealing {
			delta["cursorRevealRevision"] = int64(0)
		}
	}
	for _, key := range semanticPanelStateIdentityKeys {
		delta[key] = current[key]
	}
	return delta
}

func BuildAppScenePatch(previous map[string]any, current *appIncrementalScene) (extui.ScenePatch, []semanticSelectionAcknowledgement, bool) {
	if previous == nil || current == nil || current.Scene == nil {
		navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
			"reason", "missing_projection")
		return extui.ScenePatch{}, nil, false
	}
	rootSet, rootClear := semantic.SemanticPatchChangedKeys(previous, current.Scene, incrementalRootPatchKeys)
	patch := extui.ScenePatch{}
	if len(rootSet) > 0 || len(rootClear) > 0 {
		patch.Root = &extui.MapPatch{Set: rootSet, Clear: rootClear}
	}

	previousShell, previousHasShell := previous["shell"].(map[string]any)
	currentShell, currentHasShell := current.Scene["shell"].(map[string]any)
	if previousHasShell && !currentHasShell {
		surface, _ := current.Scene["surface"].(map[string]any)
		switch semantic.String(surface["kind"]) {
		case "viewer", "editor":
			// Qt already retains the covered panels. Keep their immutable
			// headers in the transport snapshot too, so Esc can reconcile IDs,
			// catalog revisions and selection without rebuilding all rows.
			// A changed revision still rejects the ordinary patch below.
			current.Scene["shell"] = previousShell
			return patch, nil, true
		}
	}
	if previousHasShell != currentHasShell {
		// A document can modify a file while the panels are hidden. The
		// incremental shell carries only headers, so installing it on return
		// would advertise a new catalog revision with zero rows. A subsequent
		// panel snapshot would repeat that empty header and erase the gallery.
		// Re-export the complete catalog when panels become visible again.
		if currentHasShell {
			navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
				"reason", "panels_return_requires_catalog")
			return extui.ScenePatch{}, nil, false
		}
		// Entering a document only removes the shell; no catalog is needed.
		if patch.Root == nil {
			patch.Root = &extui.MapPatch{}
		}
		patch.Root.Clear = append(patch.Root.Clear, "shell")
		sort.Strings(patch.Root.Clear)
		rootSetKeys := make([]string, 0, len(patch.Root.Set))
		for key := range patch.Root.Set {
			rootSetKeys = append(rootSetKeys, key)
		}
		sort.Strings(rootSetKeys)
		navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.structural_patch",
			"rootSetKeys", strings.Join(rootSetKeys, ","),
			"rootClearKeys", strings.Join(patch.Root.Clear, ","))
		return patch, nil, true
	}
	var acknowledgements []semanticSelectionAcknowledgement
	if currentHasShell {
		shellSet, shellClear := semantic.SemanticPatchChangedKeys(previousShell, currentShell, incrementalShellPatchKeys)
		shellPatch := &extui.ShellPatch{MapPatch: extui.MapPatch{Set: shellSet, Clear: shellClear}}
		previousPanels := semantic.SemanticPanelsBySide(previous)
		currentPanels := semantic.SemanticPanelsBySide(current.Scene)
		if len(previousPanels) != len(currentPanels) {
			navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
				"reason", "panel_count_changed",
				"previousPanels", len(previousPanels),
				"currentPanels", len(currentPanels))
			return extui.ScenePatch{}, nil, false
		}
		for side, panel := range currentPanels {
			before, present := previousPanels[side]
			if !present {
				navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
					"reason", "panel_side_missing", "side", side)
				return extui.ScenePatch{}, nil, false
			}
			previousPanelID := semantic.String(before["id"])
			currentPanelID := semantic.String(panel["id"])
			if previousPanelID != currentPanelID {
				navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
					"reason", "panel_id_changed", "side", side,
					"previousPanelId", previousPanelID,
					"currentPanelId", currentPanelID)
				return extui.ScenePatch{}, nil, false
			}
			// A terminal or status redraw can race the local directory read.
			// Preserve the committed catalog in the transport snapshot until
			// the destination replaces the synthetic ".." placeholder.
			if panel["catalogProvisional"] == true && panel["loading"] == true &&
				panel["sourceKind"] == "local" && semantic.Int(panel["totalCount"]) <= 1 &&
				before["sourceKind"] == "local" && before["catalogProvisional"] != true &&
				before["path"] != panel["path"] && previous["activeScreen"] == current.Scene["activeScreen"] {
				clear(panel)
				maps.Copy(panel, before)
				continue
			}
			previousCatalogRevision := semantic.Int64(before["catalogRevision"])
			currentCatalogRevision := semantic.Int64(panel["catalogRevision"])
			if previousCatalogRevision != currentCatalogRevision {
				navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
					"reason", "catalog_revision_changed", "side", side,
					"previousCatalogRevision", previousCatalogRevision,
					"currentCatalogRevision", currentCatalogRevision)
				return extui.ScenePatch{}, nil, false
			}
			beforeState := semanticPanelStateForPatch(before)
			panelState, droppedKeys := semanticPanelStateForPatchWithDroppedKeys(panel)
			panelStateDelta := semanticPanelStateDeltaForPatch(
				beforeState, panelState)
			// Keep this diagnostic tied to an emitted state update so normal
			// redraws do not fill the debug log. It identifies compatibility
			// fields intentionally omitted from the bounded Qt operation.
			if panelStateDelta != nil && len(droppedKeys) > 0 {
				sort.Strings(droppedKeys)
				vtui.DebugLog("[FIX] NATIVE_SCENE: omitted unsupported panel state fields side=%d keys=%s",
					side, strings.Join(droppedKeys, ","))
			}
			if panelStateDelta != nil {
				deltaKeys := make([]string, 0, len(panelStateDelta))
				for key := range panelStateDelta {
					deltaKeys = append(deltaKeys, key)
				}
				sort.Strings(deltaKeys)
				rootSetKeys := make([]string, 0, len(rootSet))
				for key := range rootSet {
					rootSetKeys = append(rootSetKeys, key)
				}
				sort.Strings(rootSetKeys)
				shellSetKeys := make([]string, 0, len(shellSet))
				for key := range shellSet {
					shellSetKeys = append(shellSetKeys, key)
				}
				sort.Strings(shellSetKeys)
				navtrace.NavigationBenchmarkIncrementalEvent(
					"scene.incremental.panel_state_delta",
					"side", side,
					"keys", strings.Join(deltaKeys, ","),
					"fieldCount", len(deltaKeys),
					"rootSetKeys", strings.Join(rootSetKeys, ","),
					"shellSetKeys", strings.Join(shellSetKeys, ","),
					"galleryLayoutMode",
					semantic.String(panelStateDelta["galleryLayoutMode"]),
					"galleryDensity",
					semantic.Int(panelStateDelta["galleryDensity"]))
				shellPatch.Panels = append(shellPatch.Panels, extui.PanelPatch{
					Op: "state_update", Side: side,
					PanelID:         semantic.String(panel["id"]),
					CatalogRevision: semantic.Int64(panel["catalogRevision"]),
					State:           panelStateDelta,
				})
			}
			beforeSelection := semantic.Int64(before["selectionRevision"])
			currentSelection := semantic.Int64(panel["selectionRevision"])
			if beforeSelection != currentSelection {
				live := current.Panels[side]
				if live == nil {
					return extui.ScenePatch{}, nil, false
				}
				selection, ok := live.SemanticSelectionPatch(beforeSelection)
				if !ok || selection.SelectionRevision != currentSelection {
					navtrace.NavigationBenchmarkIncrementalEvent("scene.incremental.patch_rejected",
						"reason", "selection_journal_mismatch", "side", side,
						"beforeSelection", beforeSelection,
						"currentSelection", currentSelection,
						"patchSelection", selection.SelectionRevision,
						"journalAvailable", ok)
					return extui.ScenePatch{}, nil, false
				}
				selection.Side = side
				shellPatch.Panels = append(shellPatch.Panels, selection)
				if selection.Op == "selection_replace" && len(selection.SelectedEntryIDs) == 0 {
					vtui.DebugLog("[FIX:selection-clear] queued empty selection side=%d revision=%d->%d",
						side, beforeSelection, currentSelection)
				}
				acknowledgements = append(acknowledgements,
					semanticSelectionAcknowledgement{Panel: live, Revision: currentSelection})
			}
		}
		if len(shellPatch.Set) > 0 || len(shellPatch.Clear) > 0 || len(shellPatch.Panels) > 0 {
			patch.Shell = shellPatch
		}
	}
	return patch, acknowledgements, true
}
