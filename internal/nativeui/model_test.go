package nativeui

import (
	config "github.com/unxed/f4/internal/config"
	semantic "github.com/unxed/f4/internal/semantic"
	extui "github.com/unxed/f4/sdk/extui"
	vtui "github.com/unxed/vtui"
	"reflect"
	testing "testing"
)

func TestInfoPanelUsageSurvivesSceneProjection(t *testing.T) {
	input := map[string]any{"rows": []map[string]any{{
		"kind": "usage", "label": "RAM", "percent": 75,
		"totalText": "Total: 4 GiB", "usedText": "Used: 3 GiB", "freeText": "Free: 1 GiB",
	}}}
	row := appInfoPanelFromLegacy(input).ToMap()["rows"].([]map[string]any)[0]
	for key, value := range input["rows"].([]map[string]any)[0] {
		if row[key] != value {
			t.Fatalf("usage field %s = %v, want %v", key, row[key], value)
		}
	}
}

func TestDialogWarningAndAlignmentSurviveTypedProjection(t *testing.T) {
	input := map[string]any{"id": "delete", "kind": "dialog", "isWarning": true, "bodyIcon": "trash-2",
		"children": []map[string]any{{"id": "mode", "kind": "comboBox", "horizontalAlignment": "center"}}}
	dialog := appDialogFromLegacy(input)
	if !dialog.IsWarning || dialog.BodyIcon != "trash-2" || dialog.Controls[0].HorizontalAlignment != "center" {
		t.Fatalf("dialog intent lost in typed projection: %+v", dialog)
	}
	dialog.Legacy = nil
	dialog.Controls[0].Legacy = nil
	node := dialog.ToMap()
	if node["isWarning"] != true || node["bodyIcon"] != "trash-2" || node["children"].([]map[string]any)[0]["horizontalAlignment"] != "center" {
		t.Fatalf("dialog intent lost on serialization: %v", node)
	}
}

func TestAppPanelFromLegacySortDirectionFallback(t *testing.T) {
	for _, tc := range []struct {
		mode          string
		reverse       bool
		wantAscending bool
	}{
		{"name", false, true},
		{"time", false, false},
		{"time", true, true},
	} {
		got := appPanelFromLegacy(map[string]any{
			"sortModeName": tc.mode,
			"sortReverse":  tc.reverse,
		}).SortAscending
		if got != tc.wantAscending {
			t.Errorf("mode=%s reverse=%t: ascending=%t, want %t", tc.mode, tc.reverse, got, tc.wantAscending)
		}
	}
}

func TestAppPanelFromLegacyPreservesFileFieldPresentation(t *testing.T) {
	node := map[string]any{
		"id": "panel-right", "side": 1,
		"groupBy": "FileField", "groupReverse": true,
		"groupFileField": "exif.camera_model",
		"groups": []map[string]any{{
			"key": "known:Canon EOS R5", "title": "Canon EOS R5",
			"startIndex": 0, "count": 2,
		}},
		"fileFieldDescriptors": []map[string]any{{
			"id": "exif.iso", "title": "ISO", "kind": "integer",
			"unit": "", "format": "integer", "precision": 0,
			"operations": []string{"eq", "gt", "has", "missing"},
		}},
		"fileFieldSort": "exif.iso",
		"fileFieldFilters": []map[string]any{{
			"fieldId": "exif.iso", "operation": "ge", "value": "800",
		}},
		"fileFieldFilterAny":    false,
		"fileFieldPendingCount": 3,
	}

	got := appPanelFromLegacy(node).ToMap()
	descriptors := semantic.AppMapSlice(got["fileFieldDescriptors"])
	if len(descriptors) != 1 || descriptors[0]["id"] != "exif.iso" {
		t.Fatalf("file field descriptors were lost in app scene projection: %#v", got["fileFieldDescriptors"])
	}
	if got["fileFieldSort"] != "exif.iso" || got["groupFileField"] != "exif.camera_model" ||
		got["groupBy"] != "FileField" || got["groupReverse"] != true {
		t.Fatalf("file field sort/group state was lost in app scene projection: %#v", got)
	}
	filters := semantic.AppMapSlice(got["fileFieldFilters"])
	if len(filters) != 1 || filters[0]["fieldId"] != "exif.iso" || got["fileFieldPendingCount"] != 3 {
		t.Fatalf("file field filters were lost in app scene projection: filters=%#v panel=%#v", filters, got)
	}
	groups := semantic.AppMapSlice(got["groups"])
	if len(groups) != 1 || groups[0]["title"] != "Canon EOS R5" || groups[0]["count"] != 2 {
		t.Fatalf("file field group ranges were lost in app scene projection: %#v", got["groups"])
	}
}

func TestAppMenuFromLegacyPreservesClosedMenuBarSubmenus(t *testing.T) {
	node := map[string]any{
		"id": "main-menu", "active": false, "selected": 0,
		"items": []map[string]any{{
			"index": 0, "id": "panel-left", "text": "&Left",
			"items": []map[string]any{{
				"index": 0, "text": "√&Details", "command": 17, "icon": "list", "iconColor": "#336699",
			}},
		}},
	}

	closed := appMenuFromLegacy(node, "menuBar").ToMap()
	closedItems := semantic.AppMapSlice(closed["items"])
	if len(closedItems) != 1 || closedItems[0]["id"] != "panel-left" {
		t.Fatalf("closed menu-bar items = %#v", closedItems)
	}
	closedChildren := semantic.AppMapSlice(closedItems[0]["items"])
	if len(closedChildren) != 1 || closedChildren[0]["checked"] != true ||
		closedChildren[0]["icon"] != "list" || closedChildren[0]["iconColor"] != "#336699" ||
		closedChildren[0]["text"] != "&Details" {
		t.Fatalf("closed menu bar lost native/app-icon commands: %#v", closedItems[0])
	}
	if len(semantic.AppMapSlice(node["items"])[0]["items"].([]map[string]any)) != 1 {
		t.Fatal("closed menu compaction mutated the source semantic node")
	}

	node["active"] = true
	opened := appMenuFromLegacy(node, "menuBar").ToMap()
	openedItems := semantic.AppMapSlice(opened["items"])
	children := semantic.AppMapSlice(openedItems[0]["items"])
	if len(children) != 1 || children[0]["checked"] != true ||
		children[0]["text"] != "&Details" {
		t.Fatalf("active menu bar lost authoritative submenu: %#v", openedItems)
	}
}

