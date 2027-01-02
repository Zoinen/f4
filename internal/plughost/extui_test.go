package plughost

import (
	"bytes"
	"encoding/json"
	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
	msgpack "github.com/vmihailenco/msgpack/v5"
	"net"
	"path/filepath"
	"reflect"
	"strings"
	"testing"
	"time"
)

func TestExtUiRendererDialogOnlyWorkspacePublishesWithoutCellFrame(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	renderer.SetSemanticScene(panelActivationFastPathScene(0, "Panels"))
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)
	for _, title := range []string{"Searching...", "Search Results"} {
		renderer.SetSemanticScene(map[string]any{
			"type": "scene", "schema": "app", "version": extui.SceneVersion,
			"presentation": "gui", "width": 100, "height": 40,
			"dialogs": []map[string]any{{
				"id": title, "kind": "dialog", "title": title,
				"children": []map[string]any{{"kind": "table", "rows": []map[string]any{}}},
			}},
		})
		renderer.Flush()
		messages := extUiDrainBufferedMessages(t, &wire)
		published := false
		for _, message := range messages {
			encoded, err := json.Marshal(message)
			if err != nil {
				t.Fatal(err)
			}
			published = published || bytes.Contains(encoded, []byte(title))
			if message["type"] == "frame" {
				t.Fatal("native dialog required a cell frame")
			}
		}
		if !published {
			t.Fatalf("%s was held waiting for a fallback cell frame", title)
		}
	}
}

func TestExtUiProtocolRoundTrip(t *testing.T) {
	var buf bytes.Buffer
	want := map[string]any{
		"type":   "frame",
		"width":  2,
		"height": 1,
		"full":   true,
		"cells":  [][3]uint64{{0, 'A', 0x010203}, {1, 'B', 0x040506}},
	}
	if err := extUiSendMessage(&buf, want); err != nil {
		t.Fatalf("send failed: %v", err)
	}
	got, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("read failed: %v", err)
	}
	if extUiString(got, "type") != "frame" {
		t.Fatalf("type mismatch: %q", extUiString(got, "type"))
	}
	if ExtUiInt(got, "width") != 2 || ExtUiInt(got, "height") != 1 {
		t.Fatalf("size mismatch: %dx%d", ExtUiInt(got, "width"), ExtUiInt(got, "height"))
	}
	if !ExtUiBool(got, "full") {
		t.Fatal("full flag was not preserved")
	}
}

func TestExtUi_HandshakeScaling(t *testing.T) {
	c, s := net.Pipe()
	defer func() { _ = c.Close() }() // Pipe cleanup errors do not affect the assertions.
	defer func() { _ = s.Close() }() // Pipe cleanup errors do not affect the assertions.

	nonce := "testnonce"
	sendErr := make(chan error, 1)

	go func() {
		msg := map[string]any{
			"type":        "hello",
			"nonce":       nonce,
			"pixelWidth":  1000,
			"pixelHeight": 600,
			"cellWidth":   10,
			"cellHeight":  20,
		}
		sendErr <- extUiSendMessage(c, msg)
	}()

	hello, err := extUiReadMessage(s)
	if err != nil {
		t.Fatalf("failed to read hello: %v", err)
	}
	if err := <-sendErr; err != nil {
		t.Fatalf("failed to send hello: %v", err)
	}

	cols := 100
	rows := 30

	pixelW := ExtUiInt(hello, "pixelWidth")
	pixelH := ExtUiInt(hello, "pixelHeight")
	cellW := ExtUiInt(hello, "cellWidth")
	cellH := ExtUiInt(hello, "cellHeight")

	if pixelW > 0 && cellW > 0 {
		cols = pixelW / cellW
	}
	if pixelH > 0 && cellH > 0 {
		rows = pixelH / cellH
	}

	if cols != 100 {
		t.Errorf("expected cols 100 (1000/10), got %d", cols)
	}
	if rows != 30 {
		t.Errorf("expected rows 30 (600/20), got %d", rows)
	}
}

type extUiSignalWriter struct {
	writes chan struct{}
}

func extUiDrainBufferedMessages(t *testing.T, buf *bytes.Buffer) []map[string]any {
	t.Helper()
	messages := make([]map[string]any, 0, 8)
	for buf.Len() > 0 {
		message, err := extUiReadMessage(buf)
		if err != nil {
			t.Fatalf("read ExtUI message: %v", err)
		}
		messages = append(messages, message)
	}
	return messages
}

func extUiBufferedMessageOfType(messages []map[string]any, messageType string) map[string]any {
	for _, message := range messages {
		if extUiString(message, "type") == messageType {
			return message
		}
	}
	return nil
}

func extUiScenePatchPanelOperation(message map[string]any, index int) map[string]any {
	shell, _ := message["shell"].(map[string]any)
	panels, _ := shell["panels"].([]any)
	if index < 0 || index >= len(panels) {
		return nil
	}
	operation, _ := panels[index].(map[string]any)
	return operation
}

func extUiDirectPanelCatalog(message map[string]any, side int) (map[string]any, bool) {
	if extUiString(message, "type") != "panel_catalog" ||
		ExtUiInt(message, "side") != side {
		return nil, false
	}
	panel, ok := message["panel"].(map[string]any)
	return panel, ok
}

func (w *extUiSignalWriter) Write(payload []byte) (int, error) {
	select {
	case w.writes <- struct{}{}:
	default:
	}
	return len(payload), nil
}

func TestExtUiPanelCatalogMetadataCapabilityRequiresExactBoolean(t *testing.T) {
	const capability = extUiPanelCatalogMetadataCapability
	tests := []struct {
		name  string
		hello map[string]any
		want  bool
	}{
		{name: "missing", hello: map[string]any{}},
		{name: "true", hello: map[string]any{
			"capabilities": map[string]any{capability: true},
		}, want: true},
		{name: "false", hello: map[string]any{
			"capabilities": map[string]any{capability: false},
		}},
		{name: "string is not truthy", hello: map[string]any{
			"capabilities": map[string]any{capability: "true"},
		}},
		{name: "wrong map type", hello: map[string]any{
			"capabilities": map[string]bool{capability: true},
		}},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			if got := extUiHelloCapability(tc.hello, capability); got != tc.want {
				t.Fatalf("capability = %v, want %v for %#v", got, tc.want, tc.hello)
			}
		})
	}

	// Verify the concrete nested-map type produced by the wire decoder, not
	// only a hand-built Go map.
	var encoded bytes.Buffer
	if err := extUiSendMessage(&encoded, map[string]any{
		"type": "hello",
		"capabilities": map[string]any{
			capability: true,
		},
	}); err != nil {
		t.Fatalf("encode hello: %v", err)
	}
	decoded, err := extUiReadMessage(&encoded)
	if err != nil {
		t.Fatalf("decode hello: %v", err)
	}
	if !extUiHelloCapability(decoded, capability) {
		t.Fatalf("wire-decoded capability was not recognized: %#v", decoded)
	}
}

func TestExtUiHostGatesPanelCatalogMetadataRequests(t *testing.T) {
	request := map[string]any{
		"type":             "panel_catalog_metadata_request",
		"panelId":          "missing-panel",
		"path":             "missing-path",
		"catalogRevision":  int64(1),
		"metadataRevision": int64(1),
	}
	if (&ExtUiHost{}).queuePanelCatalogMetadata(request) {
		t.Fatal("metadata pull was accepted without negotiated capability")
	}

	writer := &extUiSignalWriter{writes: make(chan struct{}, 4)}
	host := &ExtUiHost{
		panelCatalogMetadataV1: true,
		send:                   &extUiMessageSender{w: writer},
	}
	if !host.queuePanelCatalogMetadata(request) {
		t.Fatal("metadata pull was rejected with negotiated capability")
	}
	select {
	case <-writer.writes:
	case <-time.After(time.Second):
		t.Fatal("negotiated metadata pull did not produce a response")
	}
}

func TestExtUiHostPrioritizesVisibleCatalogRows(t *testing.T) {
	old := vtui.FrameManager
	fm := vtui.NewFrameManager()
	fm.Init(vtui.NewSilentScreenBuf())
	vtui.FrameManager = fm
	t.Cleanup(func() {
		fm.Shutdown()
		vtui.FrameManager = old
	})

	host := &ExtUiHost{panelCatalogRowsV1: true}
	host.queuePanelCatalogRows(map[string]any{"offset": 48, "limit": 64})
	select {
	case <-fm.TaskChan:
	case <-time.After(time.Second):
		t.Fatal("prefetch did not use the ordinary queue")
	}
	host.queuePanelCatalogRows(map[string]any{"offset": 20000, "limit": 64, "visible": true})
	select {
	case <-fm.PriorityTaskChan:
	default:
		t.Fatal("visible page did not use the input queue")
	}
}

func TestExtUiHostPreservesNativeKeyRepeatHint(t *testing.T) {
	reader := vtinput.NewReader(bytes.NewReader(nil), true)
	defer reader.Close()
	host := &ExtUiHost{reader: reader}

	host.handleMessage(map[string]any{
		"type":   "key",
		"vk":     int(vtinput.VK_TAB),
		"down":   true,
		"repeat": true,
	})

	event := <-reader.EventChan
	if event == nil || event.VirtualKeyCode != vtinput.VK_TAB || event.RepeatCount <= 1 {
		t.Fatalf("native autorepeat hint was lost: %#v", event)
	}
}

func TestExtUiHostForwardsApplicationActivation(t *testing.T) {
	reader := vtinput.NewReader(bytes.NewReader(nil), true)
	defer reader.Close()
	host := &ExtUiHost{reader: reader}
	for _, focused := range []bool{false, true} {
		host.handleMessage(map[string]any{"type": "focus", "focused": focused})
		event := <-reader.EventChan
		if event == nil || event.Type != vtinput.FocusEventType || event.SetFocus != focused || event.InputSource != "extui" {
			t.Fatalf("application activation was not preserved: %#v", event)
		}
	}
}

func TestExtUiRenderer_DisablesTerminalRedrawHeartbeat(t *testing.T) {
	renderer := NewExtUiRenderer(nil, nil)
	if renderer.WantsPeriodicRedraw() {
		t.Fatal("native external UI must own idle cursor animation")
	}
	if !renderer.UsesEventDrivenResize() {
		t.Fatal("native external UI must use its authoritative resize events")
	}
}

func TestExtUiExecutablePathsPreferMacOSQtBundle(t *testing.T) {
	mac := extUiExecutablePaths("/opt/f4/bin", "f4-qt-host", "darwin")
	wantMac := []string{
		"/opt/f4/bin/f4-qt-host.app/Contents/MacOS/f4-qt-host",
		"/opt/f4/bin/f4-qt-host",
	}
	if !reflect.DeepEqual(mac, wantMac) {
		t.Fatalf("macOS Qt paths = %#v, want %#v", mac, wantMac)
	}

	linux := extUiExecutablePaths("/opt/f4/bin", "f4-qt-host", "linux")
	if want := []string{"/opt/f4/bin/f4-qt-host"}; !reflect.DeepEqual(linux, want) {
		t.Fatalf("Linux Qt paths = %#v, want %#v", linux, want)
	}

	custom := extUiExecutablePaths("/opt/f4/bin", "custom-host", "darwin")
	if want := []string{"/opt/f4/bin/custom-host"}; !reflect.DeepEqual(custom, want) {
		t.Fatalf("custom macOS host paths = %#v, want %#v", custom, want)
	}
}

func TestExternalUIBackendArgsScopeQmlIconsToQt(t *testing.T) {
	oldIconSet := config.App.QmlIconSet
	oldFont := config.App.GuiFont
	oldUseSystemFont := config.App.GuiUseSystemMonospace
	oldFontSize := config.App.GuiFontSize
	defer func() {
		config.App.QmlIconSet = oldIconSet
		config.App.GuiFont = oldFont
		config.App.GuiUseSystemMonospace = oldUseSystemFont
		config.App.GuiFontSize = oldFontSize
	}()

	config.App.QmlIconSet = config.QmlIconSetSystem
	config.App.GuiUseSystemMonospace = false
	config.App.GuiFont = "JetBrains Mono"
	config.App.GuiFontSize = 21
	qtArgs := externalUIBackendArgs("qt")
	want := []string{
		"--f4-icon-set=system",
		"--f4-font-family=JetBrains Mono",
		"--f4-font-size=21",
		"--f4-window-geometry-file=" + filepath.Join(
			config.GetF4ConfigDir(), "window-geometry.ini"),
	}
	if !reflect.DeepEqual(qtArgs, want) {
		t.Fatalf("Qt backend args = %#v", qtArgs)
	}
	if args := externalUIBackendArgs("ext:custom-host"); len(args) != 0 {
		t.Fatalf("generic external host received QML-only args: %#v", args)
	}

	config.App.QmlIconSet = config.QmlIconSetMode("invalid")
	if args := externalUIBackendArgs("qt"); len(args) != 4 || args[0] != "--f4-icon-set=lucide" {
		t.Fatalf("invalid icon set was not normalized: %#v", args)
	}
}