func TestAppKeyBarFromLegacyPreservesBoundedIconMetadata(t *testing.T) {
	model := appKeyBarFromLegacy(map[string]any{
		"id": "keys", "visible": true, "modifier": "normal",
		"items": []map[string]any{
			{"index": 0, "key": "F1", "text": "Help", "icon": "circle-question-mark",
				"alternatives": []map[string]any{
					{"modifier": "ctrl", "text": "Left", "icon": "panel-left", "disabled": true},
				}},
			{"index": 1, "key": "F2", "text": ""},
		},
	})
	out := model.ToMap()
	items := out["items"].([]map[string]any)
	if items[0]["icon"] != "circle-question-mark" {
		t.Fatalf("key-bar icon was lost: %#v", items[0])
	}
	alternatives, ok := items[0]["alternatives"].([]extui.M)
	if !ok || len(alternatives) != 1 || alternatives[0]["modifier"] != "ctrl" ||
		alternatives[0]["text"] != "Left" || alternatives[0]["icon"] != "panel-left" ||
		alternatives[0]["disabled"] != true || items[0]["disabled"] == true {
		t.Fatalf("key-bar alternatives were lost: %#v", items[0])
	}
	if _, exists := items[1]["icon"]; exists {
		t.Fatalf("empty key-bar icon should stay omitted: %#v", items[1])
	}
}

func TestPopupKeyBarProjectsSingleOrderedRow(t *testing.T) {
	items := []map[string]any{
		{"index": 0, "key": "CtrlF2", "shortcut": "Ctrl+F2", "text": "Edit", "label": "Edit", "icon": "pencil",
			"vk": 113, "ch": 0, "mods": 8},
		{"index": 1, "key": "AltЗ", "shortcut": "Alt+З", "text": "Записать", "label": "Записать", "icon": "save",
			"vk": 0, "ch": int('З'), "mods": 2},
		{"index": 2, "key": "Type", "shortcut": "Type", "text": "Find", "label": "Find", "icon": "search"},
	}
	model := appKeyBarFromLegacy(map[string]any{
		"visible": true, "popup": true, "x": 0, "w": 80, "y": 24, "h": 1, "items": items,
	}).ToMap()
	if model["popup"] != true || model["x"] != 0 || model["w"] != 80 || model["y"] != 24 || model["h"] != 1 {
		t.Fatalf("popup geometry lost: %#v", model)
	}
	if _, exists := model["shortcuts"]; exists {
		t.Fatalf("popup retained a second shortcut collection: %#v", model)
	}
	if !reflect.DeepEqual(model["items"], items) {
		t.Fatalf("mixed popup chords changed in projection:\ngot  %#v\nwant %#v", model["items"], items)
	}
}

func TestOldPopupKeyBarRecordingAndSDKLiteralRoundTripAsOneRow(t *testing.T) {
	oldSlots := make([]map[string]any, 12)
	for i := range oldSlots {
		oldSlots[i] = map[string]any{"index": i, "text": ""}
	}
	oldSlots[6] = map[string]any{"index": 6, "key": "F7", "text": "Add", "icon": "plus", "shortcut": "F7", "vk": 118}
	recording := map[string]any{
		"visible": true, "popup": true, "w": 80, "y": 23, "h": 2, "items": oldSlots,
		"shortcuts": []any{map[string]any{"key": "AltЗ", "shortcut": "Alt+З", "label": "Save",
			"icon": "save", "vk": 0, "ch": int('З'), "mods": 2}},
	}
	slots := make([]extui.KeyBarItemModel, 12)
	slots[6] = extui.KeyBarItemModel{Index: 6, Key: "F7", Text: "Add", Icon: "plus", Shortcut: "F7", VK: 118}
	oldSDK := extui.Scene{Width: 80, Height: 25, KeyBar: &extui.KeyBarModel{
		Popup: true, Visible: true, Items: slots,
		Shortcuts: []extui.KeyBarShortcut{{Key: "AltЗ", Shortcut: "Alt+З", Label: "Save", Icon: "save", Ch: int('З'), Mods: 2}}, //nolint:staticcheck // SA1019: verify source compatibility with older SDK callers.
	}}
	fromRecording := appKeyBarFromLegacy(recording).ToMap()
	fromSDK := oldSDK.ToMap()["keyBar"]
	if !reflect.DeepEqual(fromRecording, fromSDK) || !reflect.DeepEqual(appKeyBarFromLegacy(fromRecording).ToMap(), fromRecording) {
		t.Fatalf("popup round trip differs:\nrecording %#v\nSDK %#v", fromRecording, fromSDK)
	}
	items := semantic.AppMapSlice(fromRecording["items"])
	if len(items) != 2 || items[0]["index"] != 0 || items[0]["key"] != "F7" || items[0]["label"] != "Add" ||
		items[1]["index"] != 1 || items[1]["key"] != "AltЗ" || items[1]["ch"] != int('З') || items[1]["mods"] != 2 ||
		fromRecording["y"] != 24 || fromRecording["h"] != 1 || fromRecording["shortcuts"] != nil {
		t.Fatalf("legacy shortcut or bottom row lost: %#v", fromRecording)
	}
}

func TestBuildAppSceneFromLegacyPromotesShellAndKeepsFallback(t *testing.T) {
	oldPresentation := config.App.GuiPresentation
	oldIconSet := config.App.QmlIconSet
	config.App.GuiPresentation = config.GuiPresentationGUI
	config.App.QmlIconSet = config.QmlIconSetSystem
	defer func() {
		config.App.GuiPresentation = oldPresentation
		config.App.QmlIconSet = oldIconSet
	}()

	legacy := map[string]any{
		"type":         "scene",
		"version":      1,
		"width":        100,
		"height":       40,
		"activeScreen": 0,
		"workspaceTabs": map[string]any{
			"visible": true,
			"mode":    "always",
			"tabs":    []map[string]any{{"id": "workspace-tab-7", "text": "Project", "action": "workspace.activate"}},
		},
		"frames": []map[string]any{
			{
				"id":          "panels",
				"kind":        "panels",
				"activePanel": 1,
				"showPanels":  true,
				"showKeyBar":  true,
				"panels": []map[string]any{
					{
						"id":            "left",
						"kind":          "filePanel",
						"side":          0,
						"path":          "/left",
						"showFileInfo":  true,
						"viewModeName":  "medium",
						"sortModeName":  "name",
						"selectedCount": 0,
						"entries": []map[string]any{
							{
								"index":            0,
								"name":             "archive.tar.gz",
								"displayBaseName":  "archive.tar",
								"displayExtension": "gz",
							},
						},
					},
					{
						"id":           "right",
						"kind":         "filePanel",
						"side":         1,
						"active":       true,
						"path":         "/right",
						"viewModeName": "detailed",
						"sortModeName": "size",
					},
				},
				"commandLine": map[string]any{
					"id":             "cmd",
					"kind":           "commandLine",
					"ownsNavigation": true,
					"visible":        true,
					"prompt":         ">",
					"text":           "ls",
				},
			},
		},
	}

	scene := BuildAppSceneFromLegacy(&vtui.SemanticContext{Width: 100, Height: 40}, legacy)
	if scene["schema"] != extui.Schema || scene["version"] != extui.SceneVersion {
		t.Fatalf("unexpected app scene envelope: %#v", scene)
	}
	if scene["presentation"] != string(config.GuiPresentationGUI) {
		t.Fatalf("unexpected presentation mode: %#v", scene["presentation"])
	}
	if scene["qmlIconSet"] != string(config.QmlIconSetSystem) {
		t.Fatalf("unexpected QML icon set: %#v", scene["qmlIconSet"])
	}
	if scene["legacy"] == nil || scene["frames"] == nil {
		t.Fatalf("scene did not preserve legacy fallback: %#v", scene)
	}
	workspaceTabs := scene["workspaceTabs"].(map[string]any)
	if workspaceTabs["mode"] != "always" || workspaceTabs["visible"] != true {
		t.Fatalf("upstream workspace tab model was not preserved: %#v", workspaceTabs)
	}
	tabs := workspaceTabs["tabs"].([]map[string]any)
	if tabs[0]["id"] != "workspace-tab-7" || tabs[0]["action"] != "workspace.activate" {
		t.Fatalf("workspace tab actions were rewritten: %#v", tabs[0])
	}
	shell := scene["shell"].(map[string]any)
	if shell["kind"] != "shell" || shell["activePanel"] != 1 {
		t.Fatalf("unexpected shell: %#v", shell)
	}
	if shell["commandLine"].(map[string]any)["text"] != "ls" {
		t.Fatalf("typed command line was not promoted: %#v", shell["commandLine"])
	}
	if shell["commandLine"].(map[string]any)["ownsNavigation"] != true {
		t.Fatal("command-line navigation ownership was lost during scene conversion")
	}
	legacyFrames := scene["frames"].([]map[string]any)
	if _, duplicated := legacyFrames[0]["commandLine"]; duplicated {
		t.Fatal("promoted command line was duplicated in the legacy fallback")
	}
	panels := shell["panels"].([]map[string]any)
	if panels[1]["path"] != "/right" || panels[1]["active"] != true {
		t.Fatalf("unexpected panel model: %#v", panels[1])
	}
	if panels[0]["sourceKind"] != "vfs" {
		t.Fatalf("legacy panel did not receive compatible v3 defaults: %#v", panels[0])
	}
	if panels[0]["showFileInfo"] != true {
		t.Fatalf("legacy panel lost its file-information setting: %#v", panels[0])
	}
	for _, retired := range []string{"presentation", "viewModeName", "columns", "top"} {
		if _, present := panels[0][retired]; present {
			t.Fatalf("retired panel field %q survived promotion: %#v", retired, panels[0])
		}
	}
	if panels[0]["galleryLayoutMode"] != "masonry" ||
		panels[0]["galleryColumnCount"] != 2 ||
		panels[0]["galleryDensity"] != 150 ||
		panels[0]["galleryLayoutRevision"] != int64(1) {
		t.Fatalf("legacy panel did not receive Gallery layout defaults: %#v", panels[0])
	}
	if densities, ok := panels[0]["galleryDensities"].(map[string]any); !ok ||
		densities["masonry"] != 150 || densities["grid"] != 160 ||
		densities["icons"] != 64 || len(densities) != 3 {
		t.Fatalf("legacy panel did not receive bounded density defaults: %#v", panels[0])
	}
	entries := panels[0]["entries"].([]map[string]any)
	if entries[0]["displayBaseName"] != "archive.tar" ||
		entries[0]["displayExtension"] != "gz" {
		t.Fatalf("legacy entry lost its display name fields: %#v", entries[0])
	}
}