func TestExtUiRenderer_DeduplicatesSemanticScenes(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{
		send: &extUiMessageSender{w: &buf},
	}

	first := map[string]any{
		"type": "scene",
		"shell": map[string]any{
			"activePanel": 0,
			"panels": []map[string]any{{
				"catalogRevision": int64(7),
				"entries":         []map[string]any{{"entryId": "photo:1"}},
			}},
		},
	}
	renderer.SetSemanticScene(first)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &buf)

	// ExportSemanticScene allocates new maps and slices on each redraw. Equal
	// content must still be suppressed before it reaches MessagePack and Qt.
	equalScene := map[string]any{
		"type": "scene",
		"shell": map[string]any{
			"activePanel": 0,
			"panels": []map[string]any{{
				"catalogRevision": int64(7),
				"entries":         []map[string]any{{"entryId": "photo:1"}},
			}},
		},
	}
	renderer.SetSemanticScene(equalScene)
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("equal semantic scene was sent again (%d bytes)", buf.Len())
	}

	changed := map[string]any{
		"type": "scene",
		"shell": map[string]any{
			"activePanel": 0,
			"panels": []map[string]any{{
				"catalogRevision": int64(7),
				"entries":         []map[string]any{{"entryId": "photo:2"}},
			}},
		},
	}
	renderer.SetSemanticScene(changed)
	// Returning to the last delivered state before Flush cancels the transient
	// pending snapshot instead of sending a redundant scene.
	renderer.SetSemanticScene(equalScene)
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("reverted pending semantic scene was sent (%d bytes)", buf.Len())
	}

	renderer.SetSemanticScene(changed)
	renderer.Flush()
	messages := extUiDrainBufferedMessages(t, &buf)
	got := extUiBufferedMessageOfType(messages, "panel_catalog_snapshot")
	if got == nil {
		t.Fatalf("changed panel stream was not sent: %#v", messages)
	}
	state := got["state"].(map[string]any)
	entries := state["panel"].(map[string]any)["entries"].([]any)
	if id := entries[0].(map[string]any)["entryId"]; id != "photo:2" {
		t.Fatalf("changed scene entry mismatch: %v", id)
	}
}

func TestExtUiRenderer_CommandLineChangesUseSmallCoalescedPatch(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{
		send: &extUiMessageSender{w: &buf},
	}

	scene := func(text string, cursor int, entryID string) map[string]any {
		result := map[string]any{
			"type": "scene",
			"shell": map[string]any{
				"activePanel": 0,
				"commandLine": map[string]any{
					"text":    text,
					"cursorX": cursor,
				},
				"panels": []map[string]any{{
					"catalogRevision": int64(7),
					"entries": []map[string]any{{
						"entryId": entryID,
						"name":    strings.Repeat("large-catalog-entry", 1024),
					}},
				}},
			},
		}
		if text != "" {
			result["menus"] = []map[string]any{{
				"id":    "command-history",
				"role":  "autocomplete",
				"query": text,
				"items": []map[string]any{{"text": text + "-completion"}},
			}}
		}
		return result
	}

	initial := scene("", 0, "photo:1")
	renderer.SetSemanticScene(initial)
	renderer.Flush()
	initialWireBytes := buf.Len()
	extUiDrainBufferedMessages(t, &buf)

	// Several keystrokes before the renderer flushes must collapse to the most
	// recent authoritative command line, without retransmitting either panel.
	renderer.SetSemanticScene(scene("a", 1, "photo:1"))
	renderer.SetSemanticScene(scene("ab", 2, "photo:1"))
	renderer.SetSemanticScene(scene("abc", 3, "photo:1"))
	renderer.Flush()
	patchWireBytes := buf.Len()
	got, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("command-line patch was not sent: %v", err)
	}
	if got["type"] != "command_line" {
		t.Fatalf("expected command_line patch, got %#v", got["type"])
	}
	commandLine := got["commandLine"].(map[string]any)
	if commandLine["text"] != "abc" || ExtUiInt(commandLine, "cursorX") != 3 {
		t.Fatalf("latest command line was not coalesced: %#v", commandLine)
	}
	if _, exists := got["shell"]; exists {
		t.Fatalf("command-line patch unexpectedly contains the shell catalog")
	}
	menus := got["menus"].([]any)
	if len(menus) != 1 || menus[0].(map[string]any)["role"] != "autocomplete" {
		t.Fatalf("autocomplete state was not carried by the small patch: %#v", menus)
	}
	if patchWireBytes*20 >= initialWireBytes {
		t.Fatalf("patch is not materially smaller: patch=%d full=%d",
			patchWireBytes, initialWireBytes)
	}

	// The patch advances the delivered logical scene, so an identical redraw
	// is suppressed and returning to it before Flush cancels a transient edit.
	renderer.SetSemanticScene(scene("abc", 3, "photo:1"))
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("identical command line was sent again (%d bytes)", buf.Len())
	}
	renderer.SetSemanticScene(scene("abcd", 4, "photo:1"))
	renderer.SetSemanticScene(scene("abc", 3, "photo:1"))
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("reverted command line was sent (%d bytes)", buf.Len())
	}

	// Any simultaneous non-command-line mutation must fall back to a complete
	// scene so the native client cannot apply a patch to a stale catalog.
	renderer.SetSemanticScene(scene("abcd", 4, "photo:2"))
	renderer.Flush()
	messages := extUiDrainBufferedMessages(t, &buf)
	if extUiBufferedMessageOfType(messages, "scene") != nil {
		t.Fatalf("catalog mutation sent a whole scene: %#v", messages)
	}
	if extUiBufferedMessageOfType(messages, "panel_catalog_snapshot") == nil {
		t.Fatalf("catalog mutation omitted its panel stream: %#v", messages)
	}
}

func TestExtUiRenderer_PanelActivationUsesRevisionedCatalogFreePatch(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{
		send: &extUiMessageSender{w: &buf},
	}

	scene := func(activeSide int, rightEntryID string) map[string]any {
		return map[string]any{
			"type": "scene",
			"shell": map[string]any{
				"activePanel": activeSide,
				"panels": []map[string]any{
					{
						"id":              "left",
						"side":            0,
						"active":          activeSide == 0,
						"catalogRevision": int64(7),
						"entries": []map[string]any{{
							"entryId": "left:1",
							"name":    strings.Repeat("large-left-entry", 1024),
						}},
					},
					{
						"id":              "right",
						"side":            1,
						"active":          activeSide == 1,
						"catalogRevision": int64(11),
						"entries": []map[string]any{{
							"entryId": rightEntryID,
							"name":    strings.Repeat("large-right-entry", 1024),
						}},
					},
				},
			},
		}
	}

	renderer.SetSemanticScene(scene(0, "right:1"))
	renderer.Flush()
	fullWireBytes := buf.Len()
	extUiDrainBufferedMessages(t, &buf)

	renderer.QueuePanelActivation(1)
	renderer.SetSemanticScene(scene(1, "right:1"))
	// A duplicate semantic export in the same redraw must not enqueue a
	// second acknowledgement or fall back to the full catalog.
	renderer.SetSemanticScene(scene(1, "right:1"))
	renderer.Flush()
	patchWireBytes := buf.Len()
	patch, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("activation patch was not sent: %v", err)
	}
	if patch["type"] != "panel_activation" || ExtUiInt(patch, "activePanel") != 1 {
		t.Fatalf("unexpected activation patch: %#v", patch)
	}
	if ExtUiInt(patch, "revision") != 1 {
		t.Fatalf("first activation revision = %v, want 1", patch["revision"])
	}
	if _, present := patch["shell"]; present {
		t.Fatalf("activation patch contains semantic shell/catalog: %#v", patch)
	}
	// v4 adds stream identity and two independent revision counters to the
	// tiny scalar payload. It must still remain comfortably below one percent
	// of either catalog-bearing scene.
	if patchWireBytes >= 256 || patchWireBytes*100 >= fullWireBytes {
		t.Fatalf("activation patch is not tiny: patch=%d full=%d",
			patchWireBytes, fullWireBytes)
	}
	if buf.Len() != 0 {
		t.Fatalf("activation emitted an extra protocol message (%d bytes)", buf.Len())
	}

	// The delivered logical scene advances with the patch and the wire
	// revision stays monotonic across subsequent Tab transitions.
	renderer.QueuePanelActivation(0)
	renderer.SetSemanticScene(scene(0, "right:1"))
	renderer.Flush()
	patch, err = extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("second activation patch was not sent: %v", err)
	}
	if patch["type"] != "panel_activation" || ExtUiInt(patch, "revision") != 2 {
		t.Fatalf("unexpected second activation patch: %#v", patch)
	}

	// A Tab hint is only an optimization hint. Any simultaneous authoritative
	// catalog mutation must still transmit a complete scene.
	renderer.QueuePanelActivation(1)
	renderer.SetSemanticScene(scene(1, "right:2"))
	renderer.Flush()
	messages := extUiDrainBufferedMessages(t, &buf)
	if extUiBufferedMessageOfType(messages, "scene") != nil {
		t.Fatalf("catalog mutation sent a whole scene: %#v", messages)
	}
	if extUiBufferedMessageOfType(messages, "panel_catalog_snapshot") == nil {
		t.Fatalf("catalog mutation omitted its panel stream: %#v", messages)
	}
}

func panelActivationFastPathScene(activeSide int, shellTitle string) map[string]any {
	panel := func(side int, active bool, prefix string) map[string]any {
		return map[string]any{
			"id": prefix, "kind": "filePanel", "side": side,
			"active": active, "path": prefix + `:\catalog`,
			"catalogRevision":   int64(10 + side),
			"selectionRevision": int64(1), "metadataDeferred": true,
			"metadataRevision": int64(10 + side),
			"entries": []map[string]any{{
				"entryId": prefix + ":entry",
				"name":    strings.Repeat(prefix+"-catalog", 128),
			}},
		}
	}
	shell := func(id string, active int, title string) map[string]any {
		return map[string]any{
			"id": id, "kind": "shell", "mode": "panels", "title": title,
			"activePanel": active, "showPanels": true,
			"showLeftPanel": true, "showRightPanel": true,
			"terminalActive": false, "terminalBusy": false,
			"wide": false, "fallback": false,
			"panels": []map[string]any{
				panel(0, active == 0, id+":left"),
				panel(1, active == 1, id+":right"),
			},
			"terminal": map[string]any{
				"id": id + ":terminal", "kind": "terminal", "title": "Shell",
				"visible": false, "focused": false, "altScreen": false, "busy": false,
				"cursorX": 1, "cursorY": 0,
				"rows": []map[string]any{{"index": 0, "runs": []map[string]any{{"text": "prompt"}}}},
			},
		}
	}
	activeFrame := shell("shell-0", activeSide, shellTitle)
	inactiveFrame := shell("shell-1", 1, "Inactive workspace")
	frames := []map[string]any{activeFrame}
	screens := []map[string]any{
		{"index": 0, "active": true, "title": shellTitle, "frames": frames},
		{"index": 1, "active": false, "title": "Inactive workspace",
			"frames": []map[string]any{inactiveFrame}},
	}
	legacy := map[string]any{
		"activeScreen": 0,
		"frames":       frames,
		"screens":      screens,
	}
	return map[string]any{
		"type": "scene", "schema": "app", "version": extui.SceneVersion,
		"activeScreen": 0,
		"shell":        shell("shell-0", activeSide, shellTitle),
		"frames":       frames, "screens": screens, "legacy": legacy,
	}
}