func TestBuildAppSceneFromLegacyPreservesDeferredBaseAndStripsHeavyLegacyAlias(t *testing.T) {
	deferredFrame := map[string]any{
		"id": "shell", "kind": "panels", "showPanels": true,
		"panels": []map[string]any{{
			"id": "left", "kind": "filePanel", "path": `D:\work`,
			"catalogRevision": int64(4), "selectionRevision": int64(2),
			"metadataDeferred": true, "metadataRevision": int64(9),
			"highlightRevision": int64(8), "totalSize": int64(100),
			"highlightStyles": map[string]any{"style-a": map[string]any{"marker": "!"}},
			"entries": []map[string]any{{
				"index": 0, "entryId": "entry-a", "name": "a.jpg",
				"displayBaseName": "a", "displayExtension": "jpg",
				"path": `D:\work\a.jpg`, "isDir": false, "isUp": false,
				"isImage": true, "selected": true,
				"localPath": `D:\work\a.jpg`, "size": int64(100),
				"highlightStyleId": "style-a",
			}},
		}},
	}
	legacy := map[string]any{
		"type":   "scene",
		"frames": []map[string]any{deferredFrame},
		"screens": []map[string]any{{
			"index":  0,
			"frames": []map[string]any{deferredFrame},
		}},
	}

	scene := BuildAppSceneFromLegacy(nil, legacy)
	panel := scene["shell"].(map[string]any)["panels"].([]map[string]any)[0]
	if panel["metadataDeferred"] != true || panel["metadataRevision"] != int64(9) {
		t.Fatalf("deferred revision was not promoted: %#v", panel)
	}
	entry := panel["entries"].([]map[string]any)[0]
	if entry["isImage"] != true {
		t.Fatalf("minimal base entry was not promoted: %#v", entry)
	}
	if _, present := entry["path"]; present {
		t.Fatalf("promoted deferred entry retained logical path: %#v", entry)
	}
	if _, present := entry["localPath"]; present {
		t.Fatalf("promoted deferred entry retained heavy metadata: %#v", entry)
	}
	if entry["highlightStyleId"] != "style-a" {
		t.Fatalf("promoted base entry lost its style identity: %#v", entry)
	}
	if styles := panel["highlightStyles"].(map[string]any); styles["style-a"].(map[string]any)["marker"] != "!" {
		t.Fatalf("promoted deferred panel lost base-pass highlights: %#v", panel)
	}

	aliasPanel := scene["frames"].([]map[string]any)[0]["panels"].([]map[string]any)[0]
	if _, present := aliasPanel["entries"]; present {
		t.Fatalf("legacy alias duplicated deferred entries: %#v", aliasPanel)
	}
	if _, present := aliasPanel["highlightStyles"]; present {
		t.Fatalf("legacy alias duplicated deferred highlights: %#v", aliasPanel)
	}
	screenPanel := scene["screens"].([]map[string]any)[0]["frames"].([]map[string]any)[0]["panels"].([]map[string]any)[0]
	if _, present := screenPanel["entries"]; present {
		t.Fatalf("screen alias duplicated deferred entries: %#v", screenPanel)
	}
	legacyPanel := scene["legacy"].(map[string]any)["screens"].([]map[string]any)[0]["frames"].([]map[string]any)[0]["panels"].([]map[string]any)[0]
	if _, present := legacyPanel["entries"]; present {
		t.Fatalf("nested legacy screen duplicated deferred entries: %#v", legacyPanel)
	}
}

func TestBuildAppSceneFromLegacyKeepsShellTerminalInsideShell(t *testing.T) {
	legacy := map[string]any{
		"type":   "scene",
		"width":  100,
		"height": 40,
		"frames": []map[string]any{
			{
				"id":             "panels",
				"kind":           "panels",
				"showPanels":     false,
				"terminalActive": true,
				"terminal": map[string]any{
					"id":           "shell-terminal",
					"kind":         "terminal",
					"title":        "ls",
					"columns":      120,
					"busy":         false,
					"contentStart": int64(20),
					"rows": []map[string]any{
						{"index": 0, "text": "ls"},
						{"index": 1, "text": "app_model.go"},
					},
				},
			},
		},
	}

	scene := BuildAppSceneFromLegacy(nil, legacy)
	if _, duplicated := scene["surface"]; duplicated {
		t.Fatalf("shell terminal was promoted to a standalone document surface: %#v", scene["surface"])
	}
	shell := scene["shell"].(map[string]any)
	if shell["terminalActive"] != true || shell["mode"] != "terminal" {
		t.Fatalf("shell terminal state was not preserved: %#v", shell)
	}
	terminal := shell["terminal"].(map[string]any)
	if terminal["id"] != "shell-terminal" || terminal["title"] != "ls" {
		t.Fatalf("unexpected shell terminal: %#v", terminal)
	}
	if terminal["columns"] != 120 {
		t.Fatalf("terminal columns = %v, want 120", terminal["columns"])
	}
	if terminal["contentStart"] != int64(20) {
		t.Fatalf("terminal leading-padding boundary was not preserved: %#v", terminal["contentStart"])
	}
	rows := terminal["rows"].([]map[string]any)
	if len(rows) != 2 || rows[0]["text"] != "ls" || rows[1]["text"] != "app_model.go" {
		t.Fatalf("shell terminal rows were not preserved: %#v", rows)
	}
}

func TestBuildAppSceneFromLegacyKeepsTopLevelTerminalAsSurface(t *testing.T) {
	legacy := map[string]any{
		"type": "scene",
		"frames": []map[string]any{
			{
				"id":    "standalone-terminal",
				"kind":  "terminal",
				"title": "Terminal log",
				"rows": []map[string]any{
					{"index": 0, "text": "output"},
				},
			},
		},
	}

	scene := BuildAppSceneFromLegacy(nil, legacy)
	surface := scene["surface"].(map[string]any)
	if surface["id"] != "standalone-terminal" || surface["kind"] != "terminal" {
		t.Fatalf("top-level terminal was not promoted as a standalone surface: %#v", surface)
	}
	rows := surface["rows"].([]map[string]any)
	if len(rows) != 1 || rows[0]["text"] != "output" {
		t.Fatalf("top-level terminal rows were not preserved: %#v", rows)
	}
}

func TestAppWorkspaceTabsExposeTypedLucideIcons(t *testing.T) {
	legacy := map[string]any{
		"workspaceTabs": map[string]any{
			"visible": true,
			"tabs": []map[string]any{
				{"index": 0, "number": 1, "text": "P left ─ right", "closable": true},
				{"index": 1, "number": 2, "text": "T Terminal", "closable": true},
				{"index": 2, "number": 3, "text": "V report.txt", "closable": true},
				{"index": 3, "number": 4, "text": "E notes.md", "closable": true},
				{"index": 4, "number": 5, "text": "Operations Queue", "closable": true},
				{"index": 5, "number": 6, "text": "Calculating Size", "closable": true},
			},
		},
		"screens": []map[string]any{
			{"number": 1, "frames": []map[string]any{{"kind": "panels", "showPanels": true}}},
			{"number": 2, "frames": []map[string]any{{"kind": "panels", "showPanels": false}}},
			{"number": 3, "frames": []map[string]any{{"kind": "viewer"}}},
			{"number": 4, "frames": []map[string]any{{"kind": "editor"}, {"kind": "dialog"}}},
			{"number": 5, "frames": []map[string]any{{"kind": "operationsQueue", "canClose": false}}},
			{"number": 6, "frames": []map[string]any{{"kind": "dialog"}}},
		},
	}

	tabs := semantic.AppMapSlice(appQueueAwareWorkspaceTabs(legacy)["tabs"])
	wantKinds := []string{"panels", "terminal", "viewer", "editor", "operationsQueue", "dialog"}
	wantIcons := []string{"panels-top-left", "square-terminal", "file-text", "file-pen-line", "list-checks", "app-window"}
	wantTitles := []string{"left ─ right", "Terminal", "report.txt", "notes.md", "Operations Queue", "Calculating Size"}
	for index := range tabs {
		if got := semantic.String(tabs[index]["surfaceKind"]); got != wantKinds[index] {
			t.Fatalf("tab %d surfaceKind = %q, want %q", index, got, wantKinds[index])
		}
		if got := semantic.String(tabs[index]["iconName"]); got != wantIcons[index] {
			t.Fatalf("tab %d iconName = %q, want %q", index, got, wantIcons[index])
		}
		if got := semantic.String(tabs[index]["text"]); got != wantTitles[index] {
			t.Fatalf("tab %d text = %q, want %q", index, got, wantTitles[index])
		}
		if got := semantic.Int(tabs[index]["number"]); got != index+1 {
			t.Fatalf("tab %d number = %d, want %d", index, got, index+1)
		}
	}
	if semantic.AppBool(tabs[4]["closable"]) {
		t.Fatal("active operations queue tab remained closable")
	}
}

func TestOperationsQueuePreservesPauseAndResumeActions(t *testing.T) {
	queue := appOperationsQueueFromLegacy(map[string]any{
		"items": []map[string]any{
			{"taskId": 2, "pausable": true},
			{"taskId": 5, "resumable": true},
		},
	})
	if len(queue.Items) != 2 || !queue.Items[0].Pausable || queue.Items[0].Resumable ||
		queue.Items[1].Pausable || !queue.Items[1].Resumable {
		t.Fatalf("operation capabilities = %+v", queue.Items)
	}
}

func TestAppWorkspaceTabsHeaderMatchesFullScene(t *testing.T) {
	t.Parallel()
	legacy := map[string]any{
		"workspaceTabs": map[string]any{
			"tabs": []map[string]any{
				{"index": 0, "number": 1, "surfaceKind": "panels", "marker": "P", "text": "P photos"},
				{"index": 1, "number": 2, "surfaceKind": "terminal", "marker": "T", "text": "Terminal"},
				{"index": 2, "number": 3, "surfaceKind": "editor", "marker": "E", "text": "notes.md"},
			},
		},
		"screens": []map[string]any{
			{"number": 1, "frames": []map[string]any{{"kind": "panels", "showPanels": true}}},
			{"number": 2, "frames": []map[string]any{{"kind": "panels", "showPanels": false}}},
			{"number": 3, "frames": []map[string]any{{"kind": "editor"}}},
		},
	}
	header := map[string]any{"workspaceTabs": legacy["workspaceTabs"]}
	fullTabs := appQueueAwareWorkspaceTabs(legacy)
	headerTabs := appSemanticRootFromHeader(header).WorkspaceTabs
	if !reflect.DeepEqual(headerTabs, fullTabs) {
		t.Fatalf("workspace tabs differ between header and full scene\nheader: %#v\nfull:   %#v",
			headerTabs, fullTabs)
	}
}

func TestAppWorkspaceTabsPreserveStructuredTitlePrefixes(t *testing.T) {
	legacy := map[string]any{
		"workspaceTabs": map[string]any{
			"visible": true,
			"tabs": []map[string]any{
				{
					"index":  0,
					"number": 1,
					"marker": "P",
					"text":   "P projects ─ Documents",
				},
			},
		},
		"screens": []map[string]any{
			{"number": 1, "frames": []map[string]any{{"kind": "panels", "showPanels": true}}},
		},
	}

	tabs := semantic.AppMapSlice(appQueueAwareWorkspaceTabs(legacy)["tabs"])
	if len(tabs) != 1 {
		t.Fatalf("workspace tabs = %#v, want one tab", tabs)
	}
	if got := semantic.String(tabs[0]["text"]); got != "P projects ─ Documents" {
		t.Fatalf("structured workspace title = %q, want legitimate P prefix preserved", got)
	}
}

func TestAppWorkspaceTabTextRemovesOnlyUpstreamKindMarker(t *testing.T) {
	for input, want := range map[string]string{
		"P":             "",
		"V report.txt":  "report.txt",
		"E notes.md":    "notes.md",
		"T Terminal":    "Terminal",
		"Project files": "Project files",
	} {
		if got := appWorkspaceTabText(input); got != want {
			t.Fatalf("appWorkspaceTabText(%q) = %q, want %q", input, got, want)
		}
	}
}

func TestBuildAppSceneExportsTextPresentation(t *testing.T) {
	oldPresentation := config.App.GuiPresentation
	config.App.GuiPresentation = config.GuiPresentationText
	defer func() { config.App.GuiPresentation = oldPresentation }()

	scene := BuildAppSceneFromLegacy(nil, map[string]any{"type": "scene"})
	if scene["presentation"] != string(config.GuiPresentationText) {
		t.Fatalf("presentation = %v", scene["presentation"])
	}
}