func TestExtUiRenderer_DirectPanelActivationSkipsOneExportAndAdvancesScene(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}
	initial := panelActivationFastPathScene(0, `Panels: C:\left`)
	initial["shell"].(map[string]any)["commandLine"] = map[string]any{
		"id": "command-line", "kind": "commandLine",
		"promptRuns": []map[string]any{{"text": `C:\left>`}},
		"text":       "", "cursorX": 8,
	}
	renderer.SetSemanticScene(initial)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &buf)

	renderer.BeginSemanticSceneUpdate()
	commandLine := map[string]any{
		"id": "command-line", "kind": "commandLine",
		"promptRuns": []map[string]any{{"text": `D:\right>`}},
		"text":       "", "cursorX": 9,
	}
	renderer.QueuePanelActivationState(
		1, `Panels: D:\right`, commandLine)
	renderer.EndSemanticSceneUpdate()
	if !renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("eligible plain Tab did not suppress its semantic export")
	}
	if renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("semantic export suppression was not one-shot")
	}
	renderer.Flush()
	patch, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("direct activation patch was not sent: %v", err)
	}
	if patch["type"] != "panel_activation" ||
		ExtUiInt(patch, "activePanel") != 1 ||
		patch["shellTitle"] != `Panels: D:\right` {
		t.Fatalf("unexpected direct activation patch: %#v", patch)
	}
	gotCommandLine, ok := patch["commandLine"].(map[string]any)
	if !ok || gotCommandLine["id"] != "command-line" {
		t.Fatalf("activation command line = %#v", patch["commandLine"])
	}
	gotPromptRuns, ok := gotCommandLine["promptRuns"].([]any)
	if !ok || len(gotPromptRuns) != 1 {
		t.Fatalf("activation prompt runs = %#v", gotCommandLine["promptRuns"])
	}
	gotPromptRun, ok := gotPromptRuns[0].(map[string]any)
	if !ok || gotPromptRun["text"] != `D:\right>` {
		t.Fatalf("activation prompt run = %#v", gotPromptRuns[0])
	}
	if _, present := patch["shell"]; present {
		t.Fatalf("direct activation carried a catalog: %#v", patch)
	}

	want := panelActivationFastPathScene(1, `Panels: D:\right`)
	want["shell"].(map[string]any)["commandLine"] = commandLine
	if !reflect.DeepEqual(renderer.lastScene, want) {
		t.Fatal("direct activation did not advance the renderer's complete logical scene")
	}
	// A later ordinary export must compare cleanly; otherwise the direct path
	// merely defers the same megabyte-scale scene by one render.
	renderer.SetSemanticScene(want)
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("scene matching the direct activation was resent (%d bytes)", buf.Len())
	}
}

func TestExtUiRenderer_NativeDirectActivationDefersOneWholeRender(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	initial := panelActivationFastPathScene(0, `Panels: C:\left`)
	renderer.SetSemanticScene(initial)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)
	if !renderer.nativeCellFrameSuppressed {
		t.Fatal("native app scene did not take ownership of the cell surface")
	}

	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	renderer.EndSemanticSceneUpdate()
	renderer.BindSemanticRenderPhaseDeferral(0)
	patch, err := extUiReadMessage(&wire)
	if err != nil || patch["type"] != "panel_activation" {
		t.Fatalf("direct activation was not sent: %#v, %v", patch, err)
	}
	if !renderer.ConsumeSemanticRenderPhaseDeferral(0) {
		t.Fatal("native direct activation did not defer its redundant render")
	}
	if renderer.ConsumeSemanticRenderPhaseDeferral(0) {
		t.Fatal("whole-render deferral was not one-shot")
	}
	if renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("whole-render deferral left a stale export-suppression permit")
	}

	// A redraw after the boundary changes the generation and restores the full
	// authoritative render/export path.
	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(0, `Panels: C:\left`)
	renderer.EndSemanticSceneUpdate()
	renderer.BindSemanticRenderPhaseDeferral(7)
	if _, err := extUiReadMessage(&wire); err != nil {
		t.Fatalf("second direct activation was not sent: %v", err)
	}
	if renderer.ConsumeSemanticRenderPhaseDeferral(8) {
		t.Fatal("newer redraw generation did not cancel whole-render deferral")
	}
	if renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("newer redraw generation left stale export suppression")
	}

	// A later unhandled mutation also invalidates a newly armed permit.
	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	renderer.EndSemanticSceneUpdate()
	renderer.BindSemanticRenderPhaseDeferral(8)
	if _, err := extUiReadMessage(&wire); err != nil {
		t.Fatalf("third direct activation was not sent: %v", err)
	}
	renderer.BeginSemanticSceneUpdate()
	renderer.EndSemanticSceneUpdate()
	if renderer.ConsumeSemanticRenderPhaseDeferral(8) {
		t.Fatal("unverified mutation did not cancel whole-render deferral")
	}
}

func TestExtUiRenderer_DirectEditorCursorStateIsTinyAndDefersRender(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	rows := make([]map[string]any, 500)
	for index := range rows {
		rows[index] = map[string]any{
			"index": index, "text": strings.Repeat("document-row-", 20),
		}
	}
	initial := map[string]any{
		"type": "scene", "schema": "app", "version": extui.SceneVersion,
		"width": 120, "height": 40, "activeScreen": 0,
		"surface": map[string]any{
			"id": "editor:music.svg", "kind": "editor",
			"documentKey": "editor:music.svg", "layoutRevision": uint64(3),
			"pointerReleaseId": "",
			"windowGeneration": uint64(7),
			"cursorLine":       0, "cursorPos": 0,
			"cursorVisualRow": 0, "cursorVisualColumn": 0,
			"cursorVisible": true, "cursorShape": "underline",
			"cursorAbsoluteRow": int64(0), "cursorAbsoluteColumn": 0,
			"selection": false, "selectionAnchorRow": int64(0),
			"selectionAnchorColumn": 0, "selectionForeground": "#ffffff",
			"selectionBackground": "#3b6290", "selectionBold": false,
			"selectionUnderline": false, "selectionStrikeout": false, "rows": rows,
			"topBarLeft": " music.svg", "topBarRight": " UTF-8 │ 1,0     ",
		},
	}
	renderer.SetSemanticScene(initial)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)
	if !renderer.nativeCellFrameSuppressed {
		t.Fatal("native editor scene did not own the cell surface")
	}

	renderer.BeginSemanticSceneUpdate()
	state := map[string]any{
		"documentKey": "editor:music.svg", "layoutRevision": uint64(3),
		"windowGeneration": uint64(7),
		"cursorLine":       0, "cursorPos": 1,
		"cursorVisualRow": 0, "cursorVisualColumn": 1,
		"cursorVisible": true, "cursorShape": "underline",
		"cursorAbsoluteRow": int64(0), "cursorAbsoluteColumn": 1,
		"selection": true, "selectionAnchorRow": int64(0),
		"selectionAnchorColumn": 0, "selectionForeground": "#ffffff",
		"selectionBackground": "#3b6290", "selectionBold": false,
		"selectionUnderline": false, "selectionStrikeout": false,
		"topBarRight": " UTF-8 │ 1,1     ",
	}
	if !renderer.QueueSurfaceState("editor:music.svg", state) {
		t.Fatal("bounded cursor state was rejected")
	}
	message, err := extUiReadMessage(&wire)
	if err != nil {
		t.Fatalf("cursor state was not sent immediately: %v", err)
	}
	if message["type"] != "scene_patch" ||
		semantic.Int64(message["baseRevision"]) != 1 ||
		semantic.Int64(message["revision"]) != 2 {
		t.Fatalf("unexpected cursor patch envelope: %#v", message)
	}
	surfacePatch, ok := message["surface"].(map[string]any)
	if !ok || surfacePatch["id"] != "editor:music.svg" {
		t.Fatalf("cursor patch lost surface identity: %#v", message["surface"])
	}
	if semanticValueContainsKey(message, "rows") ||
		semanticValueContainsKey(message, "windowRows") {
		t.Fatalf("cursor patch leaked document content: %#v", message)
	}
	if semanticValueContainsKey(message, "pointerReleaseId") {
		t.Fatal("sent a new scalar key to a client that did not request acknowledgement")
	}
	payload, err := msgpack.Marshal(message)
	if err != nil {
		t.Fatal(err)
	}
	if len(payload) > 768 {
		t.Fatalf("cursor patch is %d bytes; expected a tiny scalar packet", len(payload))
	}
	renderer.EndSemanticSceneUpdate()
	renderer.BindSemanticRenderPhaseDeferral(19)
	if !renderer.ConsumeSemanticRenderPhaseDeferral(19) {
		t.Fatal("direct cursor state did not defer the redundant editor render")
	}
	installed := renderer.lastScene["surface"].(map[string]any)
	if semantic.Int(installed["cursorPos"]) != 1 || len(semantic.AppMapSlice(installed["rows"])) != 500 {
		t.Fatalf("cursor state did not preserve the installed document: %#v", installed)
	}
	state["pointerReleaseId"] = "release-9"
	for _, selection := range []bool{true, false} {
		renderer.BeginSemanticSceneUpdate()
		state["selection"] = selection
		if !renderer.QueueSurfaceState("editor:music.svg", state) {
			t.Fatal("release acknowledgement rejected")
		}
		renderer.EndSemanticSceneUpdate()
		message, err := extUiReadMessage(&wire)
		if err != nil {
			t.Fatal(err)
		}
		surface := semantic.AppMap(semantic.AppMap(message["surface"])["set"])
		if surface["pointerReleaseId"] != "release-9" || semanticValueContainsKey(message, "rows") {
			t.Fatalf("selection=%v did not preserve the release in a row-free patch: %#v", selection, message)
		}
	}
}

func TestExtUiRenderer_DirectEditorCursorStateRejectsWrongSurface(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	renderer.SetSemanticScene(map[string]any{
		"type": "scene", "schema": "app", "version": extui.SceneVersion,
		"surface": map[string]any{
			"id": "editor:one", "kind": "editor",
			"documentKey": "editor:one", "layoutRevision": uint64(1),
			"windowGeneration": uint64(1),
			"cursorLine":       0, "cursorPos": 0,
			"cursorVisualRow": 0, "cursorVisualColumn": 0,
			"cursorVisible": true, "cursorShape": "underline",
			"cursorAbsoluteRow": int64(0), "cursorAbsoluteColumn": 0,
			"selection": false, "selectionAnchorRow": int64(0),
			"selectionAnchorColumn": 0, "selectionForeground": "#ffffff",
			"selectionBackground": "#3b6290", "selectionBold": false,
			"selectionUnderline": false, "selectionStrikeout": false,
			"topBarRight": " UTF-8 │ 1,0     ",
		},
	})
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)
	renderer.BeginSemanticSceneUpdate()
	if renderer.QueueSurfaceState("editor:replacement", map[string]any{
		"documentKey": "editor:replacement", "layoutRevision": uint64(1),
		"windowGeneration": uint64(1),
		"cursorLine":       0, "cursorPos": 1,
		"cursorVisualRow": 0, "cursorVisualColumn": 1,
		"cursorVisible": true, "cursorShape": "underline",
		"cursorAbsoluteRow": int64(0), "cursorAbsoluteColumn": 1,
		"selection": false, "selectionAnchorRow": int64(0),
		"selectionAnchorColumn": 0, "selectionForeground": "#ffffff",
		"selectionBackground": "#3b6290", "selectionBold": false,
		"selectionUnderline": false, "selectionStrikeout": false,
		"topBarRight": " UTF-8 │ 1,1     ",
	}) {
		t.Fatal("cursor state for a replacement surface was accepted")
	}
	if wire.Len() != 0 || renderer.sceneRevision != 1 {
		t.Fatalf("rejected cursor state changed wire/revision: bytes=%d revision=%d",
			wire.Len(), renderer.sceneRevision)
	}
	renderer.EndSemanticSceneUpdate()
}

func TestExtUiRenderer_ExplicitUnchangedInputDefersNativeRender(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	renderer.SetSemanticScene(panelActivationFastPathScene(0, `C:\large`))
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)

	renderer.BeginSemanticSceneUpdate()
	if !renderer.SetSemanticInputUnchanged() {
		t.Fatal("explicit unchanged input proof was rejected")
	}
	renderer.EndSemanticSceneUpdate()
	renderer.BindSemanticRenderPhaseDeferral(31)
	if !renderer.ConsumeSemanticRenderPhaseDeferral(31) {
		t.Fatal("unchanged native input did not defer its intermediate render")
	}
	if wire.Len() != 0 || renderer.sceneRevision != 1 {
		t.Fatalf("unchanged input wrote protocol state: bytes=%d revision=%d",
			wire.Len(), renderer.sceneRevision)
	}
}

func TestExtUiRenderer_DirectActivationSuppressesSceneInCellFallback(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	initial := panelActivationFastPathScene(0, `Panels: C:\left`)
	initial["shell"].(map[string]any)["fallback"] = true
	initial["shell"].(map[string]any)["reason"] = "resized panels"
	renderer.SetSemanticScene(initial)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)
	if renderer.nativeCellFrameSuppressed {
		t.Fatal("cell fallback incorrectly hid its grid")
	}

	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	renderer.EndSemanticSceneUpdate()
	activation, err := extUiReadMessage(&wire)
	if err != nil || activation["type"] != "panel_activation" {
		t.Fatalf("fallback activation was not compact: %#v, %v", activation, err)
	}
	renderer.BeginSemanticSceneUpdate()
	if !renderer.EndSemanticSceneUpdateUnchanged() {
		t.Fatal("no-op key release discarded the fallback activation proof")
	}
	if !renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("fallback activation did not suppress the complete semantic scene")
	}
	renderer.BindSemanticRenderPhaseDeferral(42)
	if renderer.ConsumeSemanticRenderPhaseDeferral(42) {
		t.Fatal("cell fallback skipped the grid render it still needs")
	}
}