func TestDialogSceneExportsPassiveLabels(t *testing.T) {
	label := vtui.NewText(4, 3, "Proceed &with update?", 0)
	vertical := vtui.NewVText(20, 3, "ABC", 0)
	group := vtui.NewGroup(1, 1, 24, 6)
	group.AddItem(vertical)
	window := vtui.NewDialog(0, 0, 36, 12, "Update")
	window.AddItem(label)
	window.AddItem(group)
	frame := window.SemanticNode(&vtui.SemanticContext{})

	children := frame["children"].([]map[string]any)
	if children[0]["kind"] != "text" || children[0]["text"] != "Proceed with update?" {
		t.Fatalf("passive text label was not enriched: %#v", children[0])
	}
	if children[0]["hotkey"] != "w" {
		t.Fatalf("passive text label hotkey was not enriched: %#v", children[0])
	}
	nestedChildren := children[1]["children"].([]map[string]any)
	if nestedChildren[0]["kind"] != "text" || nestedChildren[0]["text"] != "ABC" {
		t.Fatalf("nested vertical label was not enriched: %#v", nestedChildren[0])
	}
}

func TestDialogScenePreservesSeparators(t *testing.T) {
	for _, tc := range []struct {
		name   string
		text   string
		hidden bool
		nested bool
	}{
		{name: "plain"},
		{name: "caption", text: "Found: 10 files"},
		{name: "hidden", hidden: true},
		{name: "nested", nested: true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			separator := vtui.NewSeparator(
				4, 6, 30, true, false,
			)
			separator.SetText(tc.text)
			if tc.hidden {
				separator.SetVisible(false)
			}
			window := vtui.NewDialog(
				2, 3, 36, 12, "Find File",
			)
			if tc.nested {
				group := vtui.NewGroup(3, 4, 32, 6)
				group.AddItem(separator)
				window.AddItem(group)
			} else {
				window.AddItem(separator)
			}
			node := window.SemanticNode(&vtui.SemanticContext{Width: 80, Height: 25})
			projected := appDialogFromLegacy(node).ToMap()
			controls := semantic.AppMapSlice(projected["children"])
			if tc.nested {
				controls = semantic.AppMapSlice(controls[0]["children"])
			}
			if len(controls) != 1 {
				t.Fatalf("separator controls = %#v", controls)
			}
			got := controls[0]
			if got["kind"] != "separator" || got["id"] != vtui.SemanticID(separator) {
				t.Fatalf("separator lost its native kind or identity: %#v", got)
			}
			if got["text"] != tc.text || got["visible"] != !tc.hidden {
				t.Fatalf("separator caption/visibility = %#v", got)
			}
			if got["x"] != 4 || got["y"] != 6 || got["w"] != 30 || got["h"] != 1 {
				t.Fatalf("separator geometry = %#v", got)
			}
		})
	}
}

func TestDocumentSurfacePreservesDisassemblyMode(t *testing.T) {
	for _, kind := range []string{"editor", "viewer"} {
		node := map[string]any{"kind": kind, "mode": "decode", "decodeMode": true, "scrollUnit": "bytes"}
		got := appSurfaceFromLegacy(node).ToMap()
		if got["decodeMode"] != true || got["scrollUnit"] != "bytes" {
			t.Fatalf("%s lost disassembly metadata: %v, %v", kind, got["decodeMode"], got["scrollUnit"])
		}
	}
}

func TestEditorSurfacePreservesPointerReleaseCapability(t *testing.T) {
	node := map[string]any{"kind": "editor"}
	if _, present := appSurfaceFromLegacy(node).ToMap()["pointerReleaseId"]; present {
		t.Fatal("legacy editor advertised a release acknowledgement")
	}
	for _, releaseID := range []string{"", "release-3"} {
		node["pointerReleaseId"] = releaseID
		if got := appSurfaceFromLegacy(node).ToMap()["pointerReleaseId"]; got != releaseID {
			t.Fatalf("editor release ID = %#v, want %q", got, releaseID)
		}
	}
}

func TestBuildAppSceneFromLegacyPromotesDocumentSurface(t *testing.T) {
	legacy := map[string]any{
		"type":   "scene",
		"width":  80,
		"height": 25,
		"frames": []map[string]any{
			{
				"id":                 "editor",
				"kind":               "editor",
				"defaultBackground":  "#242424",
				"title":              " Editor ",
				"path":               "/tmp/a.txt",
				"localPath":          "/tmp/a.txt",
				"baseName":           "a.txt",
				"mode":               "text",
				"topBarLeft":         " a.txt",
				"topBarRight":        " UTF-8 │ 3,7     ",
				"cursorVisualRow":    2,
				"cursorVisualColumn": 7,
				"cursorVisible":      true,
				"cursorShape":        "block",
				"scrollUnit":         "rows",
				"windowStart":        int64(18),
				"windowEnd":          int64(48),
				"viewportStart":      int64(20),
				"viewportSpan":       int64(10),
				"contentExtent":      int64(1000),
				"contentExtentKnown": true,
				"viewportRow":        2,
				"viewportRows":       10,
				"cursorAbsoluteRow":  int64(22),
				"windowGeneration":   int64(7),
				"windowContentKey":   "window-key-7",
				"rows": []map[string]any{
					{"index": 0, "runs": []map[string]any{{
						"text": "hello", "attr": uint64(42),
						"foreground": "#123456", "background": "#654321",
						"bold": true, "underline": true, "strikeout": true,
					}}},
				},
				"windowRows": []map[string]any{
					{"index": 0, "visualRow": 18, "offset": int64(180),
						"endOffset": int64(190), "text": "overscan"},
				},
			},
		},
	}

	scene := BuildAppSceneFromLegacy(nil, legacy)
	surface := scene["surface"].(map[string]any)
	if surface["kind"] != "editor" || surface["baseName"] != "a.txt" ||
		surface["localPath"] != "/tmp/a.txt" ||
		surface["defaultBackground"] != "#242424" {
		t.Fatalf("unexpected surface: %#v", surface)
	}
	if surface["topBarLeft"] != " a.txt" ||
		surface["topBarRight"] != " UTF-8 │ 3,7     " {
		t.Fatalf("top bar strings were not promoted: %#v", surface)
	}
	if surface["cursorVisualRow"] != 2 || surface["cursorVisualColumn"] != 7 ||
		surface["cursorVisible"] != true || surface["cursorShape"] != "block" {
		t.Fatalf("editor cursor was not promoted: %#v", surface)
	}
	if surface["scrollUnit"] != "rows" || surface["windowStart"] != int64(18) ||
		surface["windowEnd"] != int64(48) || surface["viewportStart"] != int64(20) ||
		surface["viewportSpan"] != int64(10) || surface["contentExtent"] != int64(1000) ||
		surface["contentExtentKnown"] != true || surface["viewportRow"] != 2 ||
		surface["viewportRows"] != 10 || surface["cursorAbsoluteRow"] != int64(22) ||
		surface["windowGeneration"] != uint64(7) ||
		surface["windowContentKey"] != "window-key-7" {
		t.Fatalf("window metadata was not promoted: %#v", surface)
	}
	rows := surface["rows"].([]map[string]any)
	runs := rows[0]["runs"].([]map[string]any)
	if runs[0]["text"] != "hello" || runs[0]["foreground"] != "#123456" ||
		runs[0]["background"] != "#654321" || runs[0]["bold"] != true ||
		runs[0]["underline"] != true || runs[0]["strikeout"] != true {
		t.Fatalf("unexpected rows: %#v", rows)
	}
	windowRows := surface["windowRows"].([]map[string]any)
	if len(windowRows) != 1 || windowRows[0]["visualRow"] != 18 ||
		windowRows[0]["offset"] != int64(180) || windowRows[0]["endOffset"] != int64(190) {
		t.Fatalf("window rows were not promoted: %#v", windowRows)
	}
}