func TestExtUiRenderer_UnchangedTaskBoundaryPreservesExistingDirectProofs(t *testing.T) {
	t.Run("activation", func(t *testing.T) {
		var wire bytes.Buffer
		renderer := &ExtUiRenderer{
			send:                         &extUiMessageSender{w: &wire},
			NativeSemanticSurfaceEnabled: true,
		}
		renderer.SetSemanticScene(panelActivationFastPathScene(0, `Panels: C:\left`))
		renderer.Flush()
		extUiDrainBufferedMessages(t, &wire)

		renderer.BeginSemanticSceneUpdate()
		renderer.QueuePanelActivation(1, `Panels: D:\right`)
		renderer.EndSemanticSceneUpdate()
		renderer.BindSemanticRenderPhaseDeferral(17)
		_, _ = extUiReadMessage(&wire)

		renderer.BeginSemanticSceneUpdate()
		if !renderer.EndSemanticSceneUpdateUnchanged() {
			t.Fatal("no-op task boundary was not accepted")
		}
		if !renderer.ConsumeSemanticRenderPhaseDeferral(17) {
			t.Fatal("no-op task boundary discarded the preceding activation permit")
		}
	})

	t.Run("catalog", func(t *testing.T) {
		var wire bytes.Buffer
		renderer := &ExtUiRenderer{
			send:                         &extUiMessageSender{w: &wire},
			NativeSemanticSurfaceEnabled: true,
		}
		renderer.SetSemanticScene(panelActivationFastPathScene(0, `Panels: C:\left`))
		renderer.Flush()
		extUiDrainBufferedMessages(t, &wire)
		panels, ok := semantic.SemanticScenePanelMaps(renderer.lastScene)
		if !ok || len(panels) != 2 {
			t.Fatal("initial scene has no panels")
		}
		panel := semantic.SemanticShallowMapCopy(panels[0])
		panel["path"] = `C:\left\child`
		panel["title"] = `C:\left\child`
		panel["catalogRevision"] = int64(12)
		panel["metadataRevision"] = int64(12)
		panel["entries"] = []map[string]any{{"entryId": "child", "name": "child"}}
		beforeRevision := renderer.sceneRevision
		if !renderer.QueuePanelCatalogState(0, panel, `Panels: C:\left\child`, "") {
			t.Fatal("exact catalog replacement was rejected")
		}
		message, _ := extUiReadMessage(&wire)
		deliveredPanel, ok := extUiDirectPanelCatalog(message, 0)
		if !ok || deliveredPanel["path"] != `C:\left\child` ||
			renderer.sceneRevision != beforeRevision+1 {
			t.Fatalf("catalog replacement did not advance exact scene state: %#v", message)
		}

		renderer.BeginSemanticSceneUpdate()
		if !renderer.EndSemanticSceneUpdateUnchanged() {
			t.Fatal("no-op task boundary was not accepted")
		}
		if renderer.sceneRevision != beforeRevision+1 {
			t.Fatal("no-op task boundary changed the installed catalog revision")
		}
		if renderer.ConsumeSemanticRenderPhaseDeferral(0) {
			t.Fatal("catalog-only patch hid a later derived-state render")
		}
	})
}

type navigationPresentation struct {
	PresentationAdapter
	state map[string]any
}

func (p navigationPresentation) MenuState(*vtui.SemanticContext) (map[string]any, bool) {
	return p.state, true
}

func TestPanelCatalogNavigationChromeRequiresCapability(t *testing.T) {
	state := map[string]any{
		"workspaceTabs": map[string]any{"visible": true, "tabs": []map[string]any{{"title": "child"}}},
		"keyBar":        map[string]any{"visible": true, "items": []map[string]any{{"label": "View"}}},
	}
	old := Presentation
	Presentation = navigationPresentation{old, state}
	t.Cleanup(func() { Presentation = old })
	for _, enabled := range []bool{false, true} {
		var wire bytes.Buffer
		renderer := &ExtUiRenderer{
			send:                         &extUiMessageSender{w: &wire},
			NativeSemanticSurfaceEnabled: true,
			panelNavigationChrome:        enabled,
		}
		renderer.SetSemanticScene(panelActivationFastPathScene(0, "Panels"))
		renderer.Flush()
		extUiDrainBufferedMessages(t, &wire)
		panels, _ := semantic.SemanticScenePanelMaps(renderer.lastScene)
		panel := semantic.SemanticShallowMapCopy(panels[0])
		panel["path"] = "C:/left/child"
		panel["catalogRevision"], panel["metadataRevision"] = int64(12), int64(12)
		if !renderer.queuePanelCatalogState(0, panel, "child", nil, true, "") {
			t.Fatal("catalog rejected")
		}
		message, err := extUiReadMessage(&wire)
		if err != nil {
			t.Fatal(err)
		}
		for key, value := range state {
			if _, sent := message[key]; sent != enabled {
				t.Fatalf("navigation chrome %v: sent %s = %v", enabled, key, sent)
			}
			if enabled && (!reflect.DeepEqual(renderer.lastScene[key], value) ||
				!reflect.DeepEqual(renderer.lastCompactScene[key], value)) {
				t.Fatalf("catalog did not update %s in both snapshots", key)
			}
		}
	}
}

func TestExtUiRenderer_PanelCatalogCarriesCursorRevealAcrossNavigation(t *testing.T) {
	// A view change requests a reveal for the selected folder. Entering it
	// clears the request and returning to it restores the same revision.
	for _, tc := range []struct {
		name, from, to string
		reveal         bool
	}{
		{"enter", "C:/", "C:/Recovery", false},
		{"return", "C:/Recovery", "C:/", true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			var wire bytes.Buffer
			renderer := &ExtUiRenderer{
				send:                         &extUiMessageSender{w: &wire},
				NativeSemanticSurfaceEnabled: true,
			}
			scene := panelActivationFastPathScene(0, "Panels")
			panels, _ := semantic.SemanticScenePanelMaps(scene)
			panels[0]["path"] = tc.from
			if !tc.reveal {
				panels[0]["cursorRevealRevision"] = int64(7)
			}
			renderer.SetSemanticScene(scene)
			renderer.Flush()
			extUiDrainBufferedMessages(t, &wire)

			next := semantic.SemanticShallowMapCopy(panels[0])
			next["path"] = tc.to
			next["catalogRevision"] = int64(12)
			delete(next, "cursorRevealRevision")
			if tc.reveal {
				next["cursorRevealRevision"] = int64(7)
			}
			if !renderer.QueuePanelCatalogState(0, next, "", "") {
				t.Fatal("a cursor reveal forced a full scene instead of a panel catalog")
			}
			message, err := extUiReadMessage(&wire)
			if err != nil {
				t.Fatal(err)
			}
			panel, _ := message["panel"].(map[string]any)
			if message["type"] != "panel_catalog" || panel["path"] != tc.to ||
				semantic.Int64(panel["cursorRevealRevision"]) != semantic.Int64(next["cursorRevealRevision"]) {
				t.Fatalf("incorrect destination catalog: %#v", message)
			}
		})
	}
}

func TestExtUiRenderer_UnchangedTaskBoundaryRejectsTouchedSemanticState(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	renderer.SetSemanticScene(panelActivationFastPathScene(0, `Panels: C:\left`))
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)

	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	if renderer.EndSemanticSceneUpdateUnchanged() {
		t.Fatal("task which queued a direct activation was accepted as unchanged")
	}
	renderer.EndSemanticSceneUpdate()
}

func TestExtUiRenderer_UnchangedTaskBoundaryIsPresentationIndependent(t *testing.T) {
	textRenderer := &ExtUiRenderer{NativeSemanticSurfaceEnabled: true}
	textScene := panelActivationFastPathScene(0, `Panels: C:\left`)
	textScene["presentation"] = "text"
	textRenderer.SetSemanticScene(textScene)
	textRenderer.BeginSemanticSceneUpdate()
	if !textRenderer.EndSemanticSceneUpdateUnchanged() {
		t.Fatal("proven no-op depended on the active presentation")
	}
}

func TestExtUiRenderer_RenderDeferralRequiresNegotiatedNativeSurface(t *testing.T) {
	for _, test := range []struct {
		name         string
		native       bool
		presentation string
	}{
		{name: "capability not negotiated"},
		{name: "text fallback", native: true, presentation: "text"},
	} {
		t.Run(test.name, func(t *testing.T) {
			var wire bytes.Buffer
			renderer := &ExtUiRenderer{
				send:                         &extUiMessageSender{w: &wire},
				NativeSemanticSurfaceEnabled: test.native,
			}
			initial := panelActivationFastPathScene(0, `Panels: C:\left`)
			if test.presentation != "" {
				initial["presentation"] = test.presentation
			}
			renderer.SetSemanticScene(initial)
			renderer.Flush()
			extUiDrainBufferedMessages(t, &wire)

			renderer.BeginSemanticSceneUpdate()
			renderer.QueuePanelActivation(1, `Panels: D:\right`)
			renderer.EndSemanticSceneUpdate()
			if _, err := extUiReadMessage(&wire); err != nil {
				t.Fatalf("direct activation was not sent: %v", err)
			}
			if renderer.ConsumeSemanticRenderPhaseDeferral(0) {
				t.Fatal("non-native surface deferred the cell render")
			}
			if !renderer.ConsumeSemanticSceneExportSuppression() {
				t.Fatal("non-native surface lost its narrower export suppression")
			}
		})
	}
}

func TestExtUiRenderer_DirectPanelCatalogCanFollowProjectedActivation(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{
		send:                         &extUiMessageSender{w: &wire},
		NativeSemanticSurfaceEnabled: true,
	}
	initial := panelActivationFastPathScene(0, `Panels: C:\left`)
	renderer.SetSemanticScene(initial)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)

	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	activation, err := extUiReadMessage(&wire)
	if err != nil || activation["type"] != "panel_activation" {
		t.Fatalf("direct activation was not sent: %#v, %v", activation, err)
	}
	if !renderer.deferSemanticRender {
		t.Fatal("native direct activation did not arm whole-render deferral")
	}
	if !renderer.panelActivationProjected {
		t.Fatal("test did not retain the projected activation state")
	}

	panels, ok := semantic.SemanticScenePanelMaps(renderer.lastScene)
	if !ok || len(panels) != 2 {
		t.Fatalf("projected scene has no panels: %#v", renderer.lastScene)
	}
	directPanel := semantic.SemanticShallowMapCopy(panels[1])
	directPanel["path"] = `D:\right\child`
	directPanel["title"] = `D:\right\child`
	directPanel["catalogRevision"] = int64(12)
	directPanel["metadataRevision"] = int64(12)
	directPanel["entries"] = []map[string]any{{
		"entryId": "shell-0:right:child", "name": "child",
	}}
	renderer.QueuePanelCatalogState(1, directPanel, `Panels: D:\right\child`, "")
	catalog, err := extUiReadMessage(&wire)
	deliveredPanel, ok := extUiDirectPanelCatalog(catalog, 1)
	if err != nil || !ok || deliveredPanel["path"] != `D:\right\child` {
		t.Fatalf("catalog after projected activation was not immediate: %#v, %v", catalog, err)
	}
	if renderer.ConsumeSemanticRenderPhaseDeferral(0) {
		t.Fatal("direct catalog skipped the render required to validate its projection")
	}

	authoritative := panelActivationFastPathScene(1, `Panels: D:\right\child`)
	var installPanel func(any)
	installPanel = func(value any) {
		switch typed := value.(type) {
		case map[string]any:
			if typed["kind"] == "filePanel" && typed["id"] == directPanel["id"] {
				for key, item := range directPanel {
					typed[key] = item
				}
				return
			}
			for _, nested := range typed {
				installPanel(nested)
			}
		case []map[string]any:
			for _, nested := range typed {
				installPanel(nested)
			}
		case []any:
			for _, nested := range typed {
				installPanel(nested)
			}
		}
	}
	installPanel(authoritative)
	firstDifference := semanticFirstDifferencePath(renderer.lastScene, authoritative, "$")
	renderer.SetSemanticScene(authoritative)
	renderer.Flush()
	if wire.Len() != 0 {
		t.Fatalf("authoritative scene retransmitted delivered activation/catalog (%d bytes; first difference %s)",
			wire.Len(), firstDifference)
	}
	if !semanticScenesEqual(renderer.lastScene, authoritative) || renderer.directPanelCatalog != nil {
		t.Fatal("renderer did not reconcile activation followed by direct catalog")
	}
}

func TestExtUiRenderer_DirectPanelActivationPublishesEachInputAndFallsBackWhenUnsafe(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}
	renderer.SetSemanticScene(panelActivationFastPathScene(0, `Panels: C:\left`))
	renderer.Flush()
	extUiDrainBufferedMessages(t, &buf)

	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	renderer.EndSemanticSceneUpdate()
	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(0, `Panels: C:\left`)
	renderer.EndSemanticSceneUpdate()
	if !renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("Tab pair did not suppress the redundant export")
	}
	renderer.Flush()
	for index, wantSide := range []int{1, 0} {
		message, err := extUiReadMessage(&buf)
		if err != nil {
			t.Fatalf("direct Tab patch %d was not sent: %v", index, err)
		}
		if message["type"] != "panel_activation" ||
			ExtUiInt(message, "activePanel") != wantSide {
			t.Fatalf("direct Tab patch %d = %#v, want side %d", index, message, wantSide)
		}
	}
	if buf.Len() != 0 {
		t.Fatalf("Tab pair emitted an unexpected trailing message (%d bytes)", buf.Len())
	}

	// An unrelated update in the same batch makes the queued projection
	// untrusted. The renderer must request a real export. Once that export has
	// proven the final state, the existing conservative diff may still choose a
	// compact wire message.
	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelActivation(1, `Panels: D:\right`)
	renderer.EndSemanticSceneUpdate()
	immediate, err := extUiReadMessage(&buf)
	if err != nil || immediate["type"] != "panel_activation" {
		t.Fatalf("unsafe-boundary activation was not published immediately: %#v, %v", immediate, err)
	}
	renderer.BeginSemanticSceneUpdate()
	renderer.EndSemanticSceneUpdate()
	if renderer.ConsumeSemanticSceneExportSuppression() {
		t.Fatal("unverified update did not cancel semantic export suppression")
	}
	renderer.SetSemanticScene(panelActivationFastPathScene(1, `Panels: D:\right`))
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("authoritative scene matching the direct patch was resent (%d bytes)", buf.Len())
	}
}

func TestExtUiRenderer_DirectPanelActivationRejectsUnsupportedShellLayouts(t *testing.T) {
	for _, test := range []struct {
		name  string
		key   string
		value any
	}{
		{name: "wide", key: "wide", value: true},
		{name: "left hidden", key: "showLeftPanel", value: false},
		{name: "right hidden", key: "showRightPanel", value: false},
	} {
		t.Run(test.name, func(t *testing.T) {
			renderer := &ExtUiRenderer{}
			renderer.lastScene = panelActivationFastPathScene(0, "Panels: left")
			renderer.lastScene["shell"].(map[string]any)[test.key] = test.value
			renderer.BeginSemanticSceneUpdate()
			renderer.QueuePanelActivation(1, "Panels: right")
			renderer.EndSemanticSceneUpdate()
			if renderer.ConsumeSemanticSceneExportSuppression() {
				t.Fatal("unsupported layout suppressed the semantic export")
			}
		})
	}
}