func TestAppVMenuModelPreservesNativeMenuState(t *testing.T) {
	menu := vtui.NewVMenu(" &History ")
	menu.SetPosition(12, 4, 51, 12)
	menu.AddItem(vtui.MenuItem{Text: "✓ &First", Icon: "clock-3", Shortcut: "F3", Command: 101})
	menu.AddSeparator()
	menu.AddItem(vtui.MenuItem{Text: "&Second", Command: 102})
	menu.SetSelectPos(2)
	menu.TopPos = 1

	model := (appVMenu{frame: menu, menu: menu, bottomHint: " Esc "}).model().ToMap()
	if model["role"] != "vmenu" || model["title"] != " History " {
		t.Fatalf("unexpected VMenu identity: %#v", model)
	}
	if model["x"] != 12 || model["y"] != 4 || model["w"] != 40 || model["h"] != 9 {
		t.Fatalf("unexpected VMenu geometry: %#v", model)
	}
	if model["selected"] != 2 || model["top"] != 1 || model["bottomHint"] != " Esc " {
		t.Fatalf("unexpected VMenu viewport state: %#v", model)
	}
	items := model["items"].([]map[string]any)
	if items[0]["text"] != "First" || items[0]["hotkey"] != "f" ||
		items[0]["icon"] != "clock-3" || items[0]["shortcut"] != "F3" {
		t.Fatalf("unexpected first VMenu item: %#v", items[0])
	}
	if items[0]["checked"] != true {
		t.Fatalf("checked VMenu item was not normalized: %#v", items[0])
	}
	if items[1]["separator"] != true || items[2]["text"] != "Second" {
		t.Fatalf("unexpected remaining VMenu items: %#v", items)
	}
	if _, exists := items[2]["icon"]; exists {
		t.Fatalf("icon-less VMenu item serialized an empty icon: %#v", items[2])
	}
}

func TestAppVMenuModelIdentifiesDropdownOnlyComboOwner(t *testing.T) {
	combo := vtui.NewComboBox(7, 9, 24, []string{"Never", "Always", "Auto"})
	combo.SetId("panels-scrollbar")
	combo.DropdownOnly = true
	combo.Menu.SetId("panels-scrollbar-menu")
	combo.Menu.SetPosition(7, 10, 30, 14)

	model := (appVMenu{frame: combo.Menu, menu: combo.Menu}).model().ToMap()
	if model["presentation"] != "dropdown" {
		t.Fatalf("dropdown presentation missing: %#v", model)
	}
	if model["ownerId"] != vtui.SemanticID(combo) {
		t.Fatalf("dropdown owner = %#v, want %#v", model["ownerId"],
			vtui.SemanticID(combo))
	}
}

func TestAppVMenuModelIdentifiesEditHistoryOwner(t *testing.T) {
	edit := vtui.NewEdit(7, 9, 24, "mp4")
	menu := vtui.NewVMenu("History")
	menu.SetOwner(edit)
	menu.AddItem(vtui.MenuItem{Text: "mp4"})
	model := (appVMenu{frame: menu, menu: menu}).model().ToMap()
	if model["presentation"] != "dropdown" || model["ownerId"] != vtui.SemanticID(edit) {
		t.Fatalf("edit history lost its native anchor: %#v", model)
	}
}

func TestAppVMenuModelExportsNestedHeadersColorsAndStableIDs(t *testing.T) {
	parent := vtui.NewVMenu("Parent")
	parent.SetId("parent-menu")
	parent.SetPosition(2, 2, 20, 8)
	parent.AddItem(vtui.MenuItem{ID: "locations", Text: "Locations", Submenu: func() *vtui.VMenu {
		return nil
	}})
	parent.AddItem(vtui.MenuItem{
		ID: "tags-header", Text: "Tags", Header: true, Disabled: true,
	})
	parent.AddItem(vtui.MenuItem{
		ID: "red", Text: "Red", Icon: "tag-dot", IconColor: "#ff453a",
	})
	model := (appVMenu{frame: parent, menu: parent}).model().ToMap()
	items := model["items"].([]map[string]any)
	if items[0]["id"] != "locations" || items[0]["hasSubmenu"] != true {
		t.Fatalf("submenu semantics missing: %#v", items[0])
	}
	if items[1]["id"] != "tags-header" || items[1]["header"] != true ||
		items[1]["disabled"] != true {
		t.Fatalf("header semantics missing: %#v", items[1])
	}
	if items[2]["id"] != "red" || items[2]["iconColor"] != "#ff453a" {
		t.Fatalf("tag color semantics missing: %#v", items[2])
	}
}