func TestExtUiRenderer_PanelCatalogUsesSmallAuthoritativePatch(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}

	scene := func(path string, revision int64, entryID string) map[string]any {
		left := map[string]any{
			"id": "left", "kind": "filePanel", "side": 0, "active": true,
			"path": path, "title": path, "catalogRevision": revision,
			"selectionRevision": revision, "cursorEntryId": entryID, "cursor": 0,
			"loading": false, "catalogProvisional": false,
			"metadataDeferred": true, "metadataRevision": revision,
			"entries": []map[string]any{{
				"index": 0, "entryId": entryID, "name": "..", "path": path + `\..`,
				"isDir": true, "isUp": true, "isImage": false, "selected": false,
			}},
			"sourceKind": "vfs", "sortModeName": "name", "sortReverse": false,
		}
		if revision > 10 {
			left["catalogDelta"] = map[string]any{
				"baseCatalogRevision": revision - 1, "oldTotalCount": 1,
				"ranges": []map[string]any{},
			}
		}
		right := map[string]any{
			"id": "right", "kind": "filePanel", "side": 1, "active": false,
			"path": `D:\large`, "title": `D:\large`, "catalogRevision": int64(44),
			"selectionRevision": int64(1), "cursorEntryId": "right:0", "cursor": 0,
			"loading": false, "catalogProvisional": false,
			"metadataDeferred": true, "metadataRevision": int64(44),
			"entries": []map[string]any{{
				"index": 0, "entryId": "right:0", "name": strings.Repeat("large-unchanged-entry", 8192),
				"path": `D:\large\huge`, "isDir": false, "isUp": false,
				"isImage": false, "selected": false,
			}},
			"sourceKind": "vfs", "sortModeName": "name", "sortReverse": false,
		}
		commandLine := map[string]any{
			"id": "cmd", "kind": "commandLine", "visible": true, "focused": false,
			"prompt": path + ">", "promptRuns": []map[string]any{{"text": path + ">"}},
			"text": "", "cursorPosition": 0, "selectionStart": 0, "selectionEnd": 0,
		}
		shell := map[string]any{
			"id": "shell", "kind": "shell", "title": "Panels: " + path,
			"activePanel": 0, "showPanels": true,
			"panels": []map[string]any{left, right}, "commandLine": commandLine,
		}
		legacyShell := map[string]any{
			"id": "shell", "kind": "panels", "title": "Panels: " + path,
			"activePanel": 0, "showPanels": true,
			"panels": []map[string]any{left, right}, "commandLine": commandLine,
		}
		workspaceTabs := map[string]any{
			"visible": true,
			"tabs": []map[string]any{
				{"index": 0, "active": true, "text": path},
				{"index": 1, "active": false, "text": "other workspace"},
			},
		}
		screen := map[string]any{
			"index": 0, "active": true, "title": path,
			"frames": []map[string]any{legacyShell},
		}
		return map[string]any{
			"type": "scene", "schema": "f4.extui", "version": 3,
			"width": 120, "height": 40, "activeScreen": 0,
			"workspaceTabs": workspaceTabs, "shell": shell,
			"frames":  []map[string]any{legacyShell},
			"screens": []map[string]any{screen},
			"legacy": map[string]any{
				"type": "scene", "activeScreen": 0, "workspaceTabs": workspaceTabs,
				"frames": []map[string]any{legacyShell}, "screens": []map[string]any{screen},
			},
		}
	}

	first := scene(`D:\Code\f4`, 10, "left:old")
	renderer.SetSemanticScene(first)
	renderer.Flush()
	fullWireBytes := buf.Len()
	extUiDrainBufferedMessages(t, &buf)

	second := scene(`D:\Code\f4\plugins`, 11, "left:new")
	renderer.SetSemanticScene(second)
	renderer.Flush()
	patchWireBytes := buf.Len()
	patchMessage, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("panel catalog patch was not sent: %v", err)
	}
	if patchMessage["type"] != "panel_catalog" || ExtUiInt(patchMessage, "side") != 0 ||
		ExtUiInt(patchMessage, "activePanel") != 0 {
		t.Fatalf("unexpected panel catalog envelope: %#v", patchMessage)
	}
	panel := patchMessage["panel"].(map[string]any)
	if _, present := panel["catalogDelta"]; !present {
		t.Fatal("catalog transaction dropped its reconciliation delta")
	}
	if panel["id"] != "left" || panel["path"] != `D:\Code\f4\plugins` ||
		ExtUiInt(panel, "catalogRevision") != 11 {
		t.Fatalf("patch did not carry the latest authoritative panel: %#v", panel)
	}
	if patchMessage["shellTitle"] != `Panels: D:\Code\f4\plugins` {
		t.Fatalf("path-derived shell title was not carried: %#v", patchMessage["shellTitle"])
	}
	if patchMessage["commandLine"].(map[string]any)["prompt"] != `D:\Code\f4\plugins>` {
		t.Fatalf("path-derived command prompt was not carried: %#v", patchMessage["commandLine"])
	}
	if patchMessage["workspaceTabs"].(map[string]any) == nil {
		t.Fatal("path-derived workspace title was not carried")
	}
	for _, forbidden := range []string{"shell", "legacy", "frames", "screens"} {
		if _, present := patchMessage[forbidden]; present {
			t.Fatalf("panel patch duplicated %s: %#v", forbidden, patchMessage)
		}
	}
	if patchWireBytes*20 >= fullWireBytes {
		t.Fatalf("panel patch is not materially smaller: patch=%d full=%d", patchWireBytes, fullWireBytes)
	}
	if buf.Len() != 0 {
		t.Fatalf("panel transition emitted an extra message (%d bytes)", buf.Len())
	}

	// Applying the patch advances the delivered logical scene. Equal redraws
	// disappear, and multiple transitions before Flush collapse to the newest.
	renderer.SetSemanticScene(second)
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("identical post-patch scene was sent again (%d bytes)", buf.Len())
	}
	third := scene(`D:\Code\f4`, 12, "left:third")
	fourth := scene(`D:\Code`, 13, "left:fourth")
	renderer.SetSemanticScene(third)
	renderer.SetSemanticScene(fourth)
	renderer.Flush()
	coalesced, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("coalesced panel patch was not sent: %v", err)
	}
	if coalesced["type"] != "panel_catalog" ||
		coalesced["panel"].(map[string]any)["path"] != `D:\Code` {
		t.Fatalf("panel patch did not coalesce to newest scene: %#v", coalesced)
	}
	fifth := scene(`D:\`, 14, "left:fifth")
	renderer.SetSemanticScene(fifth)
	renderer.SetSemanticScene(fourth)
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("reverted pending panel transition was sent (%d bytes)", buf.Len())
	}
}

func TestExtUiRenderer_PanelCatalogFallsBackForUnsafeCombinedChanges(t *testing.T) {
	baseScene := func() map[string]any {
		panel := func(id string, side int, path string, revision int64) map[string]any {
			return map[string]any{
				"id": id, "kind": "filePanel", "side": side, "active": side == 0,
				"path": path, "title": path, "catalogRevision": revision,
				"selectionRevision": revision, "cursorEntryId": id + ":0", "cursor": 0,
				"loading": false, "metadataDeferred": true, "metadataRevision": revision,
				"entries": []map[string]any{{
					"index": 0, "entryId": id + ":0", "name": "..", "path": path,
					"isDir": true, "isUp": true, "selected": false,
				}},
				"sourceKind": "vfs", "sortModeName": "name",
			}
		}
		return map[string]any{
			"type": "scene", "width": 100, "height": 30, "activeScreen": 0,
			"shell": map[string]any{
				"id": "shell", "kind": "shell", "title": "Panels",
				"activePanel": 0,
				"commandLine": map[string]any{
					"id": "cmd", "kind": "commandLine", "prompt": ">", "text": "",
				},
				"panels": []map[string]any{
					panel("left", 0, `D:\left`, 1), panel("right", 1, `D:\right`, 1),
				},
			},
		}
	}
	clone := func(source map[string]any) map[string]any {
		payload, err := msgpack.Marshal(source)
		if err != nil {
			t.Fatal(err)
		}
		var result map[string]any
		if err := msgpack.Unmarshal(payload, &result); err != nil {
			t.Fatal(err)
		}
		return result
	}

	tests := []struct {
		name   string
		mutate func(map[string]any)
	}{
		{
			name: "both panels",
			mutate: func(scene map[string]any) {
				panels := scene["shell"].(map[string]any)["panels"].([]any)
				panels[0].(map[string]any)["path"] = `D:\left\child`
				panels[0].(map[string]any)["catalogRevision"] = int8(2)
				panels[1].(map[string]any)["cursor"] = int8(1)
			},
		},
		{
			name: "sort mode",
			mutate: func(scene map[string]any) {
				panel := scene["shell"].(map[string]any)["panels"].([]any)[0].(map[string]any)
				panel["path"] = `D:\left\child`
				panel["catalogRevision"] = int8(2)
				panel["sortModeName"] = "size"
			},
		},
		{
			name: "dialog",
			mutate: func(scene map[string]any) {
				panel := scene["shell"].(map[string]any)["panels"].([]any)[0].(map[string]any)
				panel["path"] = `D:\left\child`
				panel["catalogRevision"] = int8(2)
				scene["dialogs"] = []map[string]any{{"id": "unexpected"}}
			},
		},
		{
			name: "command text",
			mutate: func(scene map[string]any) {
				panel := scene["shell"].(map[string]any)["panels"].([]any)[0].(map[string]any)
				panel["path"] = `D:\left\child`
				panel["catalogRevision"] = int8(2)
				scene["shell"].(map[string]any)["commandLine"].(map[string]any)["text"] = "dir"
			},
		},
	}

	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			var buf bytes.Buffer
			renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}
			base := baseScene()
			renderer.SetSemanticScene(base)
			renderer.Flush()
			extUiDrainBufferedMessages(t, &buf)
			changed := clone(base)
			tc.mutate(changed)
			renderer.SetSemanticScene(changed)
			renderer.Flush()
			messages := extUiDrainBufferedMessages(t, &buf)
			if extUiBufferedMessageOfType(messages, "scene") != nil {
				t.Fatalf("unsafe transition sent a whole scene: %#v", messages)
			}
			if extUiBufferedMessageOfType(messages, "panel_catalog") != nil ||
				extUiBufferedMessageOfType(messages, "scene_patch") != nil {
				t.Fatalf("unsafe transition used an optimistic patch: %#v", messages)
			}
			if extUiBufferedMessageOfType(messages, "panel_catalog_snapshot") == nil {
				t.Fatalf("unsafe transition omitted its authoritative panel stream: %#v", messages)
			}
		})
	}
}

func TestExtUiRenderer_DirectPanelCatalogPrecedesRenderAndReconcilesWithChrome(t *testing.T) {
	panel := func(path string, revision int64) map[string]any {
		return map[string]any{
			"id": "left", "kind": "filePanel", "side": 0, "active": true,
			"path": path, "title": path, "catalogRevision": revision,
			"selectionRevision": revision, "metadataDeferred": true,
			"metadataRevision": revision, "cursorEntryId": path + ":up", "cursor": 0,
			"loading": true, "catalogProvisional": false, "sourceKind": "os",
			"sortModeName": "name", "sortReverse": false,
			"entries": []map[string]any{{
				"index": 0, "entryId": path + ":up", "name": "..", "path": path,
				"isDir": true, "isUp": true, "isImage": false, "selected": false,
			}},
		}
	}
	base := map[string]any{
		"type": "scene", "schema": "app", "version": extui.SceneVersion,
		"activeScreen": 0,
		"shell": map[string]any{
			"id": "shell", "kind": "shell", "title": `Panels: D:\Code`,
			"activePanel": 0, "showPanels": true,
			"commandLine": map[string]any{"id": "cmd", "kind": "commandLine", "prompt": `D:\Code>`},
			"panels": []map[string]any{
				panel(`D:\Code`, 1),
				{
					"id": "right", "kind": "filePanel", "side": 1, "active": false,
					"path": `D:\right`, "catalogRevision": int64(1),
					"metadataDeferred": true, "metadataRevision": int64(1),
					"sourceKind": "os", "sortModeName": "name",
					"entries": []map[string]any{},
				},
			},
		},
	}
	changed := semantic.SemanticShallowMapCopy(base)
	changedShell := semantic.SemanticShallowMapCopy(base["shell"].(map[string]any))
	changed["shell"] = changedShell
	changedPanels := append([]map[string]any(nil),
		base["shell"].(map[string]any)["panels"].([]map[string]any)...)
	changedPanel := panel(`D:\Code\f4`, 2)
	changedPanels[0] = changedPanel
	changedShell["panels"] = changedPanels
	changedShell["title"] = `Panels: D:\Code\f4`
	changedCommandLine := semantic.SemanticShallowMapCopy(
		base["shell"].(map[string]any)["commandLine"].(map[string]any))
	changedCommandLine["prompt"] = `D:\Code\f4>`
	changedShell["commandLine"] = changedCommandLine

	var buf bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}
	renderer.SetSemanticScene(base)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &buf)

	renderer.QueuePanelCatalogState(0, changedPanel,
		`Panels: D:\Code\f4`, "trace:direct-catalog")
	immediate, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("direct catalog was not sent before render/Flush: %v", err)
	}
	immediatePanel, ok := extUiDirectPanelCatalog(immediate, 0)
	if !ok || immediatePanel["path"] != `D:\Code\f4` {
		t.Fatalf("unexpected direct catalog: %#v", immediate)
	}

	renderer.SetSemanticScene(changed)
	renderer.Flush()
	chrome, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatalf("post-render chrome reconciliation was not sent: %v", err)
	}
	if chrome["type"] != "command_line" ||
		chrome["commandLine"].(map[string]any)["prompt"] != `D:\Code\f4>` {
		t.Fatalf("unexpected chrome reconciliation: %#v", chrome)
	}
	if _, duplicated := chrome["panel"]; duplicated {
		t.Fatalf("chrome reconciliation retransmitted the catalog: %#v", chrome)
	}
	if !semanticScenesEqual(renderer.lastScene, changed) {
		t.Fatal("direct catalog reconciliation did not adopt the authoritative scene")
	}
	renderer.SetSemanticScene(changed)
	renderer.Flush()
	if buf.Len() != 0 {
		t.Fatalf("reconciled catalog was sent again (%d bytes)", buf.Len())
	}
}

func TestExtUiRenderer_DirectPanelCatalogCanUpdateInactiveSide(t *testing.T) {
	var wire bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &wire}}
	renderer.SetSemanticScene(panelActivationFastPathScene(0, `Panels: C:\left`))
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)

	panels, ok := semantic.SemanticScenePanelMaps(renderer.lastScene)
	if !ok || len(panels) != 2 {
		t.Fatal("initial scene has no panels")
	}
	inactive := semantic.SemanticShallowMapCopy(panels[1])
	inactive["path"] = `D:\right\complete`
	inactive["title"] = `D:\right\complete`
	inactive["catalogRevision"] = int64(12)
	inactive["metadataRevision"] = int64(12)
	inactive["entries"] = []map[string]any{{
		"entryId": "right:complete", "name": "complete.jpg",
	}}
	if !renderer.QueuePanelCatalogState(1, inactive, "", "") {
		t.Fatal("inactive catalog replacement was rejected")
	}
	message, err := extUiReadMessage(&wire)
	if err != nil {
		t.Fatalf("inactive catalog was not sent: %v", err)
	}
	delivered, ok := extUiDirectPanelCatalog(message, 1)
	if !ok || delivered["path"] != `D:\right\complete` {
		t.Fatalf("unexpected inactive catalog message: %#v", message)
	}
	if ExtUiInt(message, "activePanel") != 0 || delivered["active"] != false {
		t.Fatalf("inactive catalog changed focus: %#v", message)
	}
}

func TestExtUiRenderer_DirectPanelCatalogMismatchForcesAuthoritativeScene(t *testing.T) {
	basePanel := map[string]any{
		"id": "left", "kind": "filePanel", "side": 0, "active": true,
		"path": `D:\old`, "catalogRevision": int64(1), "metadataDeferred": true,
		"metadataRevision": int64(1), "sourceKind": "os", "sortModeName": "name",
		"entries": []map[string]any{},
	}
	base := map[string]any{
		"type": "scene", "schema": "app", "version": extui.SceneVersion,
		"shell": map[string]any{
			"id": "shell", "kind": "shell", "title": "Panels", "activePanel": 0,
			"panels": []map[string]any{basePanel, {
				"id": "right", "kind": "filePanel", "side": 1, "active": false,
				"path": `D:\right`, "catalogRevision": int64(1), "metadataDeferred": true,
				"metadataRevision": int64(1), "sourceKind": "os", "sortModeName": "name",
				"entries": []map[string]any{},
			}},
		},
	}
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}
	renderer.NativeSemanticSurfaceEnabled = true
	renderer.SetSemanticScene(base)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &buf)
	direct := semantic.SemanticShallowMapCopy(basePanel)
	direct["path"] = `D:\new`
	direct["catalogRevision"] = int64(2)
	renderer.QueuePanelCatalogState(0, direct, "Panels: new", "")
	_, _ = extUiReadMessage(&buf)
	if renderer.ConsumeSemanticRenderPhaseDeferral(0) {
		t.Fatal("direct catalog skipped its immediate authoritative proof")
	}
	// Exact scene/catalog bases allow consecutive completed directory results
	// to chain without waiting for a redundant full-scene proof.
	second := semantic.SemanticShallowMapCopy(direct)
	second["path"] = `D:\newer`
	second["catalogRevision"] = int64(3)
	renderer.BeginSemanticSceneUpdate()
	renderer.QueuePanelCatalogState(0, second, "Panels: newer", "")
	renderer.EndSemanticSceneUpdate()
	chained, err := extUiReadMessage(&buf)
	chainedPanel, ok := extUiDirectPanelCatalog(chained, 0)
	if err != nil || !ok || chainedPanel["path"] != `D:\newer` {
		t.Fatalf("exact chained catalog was not emitted: %#v, %v", chained, err)
	}
	if renderer.ConsumeSemanticRenderPhaseDeferral(0) {
		t.Fatal("chained catalog hid a later derived-state render")
	}

	changed := map[string]any{}
	for key, value := range base {
		changed[key] = value
	}
	changed["shell"] = semantic.SemanticShallowMapCopy(base["shell"].(map[string]any))
	changed["shell"].(map[string]any)["panels"] = []map[string]any{second, base["shell"].(map[string]any)["panels"].([]map[string]any)[1]}
	changed["dialogs"] = []map[string]any{{"id": "unexpected"}}
	renderer.SetSemanticScene(changed)
	renderer.Flush()
	corrections := extUiDrainBufferedMessages(t, &buf)
	if extUiBufferedMessageOfType(corrections, "scene") != nil {
		t.Fatalf("unsafe direct projection sent a whole scene: %#v", corrections)
	}
	if extUiBufferedMessageOfType(corrections, "dialogs_snapshot") == nil {
		t.Fatalf("unsafe direct projection omitted the changed dialog stream: %#v", corrections)
	}
}

func TestExtUiRenderer_DirectPanelCatalogRollbackForcesAuthoritativeScene(t *testing.T) {
	base := rollbackCatalogScene(`D:\Code\f4`, 10, 20, false, "old")
	projected := rollbackCatalogScene(`D:\Code\f4\plugins`, 11, 21, false, "new")
	projectedPanels, ok := semantic.SemanticScenePanelMaps(projected)
	if !ok || len(projectedPanels) != 2 {
		t.Fatalf("projected panel missing: %#v", projected["shell"])
	}

	var wire bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &wire}}
	renderer.SetSemanticScene(base)
	renderer.Flush()
	extUiDrainBufferedMessages(t, &wire)
	renderer.QueuePanelCatalogState(0, projectedPanels[0],
		`Panels: D:\Code\f4\plugins`, "")
	if direct, err := extUiReadMessage(&wire); err != nil {
		t.Fatalf("direct projection was not sent: %#v, %v", direct, err)
	} else if directPanel, ok := extUiDirectPanelCatalog(direct, 0); !ok || directPanel["path"] != `D:\Code\f4\plugins` {
		t.Fatalf("direct projection was not sent: %#v", direct)
	}

	// The authoritative UI mutation can still reject/roll back after the
	// optimistic catalog has crossed the wire. Re-exporting the old scene must
	// correct the client, not be mistaken for an equal/no-op scene.
	renderer.SetSemanticScene(base)
	renderer.Flush()
	corrections := extUiDrainBufferedMessages(t, &wire)
	if extUiBufferedMessageOfType(corrections, "scene") != nil {
		t.Fatalf("rolled-back projection sent a whole scene: %#v", corrections)
	}
	if extUiBufferedMessageOfType(corrections, "panel_catalog_snapshot") == nil {
		t.Fatalf("rolled-back projection omitted the authoritative panel stream: %#v", corrections)
	}
	if !semanticScenesEqual(renderer.lastScene, base) {
		t.Fatal("rollback correction did not retain the authoritative base scene")
	}
}

func TestExtUiRenderer_FlushSendsSemanticStateBeforeCellFrame(t *testing.T) {
	var buf bytes.Buffer
	renderer := &ExtUiRenderer{send: &extUiMessageSender{w: &buf}}
	scene := func(path string, revision int64) map[string]any {
		return map[string]any{
			"type": "scene",
			"shell": map[string]any{
				"id": "shell", "kind": "shell", "activePanel": 0,
				"panels": []map[string]any{
					{
						"id": "left", "kind": "filePanel", "side": 0, "active": true,
						"path": path, "catalogRevision": revision, "metadataDeferred": true,
						"metadataRevision": revision,
						"entries":          []map[string]any{{"entryId": path, "name": "..", "isDir": true}},
					},
					{
						"id": "right", "kind": "filePanel", "side": 1, "active": false,
						"path": `D:\right`, "catalogRevision": int64(1), "metadataDeferred": true,
						"metadataRevision": int64(1),
						"entries":          []map[string]any{{"entryId": "right", "name": "right"}},
					},
				},
			},
		}
	}
	queueFrame := func() {
		renderer.pendingFrame = map[string]any{
			"type": "frame", "width": 1, "height": 1, "full": true,
			"cells": [][3]uint64{{0, 'x', 0}},
		}
	}

	queueFrame()
	renderer.SetSemanticScene(scene(`D:\left`, 1))
	renderer.Flush()
	initialMessages := extUiDrainBufferedMessages(t, &buf)
	if len(initialMessages) < 2 ||
		initialMessages[len(initialMessages)-1]["type"] != "frame" {
		t.Fatalf("initial stream/frame order = %#v", initialMessages)
	}
	for _, message := range initialMessages[:len(initialMessages)-1] {
		if message["type"] == "frame" || message["type"] == "cursor" {
			t.Fatalf("cell protocol preceded semantic bootstrap: %#v", initialMessages)
		}
	}

	queueFrame()
	renderer.SetSemanticScene(scene(`D:\left\child`, 2))
	renderer.Flush()
	first, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatal(err)
	}
	second, err := extUiReadMessage(&buf)
	if err != nil {
		t.Fatal(err)
	}
	if first["type"] != "panel_catalog" || second["type"] != "frame" {
		t.Fatalf("panel patch/frame order = %v, %v", first["type"], second["type"])
	}
}

func TestExtUiRenderer_SuppressesHiddenNativeCellFrameAndRestoresFallback(t *testing.T) {
	var wire bytes.Buffer
	renderer := NewExtUiRenderer(nil, &extUiMessageSender{w: &wire})
	renderer.NativeSemanticSurfaceEnabled = true
	nativeScene := map[string]any{
		"type": "scene", "schema": "app", "presentation": "full",
		"shell": map[string]any{
			"id": "shell", "kind": "shell", "mode": "panels",
			"activePanel": 0, "showPanels": true,
		},
	}
	cells := []vtui.CharInfo{{Char: 'x', Attributes: 7}}

	renderer.SetSemanticScene(nativeScene)
	renderer.SetCursor(0, 0, true, vtui.CursorShapeBlock)
	renderer.Render(cells, nil, 1, 1, true)
	renderer.Flush()
	initialMessages := extUiDrainBufferedMessages(t, &wire)
	if extUiBufferedMessageOfType(initialMessages, "shell_snapshot") == nil {
		t.Fatalf("native shell stream was not sent: %#v", initialMessages)
	}
	if extUiBufferedMessageOfType(initialMessages, "frame") != nil ||
		extUiBufferedMessageOfType(initialMessages, "cursor") != nil {
		t.Fatalf("hidden native grid crossed the wire: %#v", initialMessages)
	}
	if wire.Len() != 0 {
		t.Fatalf("hidden native grid emitted %d extra bytes", wire.Len())
	}
	if renderer.pendingFrame != nil || !renderer.cursorDirty {
		t.Fatalf("suppressed state lost fallback snapshot: frame=%#v cursorDirty=%v",
			renderer.pendingFrame, renderer.cursorDirty)
	}

	textScene := map[string]any{
		"type": "scene", "schema": "app", "presentation": "text",
		"shell": nativeScene["shell"],
	}
	renderer.SetSemanticScene(textScene)
	// Do not reveal the fallback scene until its authoritative cell snapshot is
	// ready. The Qt decoder applies protocol messages independently, so sending
	// the scene here could expose the retained pre-suppression texture.
	renderer.Flush()
	if wire.Len() != 0 {
		t.Fatalf("fallback scene crossed the wire before its frame: %d bytes", wire.Len())
	}
	if !renderer.fallbackRevealPending || renderer.pendingScene == nil {
		t.Fatalf("fallback reveal was not retained: pending=%v scene=%#v",
			renderer.fallbackRevealPending, renderer.pendingScene)
	}
	// Even an unchanged screen buffer must become a full frame when the hidden
	// fallback grid is revealed for the first time.
	renderer.Render(cells, cells, 1, 1, false)
	renderer.Flush()
	fallbackMessages := extUiDrainBufferedMessages(t, &wire)
	if len(fallbackMessages) < 3 ||
		fallbackMessages[0]["type"] != "frame" ||
		fallbackMessages[1]["type"] != "cursor" {
		t.Fatalf("fallback did not publish cells before semantic reveal: %#v", fallbackMessages)
	}
	if fallbackMessages[0]["full"] != true {
		t.Fatalf("restored fallback frame is not full: %#v", fallbackMessages[0])
	}
	if extUiBufferedMessageOfType(fallbackMessages[2:], "chrome_snapshot") == nil {
		t.Fatalf("fallback reveal omitted the changed chrome stream: %#v", fallbackMessages)
	}
	if extUiBufferedMessageOfType(fallbackMessages[2:], "scene") != nil {
		t.Fatalf("fallback reveal sent a whole scene: %#v", fallbackMessages)
	}
	if wire.Len() != 0 {
		t.Fatalf("unexpected fallback messages: %d bytes", wire.Len())
	}
	if renderer.fallbackRevealPending || renderer.pendingScene != nil {
		t.Fatalf("fallback reveal remained pending: pending=%v scene=%#v",
			renderer.fallbackRevealPending, renderer.pendingScene)
	}
}

func TestExtUiRenderer_IncrementalTextPresentationRevealIsAtomic(t *testing.T) {
	var wire bytes.Buffer
	renderer := NewExtUiRenderer(nil, &extUiMessageSender{w: &wire})
	renderer.NativeSemanticSurfaceEnabled = true
	nativeScene := map[string]any{
		"type": "scene", "schema": extui.Schema,
		"version": extui.SceneVersion, "presentation": "gui",
		"width": 1, "height": 1, "activeScreen": 0,
		"shell": map[string]any{
			"id": "shell", "kind": "shell", "mode": "panels",
			"activePanel": 0, "showPanels": true,
		},
	}
	cells := []vtui.CharInfo{{Char: 'x', Attributes: 7}}

	renderer.SetSemanticScene(nativeScene)
	renderer.Render(cells, nil, 1, 1, true)
	renderer.Flush()
	initialMessages := extUiDrainBufferedMessages(t, &wire)
	if extUiBufferedMessageOfType(initialMessages, "shell_snapshot") == nil {
		t.Fatalf("initial native shell stream was not sent: %#v", initialMessages)
	}

	patch := extui.ScenePatch{
		BaseRevision: renderer.sceneRevision,
		Revision:     renderer.sceneRevision + 1,
		Root: &extui.MapPatch{Set: map[string]any{
			"presentation": "text",
		}},
	}
	// Reproduce the state established by SetSemanticSceneIncremental after it
	// applies the logical patch and arms the compatibility-grid reveal.
	renderer.mu.Lock()
	renderer.sceneRevision = patch.Revision
	renderer.pendingScenePatch = patch.ToMap()
	renderer.lastScene = semantic.SemanticSceneStructuralMapCopy(renderer.lastScene)
	semantic.ApplyAppScenePatchToSnapshot(renderer.lastScene, patch)
	renderer.lastCompactScene = semantic.CompactAppSemanticScene(renderer.lastScene)
	renderer.setNativeCellFrameSuppression(renderer.lastScene)
	renderer.mu.Unlock()

	if !renderer.fallbackRevealPending || renderer.pendingScenePatch == nil {
		t.Fatalf("incremental fallback was not armed: pending=%v patch=%#v",
			renderer.fallbackRevealPending, renderer.pendingScenePatch)
	}
	// The retained native grid may be unchanged, but its first visible frame
	// must still be complete and precede the presentation patch atomically.
	renderer.Render(cells, cells, 1, 1, false)
	renderer.Flush()
	for index, want := range []string{"frame", "cursor", "scene_patch"} {
		message, readErr := extUiReadMessage(&wire)
		if readErr != nil || message["type"] != want {
			t.Fatalf("incremental fallback message %d = %#v, %v; want %q",
				index, message, readErr, want)
		}
		if want == "frame" && message["full"] != true {
			t.Fatalf("incremental fallback frame is not full: %#v", message)
		}
		if want == "scene_patch" {
			root, _ := message["root"].(map[string]any)
			set, _ := root["set"].(map[string]any)
			if set["presentation"] != "text" {
				t.Fatalf("incremental fallback patch = %#v", message)
			}
		}
	}
	if wire.Len() != 0 {
		t.Fatalf("unexpected incremental fallback messages: %d bytes", wire.Len())
	}
	if renderer.fallbackRevealPending || renderer.pendingScenePatch != nil {
		t.Fatalf("incremental fallback remained pending: pending=%v patch=%#v",
			renderer.fallbackRevealPending, renderer.pendingScenePatch)
	}
}

func TestSemanticSceneOwnsNativeSurfaceKeepsFallbackProtocols(t *testing.T) {
	tests := []struct {
		name  string
		scene map[string]any
		want  bool
	}{
		{name: "native panels", want: true, scene: map[string]any{
			"schema": "app", "shell": map[string]any{"kind": "shell"},
		}},
		{name: "native terminal", want: true, scene: map[string]any{
			"schema": "app", "shell": map[string]any{"kind": "shell", "terminalActive": true},
		}},
		{name: "native document", want: true, scene: map[string]any{
			"schema": "app", "surface": map[string]any{"kind": "viewer"},
		}},
		{name: "dialog-only workspace", want: true, scene: map[string]any{
			"schema": "app", "dialogs": []map[string]any{{"kind": "dialog"}},
		}},
		{name: "dialog-only text presentation", scene: map[string]any{
			"schema": "app", "presentation": "text",
			"dialogs": []map[string]any{{"kind": "dialog"}},
		}},
		{name: "dialog-only fallback widget", scene: map[string]any{
			"schema": "app", "dialogs": []map[string]any{{
				"kind": "dialog", "children": []map[string]any{{"kind": "fallbackWidget"}},
			}},
		}},
		{name: "empty native scene", scene: map[string]any{"schema": "app"}},
		{name: "text presentation", scene: map[string]any{
			"schema": "app", "presentation": "text", "shell": map[string]any{"kind": "shell"},
		}},
		{name: "declared fallback", scene: map[string]any{
			"schema": "app", "shell": map[string]any{"kind": "shell", "fallback": true},
		}},
		{name: "nested fallback widget", scene: map[string]any{
			"schema": "app", "surface": map[string]any{
				"kind": "viewer", "children": []map[string]any{{"kind": "fallbackWidget"}},
			},
		}},
		{name: "legacy producer", scene: map[string]any{
			"type": "scene", "frames": []map[string]any{{"kind": "panels"}},
		}},
	}
	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			if got := semanticSceneOwnsNativeSurface(tc.scene); got != tc.want {
				t.Fatalf("semanticSceneOwnsNativeSurface() = %v, want %v", got, tc.want)
			}
		})
	}
}

func TestExtUiRenderer_CellFramesRemainWithoutNegotiatedNativeCapability(t *testing.T) {
	var wire bytes.Buffer
	renderer := NewExtUiRenderer(nil, &extUiMessageSender{w: &wire})
	renderer.SetSemanticScene(map[string]any{
		"type": "scene", "schema": "app",
		"shell": map[string]any{"kind": "shell", "mode": "panels"},
	})
	renderer.Render([]vtui.CharInfo{{Char: 'x'}}, nil, 1, 1, true)
	renderer.Flush()
	messages := extUiDrainBufferedMessages(t, &wire)
	if len(messages) < 3 || messages[len(messages)-2]["type"] != "frame" ||
		messages[len(messages)-1]["type"] != "cursor" {
		t.Fatalf("cell protocols did not follow semantic bootstrap: %#v", messages)
	}
	if extUiBufferedMessageOfType(messages, "shell_snapshot") == nil {
		t.Fatalf("semantic shell stream was not sent: %#v", messages)
	}
}

func TestExtUiRenderer_DeduplicatesWindowTitles(t *testing.T) {
	var wire bytes.Buffer
	renderer := NewExtUiRenderer(nil, &extUiMessageSender{w: &wire})
	renderer.SetWindowTitle("f4")
	renderer.SetWindowTitle("f4")
	message, err := extUiReadMessage(&wire)
	if err != nil || message["type"] != "title" || message["title"] != "f4" {
		t.Fatalf("title message = %#v, %v", message, err)
	}
	if wire.Len() != 0 {
		t.Fatalf("duplicate title emitted %d extra bytes", wire.Len())
	}
}

func TestExtUiMessageSender_RevisionsAreIndependentPerSemanticStream(t *testing.T) {
	var wire bytes.Buffer
	sender := &extUiMessageSender{w: &wire}
	messages := []map[string]any{
		{"type": "command_line", "commandLine": map[string]any{"text": "a"}},
		{"type": "panel_catalog", "side": 0, "panel": map[string]any{"id": "left"}},
		{"type": "command_line", "commandLine": map[string]any{"text": "ab"}},
	}
	for _, message := range messages {
		if err := sender.Send(message); err != nil {
			t.Fatal(err)
		}
	}
	wantStreams := []string{"command-line", "panel/0", "command-line"}
	wantRevisions := []int{1, 1, 2}
	for index := range wantStreams {
		envelope, err := extUiReadWireMessage(&wire)
		if err != nil {
			t.Fatal(err)
		}
		if envelope["type"] != extui.EnvelopeType ||
			ExtUiInt(envelope, "sequence") != index+1 ||
			extUiString(envelope, "streamId") != wantStreams[index] ||
			ExtUiInt(envelope, "revision") != wantRevisions[index] {
			t.Fatalf("envelope %d = %#v", index, envelope)
		}
	}
}

func TestExtUiScenePatchSplitsCanonicalStreamsBeforeSerialization(t *testing.T) {
	patch := extui.ScenePatch{
		BaseRevision: 10,
		Revision:     11,
		Root: &extui.MapPatch{Set: extui.M{
			"menus":         []map[string]any{{"id": "menu"}},
			"workspaceTabs": map[string]any{"active": 2},
		}},
		Shell: &extui.ShellPatch{
			MapPatch: extui.MapPatch{Set: extui.M{
				"title":       "Panels",
				"commandLine": map[string]any{"text": "dir"},
			}},
			Panels: []extui.PanelPatch{
				{Op: "state", Side: 0, State: extui.M{"cursor": 1}},
				{Op: "state", Side: 1, State: extui.M{"cursor": 2}},
			},
		},
		Surface: &extui.SurfacePatch{
			SurfaceID: "editor-1",
			MapPatch:  extui.MapPatch{Set: extui.M{"cursorLine": 3}},
		},
	}.ToMap()
	dispatches := extUiSemanticDispatches(patch)
	want := []string{
		"panel/0", "panel/1", "menus", "workspaces",
		"document/editor-1",
	}
	if len(dispatches) != len(want) {
		t.Fatalf("dispatch count = %d, want %d: %#v",
			len(dispatches), len(want), dispatches)
	}
	for index, dispatch := range dispatches {
		if dispatch.streamID != want[index] {
			t.Fatalf("dispatch %d stream = %q, want %q",
				index, dispatch.streamID, want[index])
		}
		if dispatch.streamID == "transaction" {
			t.Fatal("scene patch retained transaction stream")
		}
		if strings.HasPrefix(dispatch.streamID, "panel/") {
			if _, containsRoot := dispatch.payload["root"]; containsRoot {
				t.Fatalf("panel dispatch contains root state: %#v", dispatch.payload)
			}
		}
	}
}

func TestExtUiPanelTerminalToggleKeepsPromptInShellPatch(t *testing.T) {
	patch := extui.ScenePatch{
		BaseRevision: 4,
		Revision:     5,
		Shell: &extui.ShellPatch{MapPatch: extui.MapPatch{Set: extui.M{
			"terminalActive": true,
			"commandLine":    extui.M{"visible": true},
		}}},
	}.ToMap()
	dispatches := extUiSemanticDispatches(patch)
	if len(dispatches) != 1 || dispatches[0].streamID != "shell" {
		t.Fatalf("terminal and prompt must publish together: %#v", dispatches)
	}
	shell := dispatches[0].payload["shell"].(map[string]any)
	if !extUiMapPatchContainsKey(shell, "terminalActive") ||
		!extUiMapPatchContainsKey(shell, "commandLine") {
		t.Fatalf("incomplete shell transition: %#v", shell)
	}
}

func TestExtUiScenePatchKeepsDialogsOnDialogStreamAlongsideMenus(t *testing.T) {
	patch := extui.ScenePatch{
		BaseRevision: 4,
		Revision:     5,
		Root: &extui.MapPatch{Set: extui.M{
			"menus":   []map[string]any{{"id": "options"}},
			"dialogs": []map[string]any{{"id": "panel-settings"}},
		}},
	}.ToMap()

	dispatches := extUiSemanticDispatches(patch)
	if len(dispatches) != 2 {
		t.Fatalf("dispatch count = %d, want 2: %#v", len(dispatches), dispatches)
	}
	if dispatches[0].streamID != "dialogs" || dispatches[1].streamID != "menus" {
		t.Fatalf("dispatch streams = %q, %q, want dialogs, menus",
			dispatches[0].streamID, dispatches[1].streamID)
	}

	dialogRoot := dispatches[0].payload["root"].(map[string]any)
	dialogSet := dialogRoot["set"].(map[string]any)
	if _, ok := dialogSet["menus"]; ok {
		t.Fatal("dialog stream carried menu state")
	}
	menuRoot := dispatches[1].payload["root"].(map[string]any)
	menuSet := menuRoot["set"].(map[string]any)
	if _, ok := menuSet["dialogs"]; ok {
		t.Fatal("menu stream carried dialog state")
	}
}

func TestExtUiInitialSceneSplitsCanonicalSnapshotsBeforeSerialization(t *testing.T) {
	scene := map[string]any{
		"type": "scene", "schema": "app", "version": 4,
		"width": 120, "height": 40,
		"workspaceTabs": map[string]any{"tabs": []any{}},
		"menuBar":       map[string]any{"items": []map[string]any{{"text": "Files"}}},
		"menus":         []map[string]any{{"id": "menu-secret"}},
		"shell": map[string]any{
			"id": "shell", "activePanel": 0,
			"commandLine": map[string]any{"id": "command-line", "text": ""},
			"panels": []map[string]any{
				{"id": "left", "side": 0, "entries": []map[string]any{{"name": "left-only"}}},
				{"id": "right", "side": 1, "entries": []map[string]any{{"name": "right-only"}}},
			},
		},
	}
	dispatches := extUiSemanticDispatches(scene)
	if len(dispatches) < 6 {
		t.Fatalf("bootstrap dispatch count = %d: %#v", len(dispatches), dispatches)
	}
	if dispatches[len(dispatches)-1].streamID != "shell" {
		t.Fatalf("last bootstrap stream = %q, want shell", dispatches[len(dispatches)-1].streamID)
	}
	for _, dispatch := range dispatches {
		if dispatch.kind != extui.KindSnapshot ||
			!strings.HasSuffix(extUiString(dispatch.payload, "type"), "_snapshot") {
			t.Fatalf("non-snapshot bootstrap dispatch: %#v", dispatch)
		}
		encoded, err := msgpack.Marshal(dispatch.payload)
		if err != nil {
			t.Fatal(err)
		}
		switch dispatch.streamID {
		case "panel/0":
			if bytes.Contains(encoded, []byte("right-only")) || bytes.Contains(encoded, []byte("menu-secret")) {
				t.Fatal("left panel snapshot serialized unrelated state")
			}
		case "panel/1":
			if bytes.Contains(encoded, []byte("left-only")) || bytes.Contains(encoded, []byte("menu-secret")) {
				t.Fatal("right panel snapshot serialized unrelated state")
			}
		case "menus":
			if bytes.Contains(encoded, []byte("left-only")) || bytes.Contains(encoded, []byte("right-only")) {
				t.Fatal("menus snapshot serialized panel catalogs")
			}
		case "shell":
			if bytes.Contains(encoded, []byte("left-only")) || bytes.Contains(encoded, []byte("right-only")) {
				t.Fatal("shell snapshot serialized panel rows")
			}
		}
	}
}

func TestExtUiHost_StreamSnapshotRequestDoesNotSerializeOtherPanel(t *testing.T) {
	var wire bytes.Buffer
	sender := &extUiMessageSender{w: &wire}
	renderer := NewExtUiRenderer(nil, sender)
	renderer.lastScene = map[string]any{
		"type": "scene", "schema": "app", "version": 4,
		"shell": map[string]any{
			"activePanel": 1,
			"panels": []map[string]any{
				{"id": "left", "side": 0, "entries": []map[string]any{{"name": "left-secret"}}},
				{"id": "right", "side": 1, "entries": []map[string]any{{"name": "right-visible"}}},
			},
		},
		"menus": []map[string]any{{"id": "unrelated-menu"}},
	}
	host := &ExtUiHost{send: sender, renderer: renderer}
	host.handleMessage(map[string]any{
		"type": "stream_snapshot_request", "streamId": "panel/1",
	})
	encoded := append([]byte(nil), wire.Bytes()...)
	envelope, err := extUiReadWireMessage(&wire)
	if err != nil {
		t.Fatal(err)
	}
	if extUiString(envelope, "streamId") != "panel/1" ||
		extUiString(envelope, "kind") != extui.KindSnapshot {
		t.Fatalf("unexpected snapshot envelope: %#v", envelope)
	}
	payload, ok := envelope["payload"].(map[string]any)
	if !ok || payload["type"] != "panel_catalog_snapshot" {
		t.Fatalf("unexpected snapshot payload: %#v", envelope["payload"])
	}
	state := payload["state"].(map[string]any)
	panel := state["panel"].(map[string]any)
	if extUiString(panel, "id") != "right" {
		t.Fatalf("snapshot panel = %#v", panel)
	}
	if bytes.Contains(encoded, []byte("left-secret")) ||
		bytes.Contains(encoded, []byte("unrelated-menu")) {
		t.Fatal("panel-local snapshot serialized unrelated scene state")
	}
}

func TestExtUiChangedSceneSnapshotMessagesAreStrictlyStreamLocal(t *testing.T) {
	panel := func(id, marker string, side int) map[string]any {
		return map[string]any{
			"id": id, "side": side, "catalogRevision": int64(7),
			"entries": []map[string]any{{
				"entryId": id + ":entry", "name": marker,
			}},
		}
	}
	previous := map[string]any{
		"type": "scene", "schema": "app", "version": 4,
		"shell": map[string]any{
			"activePanel": 0,
			"panels": []map[string]any{
				panel("left", "left-secret", 0),
				panel("right", "right-secret", 1),
			},
		},
		"menus":   []map[string]any{{"id": "menu", "text": "old-menu"}},
		"dialogs": []map[string]any{},
	}
	current := semantic.SemanticSceneStructuralMapCopy(previous)
	current["dialogs"] = []map[string]any{{
		"id": "dialog", "title": "changed-dialog",
	}}

	messages := extUiChangedSceneSnapshotMessages(previous, current)
	if len(messages) != 1 || extUiString(messages[0], "streamId") != "dialogs" {
		t.Fatalf("dialog-only diff routed to %#v", messages)
	}
	encoded, err := msgpack.Marshal(messages[0]["payload"])
	if err != nil {
		t.Fatal(err)
	}
	for _, forbidden := range []string{"left-secret", "right-secret", "old-menu"} {
		if bytes.Contains(encoded, []byte(forbidden)) {
			t.Fatalf("dialog snapshot serialized unrelated %q", forbidden)
		}
	}

	current = semantic.SemanticSceneStructuralMapCopy(previous)
	currentShell := semantic.SemanticShallowMapCopy(
		previous["shell"].(map[string]any))
	currentPanels := append([]map[string]any(nil),
		previous["shell"].(map[string]any)["panels"].([]map[string]any)...)
	currentPanels[0] = panel("left", "new-left-only", 0)
	currentShell["panels"] = currentPanels
	current["shell"] = currentShell
	messages = extUiChangedSceneSnapshotMessages(previous, current)
	if len(messages) != 1 || extUiString(messages[0], "streamId") != "panel/0" {
		t.Fatalf("row-only panel diff routed to %#v", messages)
	}
	encoded, err = msgpack.Marshal(messages[0]["payload"])
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Contains(encoded, []byte("new-left-only")) ||
		bytes.Contains(encoded, []byte("right-secret")) ||
		bytes.Contains(encoded, []byte("old-menu")) {
		t.Fatalf("panel snapshot crossed stream boundaries: %q", encoded)
	}
}

func TestLiveSelectionStatusDispatchIsSmallAndPanelOnly(t *testing.T) {
	patch := extui.ScenePatch{BaseRevision: 10, Revision: 11,
		Shell: &extui.ShellPatch{Panels: []extui.PanelPatch{
			{Op: "state_update", Side: 0, PanelID: "left", CatalogRevision: 42,
				State: extui.M{"selectedCount": 2, "selectedFiles": 2, "selectedSize": 1234}},
			{Op: "selection_delta", Side: 0, PanelID: "left", CatalogRevision: 42,
				BaseSelection: 5, SelectionRevision: 6,
				SelectionChanges: []extui.M{{"entryId": "entry-1", "index": 1, "selected": true}}},
		}},
	}
	dispatches := extUiSemanticDispatches(patch.ToMap())
	if len(dispatches) != 2 {
		t.Fatalf("unexpected dispatches: %#v", dispatches)
	}
	total := 0
	for _, dispatch := range dispatches {
		if dispatch.streamID != "panel/0" {
			t.Fatalf("selection escaped its panel stream: %#v", dispatch)
		}
		payload := dispatch.payload
		if payload["type"] != "scene_patch" {
			t.Fatalf("full scene sent: %#v", payload)
		}
		encoded, err := json.Marshal(payload)
		if err != nil {
			t.Fatal(err)
		}
		total += len(encoded)
		if bytes.Contains(encoded, []byte(`"entries"`)) || bytes.Contains(encoded, []byte(`"root"`)) {
			t.Fatalf("unexpectedly broad selection payload: %s", encoded)
		}
	}
	if total > 1024 {
		t.Fatalf("oversized selection payload: %d", total)
	}
	t.Logf("selection + status payloads: %d bytes", total)
}