func TestAppAutocompleteStartsWithoutImplicitSelection(t *testing.T) {
	edit := vtui.NewEdit(0, 0, 40, "git st")
	edit.History = []string{"git status", "git stash"}
	menu := vtui.NewAutoCompleteMenu(edit)

	model := (appAutocompleteMenu{
		menu: menu,
		id:   "autocomplete",
		x:    1,
		y:    2,
		w:    40,
		h:    4,
	}).model().ToMap()
	if model["selected"] != -1 {
		t.Fatalf("autocomplete selected = %#v, want -1", model["selected"])
	}
	if model["query"] != "git st" {
		t.Fatalf("autocomplete query = %#v, want exact edit text", model["query"])
	}
	if model["ownerId"] != vtui.SemanticID(edit) {
		t.Fatalf("autocomplete owner = %#v, want edit identity", model["ownerId"])
	}
	items := model["items"].([]map[string]any)
	if len(items) != 2 || items[0]["text"] != "git status" || items[1]["text"] != "git stash" {
		t.Fatalf("unexpected autocomplete items: %#v", items)
	}
}

func TestAppMenuItemFromLegacyNormalizesConsoleCheckmark(t *testing.T) {
	item := appMenuItemFromLegacy(map[string]any{
		"index":   1,
		"text":    "√Medium",
		"rawText": "√&Medium",
	})
	if item.Text != "Medium" || !item.Checked || item.RawText != "√&Medium" {
		t.Fatalf("legacy menu checkmark was not normalized: %#v", item)
	}
}

func TestAppLegacyWithoutVMenusRemovesOnlyPromotedFrame(t *testing.T) {
	menu := vtui.NewVMenu("Menu")
	menus := appVMenus{{frame: menu, menu: menu}}
	legacy := map[string]any{
		"frames": []map[string]any{
			{"id": "panels", "kind": "panels"},
			{"id": vtui.SemanticID(menu), "kind": "fallback"},
		},
	}

	filtered := appLegacyWithoutVMenus(legacy, menus)
	frames := filtered["frames"].([]map[string]any)
	if len(frames) != 1 || frames[0]["id"] != "panels" {
		t.Fatalf("unexpected filtered frames: %#v", frames)
	}
	if len(legacy["frames"].([]map[string]any)) != 2 {
		t.Fatal("legacy scene was mutated in place")
	}
}

func TestAppDetectsMenuBarSubmenuByOwnership(t *testing.T) {
	menuBar := vtui.NewMenuBar([]string{"&Files", "&Commands"})
	menuBar.SetPosition(0, 0, 79, 0)
	menuBar.Active = true
	menuBar.SelectPos = 1

	submenu := vtui.NewVMenu("Commands")
	menuBar.SetSubMenu(submenu)
	// A wide dropdown shifts left to keep its right edge inside the screen.
	submenu.SetPosition(0, 1, 79, 8)
	if !IsMenuBarSubmenu(submenu, menuBar) {
		t.Fatal("the shifted menu-bar dropdown was not detected")
	}
	standalone := vtui.NewVMenu("Commands")
	standalone.SetPosition(menuBar.GetItemX(1), 1, 79, 8)
	if IsMenuBarSubmenu(standalone, menuBar) {
		t.Fatal("the standalone menu was mistaken for the bar's dropdown")
	}
}

func TestAppShellPreservesShortenedPanelLayout(t *testing.T) {
	layout := map[string]any{"columns": 100, "splitColumn": 44, "leftBottomInsetRows": 2, "rightBottomInsetRows": 4}
	got := appShellFromLegacy(map[string]any{"panelLayout": layout}).PanelLayout
	if got.Columns != 100 || got.SplitColumn != 44 || got.LeftBottomInsetRows != 2 || got.RightBottomInsetRows != 4 {
		t.Fatalf("panel layout lost in app projection: %#v", got)
	}
	if !incrementalTestContainsString(incrementalShellPatchKeys, "panelLayout") {
		t.Fatal("panel layout must also travel through incremental shell patches")
	}
}

func TestAppAutocompleteOriginalRowAndPreviewQuery(t *testing.T) {
	edit := vtui.NewEdit(0, 0, 40, "git st")
	edit.AutoCompletePreview = true
	edit.History = []string{"git status"}
	menu := vtui.NewAutoCompleteMenu(edit)
	menu.Preview(1)
	model := (appAutocompleteMenu{menu: menu, id: "autocomplete"}).model().ToMap()
	if model["selected"] != 0 || model["query"] != "git st" {
		t.Fatalf("unstable preview model: %#v", model)
	}
	items := model["items"].([]map[string]any)
	if len(items) != 2 || items[0]["text"] != "" || items[0]["rawText"] != "git st" {
		t.Fatalf("missing original row: %#v", items)
	}
}

func TestDocumentFileStyleSurvivesSceneProjection(t *testing.T) {
	tint := false
	style := &extui.HighlightStyleModel{
		IconSource: "plugin", IconKey: "file-code", TintIcon: &tint,
		IconChoices: map[string]extui.HighlightIconChoiceModel{
			"lucide": {Kind: "asset", Value: "file-json", Order: 3, OverrideNative: true},
		},
	}
	for _, kind := range []string{"editor", "viewer", "quick_view"} {
		node := extui.SurfaceModel{Kind: kind, FileStyle: style}.ToMap()
		if got := appSurfaceFromLegacy(node).ToMap()["fileStyle"]; !reflect.DeepEqual(got, node["fileStyle"]) {
			t.Errorf("%s lost file style: %#v", kind, got)
		}
	}
}
