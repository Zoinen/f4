package settings

import (
	"context"
	"image"
	_ "image/gif"
	_ "image/png"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/settingstest"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestFileMenuSettingsRussianCatalog(t *testing.T) {
	settingstest.RussianCatalog(t, (fileMenuSettingsProvider{}).Catalog())
}

func TestFileMenuPreviewStopsAtSelectedRule(t *testing.T) {
	model := filemenu.DefaultPolicy()
	model.Rules = append(model.Rules, filemenu.Rule{ID: "png", Name: "PNG", Kind: "files", Mask: "*.png", Enabled: true})
	entries := []filemenu.Entry{{Key: "properties", Label: "Properties"}, {Key: "file", Label: "File action"}, {Key: "folder", Label: "Folder action"}, {Key: "png", Label: "PNG action"}}
	for i, owner := range []string{"common", "files", "folders", "png"} {
		model.Observe(entries[i:i+1], owner)
	}
	label := "PNG properties"
	model.Patch("png", "properties").Label = &label
	for _, tc := range []struct {
		selected  string
		directory bool
		want      string
	}{
		{"common", false, "Properties"},
		{"files", false, "Properties,File action"},
		{"folders", true, "Properties,Folder action"},
		{"png", false, "PNG properties,File action,PNG action"},
	} {
		t.Run(tc.selected, func(t *testing.T) {
			p := &fileMenuPage{model: model, selected: tc.selected, entries: entries, objects: []filemenu.Object{{Name: "sample.png", Directory: tc.directory}}, rules: vtui.NewTable(0, 0, 20, 10, nil), tree: vtui.NewTable(21, 0, 50, 10, nil)}
			p.rebuild()
			var labels []string
			for _, row := range p.rows {
				labels = append(labels, row.entry.Label)
			}
			if got := strings.Join(labels, ","); got != tc.want {
				t.Fatalf("preview = %q, want %q", got, tc.want)
			}
		})
	}
}

func fileMenuTestProfile(t *testing.T) string {
	t.Helper()
	old := config.GetF4ConfigDir()
	dir := t.TempDir()
	config.CachedF4ConfigDir = dir
	t.Cleanup(func() { config.CachedF4ConfigDir = old })
	return dir
}
func awaitFileMenuUI(t *testing.T, condition func() bool) {
	t.Helper()
	deadline := time.NewTimer(4 * time.Second)
	defer deadline.Stop()
	for !condition() {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline.C:
			t.Fatal("timed out waiting for context menu preview")
		}
	}
}

func TestFileMenuPageRealSamplesDraftAndPalette(t *testing.T) {
	dir := fileMenuTestProfile(t)
	// The settings tests share vtui's singleton; restore the visible frames
	// through a fresh initialization and stop the preview before teardown.
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(150, 45)
	vtui.FrameManager.Init(scr)
	oldInspect := panel.FileMenuInspector
	t.Cleanup(func() { panel.FileMenuInspector = oldInspect })
	var requests atomic.Int32
	panel.FileMenuInspector = func(ctx context.Context, r filemenu.Request) filemenu.Result {
		requests.Add(1)
		if r.Operation == "shell-close" {
			return filemenu.Result{Outcome: filemenu.Cancelled}
		}
		if len(r.Paths) != 1 {
			t.Error("missing actual sample")
		}
		if _, err := os.Stat(r.Paths[0]); err != nil {
			t.Error(err)
		}
		if r.Operation == "applications" {
			return filemenu.Result{Outcome: filemenu.Selected}
		}
		if r.Operation != "shell-entries" {
			t.Errorf("preview requested action: %s", r.Operation)
		}
		return filemenu.Result{Outcome: filemenu.Selected, MenuID: 1, Entries: []filemenu.Entry{{Key: "windows:verb:properties", ID: "1", Label: "Properties"}, {Key: "windows:verb:open", ID: "2", Label: "Open"}}}
	}
	provider := fileMenuSettingsProvider{}
	draft, err := provider.Begin(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	c := newSettingsCenter([]*settingsSession{{provider: provider, catalog: provider.Catalog(), draft: draft}})
	t.Cleanup(func() { c.OnResult(-1) })
	c.ResizeConsole(150, 45)
	c.SetPosition(0, 0, 149, 44)
	c.selectCategory("file-context-menu")
	p := c.fileMenuPage
	awaitFileMenuUI(t, func() bool { return p.baseLoaded })
	if len(p.rows) == 0 {
		t.Fatal("empty real-menu preview")
	}
	c.SetFocusedItem(c.page)
	p.SetFocusedItem(p.rules)
	c.ProcessKey(&vtinput.InputEvent{KeyDown: true, VirtualKeyCode: vtinput.VK_TAB})
	if c.GetFocusedItem() != c.page || p.GetFocusedItem() != p.tree {
		t.Fatal("Tab did not reach the menu tree inside the editor")
	}
	if _, err := os.Stat(filepath.Join(dir, "settings", "file_context_menu.json")); !os.IsNotExist(err) {
		t.Fatal("preview wrote applied settings")
	}
	before := requests.Load()
	palette := append([]uint64(nil), vtui.Palette...)
	t.Cleanup(func() { copy(vtui.Palette, palette) })
	for _, attr := range []uint64{0x27, 0x4e} {
		vtui.Palette[vtui.ColDialogSelectedButton] = attr
		p.SetFocusedItem(p.tree)
		p.SetFocus(true)
		p.tree.SetFocus(true)
		p.Show(scr)
		x := p.tree.X1 + 5
		y := p.tree.Y1 + p.tree.MarginTop
		if got := scr.GetCell(x, y).Attributes; got != attr {
			t.Fatalf("selected live palette: %x, want %x at %d,%d", got, attr, x, y)
		}
	}
	if requests.Load() != before {
		t.Fatal("repainting re-enumerated OS menu")
	}
	r, ok := p.selectedRow()
	if !ok {
		t.Fatal("no selected menu row")
	}
	owner := r.entry.Owner
	p.toggleItem()
	patch := p.model.Patch(owner, r.entry.Key)
	if patch.Visible == nil || *patch.Visible {
		t.Fatal("inherited edit did not reach source rule")
	}
	result := draft.Commit(context.Background())
	if len(result.Errors) > 0 {
		t.Fatal(result.Errors)
	}
	draft.Accept(result)
	saved, err := filemenu.ReadPolicy(filemenu.PolicyPath())
	if err != nil || !saved.Initialized {
		t.Fatalf("Apply failed: %+v %v", saved, err)
	}
	if !strings.Contains(draft.Values[fileMenuPolicyField], "\"Initialized\":true") {
		t.Fatal("Apply did not establish new draft baseline")
	}
}

func TestFileMenuSampleImagesAndUserSampleReadOnly(t *testing.T) {
	p := &fileMenuPage{samples: map[string]string{}, model: filemenu.DefaultPolicy(), selected: "image"}
	p.model.Rules = append(p.model.Rules, filemenu.Rule{ID: "image", Name: "Image", Kind: "files", Mask: "*.png", Enabled: true})
	t.Cleanup(p.close)
	for _, mask := range []string{"*.png", "*.gif"} {
		p.rule().Mask = mask
		path, err := p.defaultSample()
		if err != nil {
			t.Fatal(err)
		}
		f, err := os.Open(path)
		if err != nil {
			t.Fatal(err)
		}
		_, _, err = image.Decode(f)
		f.Close()
		if err != nil {
			t.Fatalf("invalid preview %s: %v", mask, err)
		}
	}
	user := filepath.Join(t.TempDir(), "user.png")
	original := []byte("must remain unchanged")
	if err := os.WriteFile(user, original, 0600); err != nil {
		t.Fatal(err)
	}
	p.samples[p.selected] = user
	if path, err := p.defaultSample(); err != nil || path != user {
		t.Fatal("did not use selected sample")
	}
	data, _ := os.ReadFile(user)
	if string(data) != string(original) {
		t.Fatal("preview changed user sample")
	}
}

func TestFileMenuProviderCancelAndConcurrentEdit(t *testing.T) {
	fileMenuTestProfile(t)
	provider := fileMenuSettingsProvider{}
	draft, err := provider.Begin(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	p := filemenu.DefaultPolicy()
	p.Rules = append(p.Rules, filemenu.Rule{ID: "png", Name: "PNG", Kind: "files", Mask: "*.png", Enabled: true})
	draft.Values[fileMenuPolicyField] = fileMenuPolicyValue(p)
	draft.Close()
	if _, err := os.Stat(filemenu.PolicyPath()); !os.IsNotExist(err) {
		t.Fatal("Cancel persisted rule edits")
	}
	draft, err = provider.Begin(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	defer draft.Close()
	draft.Values[fileMenuPolicyField] = fileMenuPolicyValue(p)
	other := filemenu.DefaultPolicy()
	other.Initialized = true
	if err := other.Save(filemenu.PolicyPath()); err != nil {
		t.Fatal(err)
	}
	if len(draft.Validate()) == 0 {
		t.Fatal("concurrent settings change would be overwritten")
	}
}

func TestFileMenuTreeDisabledAndScrollbarLivePalette(t *testing.T) {
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(60, 20)
	table := vtui.NewTable(1, 1, 50, 10, []vtui.TableColumn{{Title: "Action"}})
	settingsDialogTable(table)
	table.SetFocus(true)
	var rows []vtui.TableRow
	for i := 0; i < 50; i++ {
		rows = append(rows, fileMenuRow{label: "Disabled action", entry: filemenu.Entry{Disabled: true}})
	}
	table.SetRows(rows)
	palette := append([]uint64(nil), vtui.Palette...)
	t.Cleanup(func() { copy(vtui.Palette, palette) })
	for _, attr := range []uint64{0x2e, 0x4f} {
		vtui.Palette[vtui.ColDialogSelectedButton] = attr
		vtui.Palette[vtui.ColDialogBox] = attr
		table.Show(scr)
		if got := scr.GetCell(table.X1+2, table.Y1+table.MarginTop).Attributes; got != vtui.DimColor(attr) {
			t.Fatalf("disabled selection used stale palette: %x", got)
		}
		if got := scr.GetCell(table.ScrollBar.X1, table.ScrollBar.Y1).Attributes; got != attr {
			t.Fatalf("scrollbar used stale palette: %x, want %x", got, attr)
		}
	}
}

func TestFileMenuPreviewDiscardsStaleResults(t *testing.T) {
	fileMenuTestProfile(t)
	scr := vtui.NewSilentScreenBuf()
	scr.AllocBuf(120, 40)
	vtui.FrameManager.Init(scr)
	provider := fileMenuSettingsProvider{}
	draft, err := provider.Begin(context.Background())
	if err != nil {
		t.Fatal(err)
	}
	c := newSettingsCenter([]*settingsSession{{provider: provider, catalog: provider.Catalog(), draft: draft}})
	p := newFileMenuPage(c, c.sessions[0])
	p.baseLoaded = true
	old := panel.FileMenuInspector
	started, release := make(chan struct{}), make(chan struct{})
	var requests atomic.Int32
	panel.FileMenuInspector = func(ctx context.Context, r filemenu.Request) filemenu.Result {
		// Native shell entries appear at the root. The fallback menu
		// requests applications and puts them under Open With.
		if r.Operation != "shell-entries" && r.Operation != "applications" {
			return filemenu.Result{Outcome: filemenu.Selected}
		}
		label := "Current"
		if requests.Add(1) == 1 {
			close(started)
			// Simulate a provider that finishes even after cancellation.
			select {
			case <-release:
			case <-t.Context().Done():
				return filemenu.Result{Outcome: filemenu.Cancelled}
			}
			label = "Stale"
		}
		return filemenu.Result{Outcome: filemenu.Selected, Entries: []filemenu.Entry{{Key: "test", Label: label}}}
	}
	t.Cleanup(func() { p.close(); p.workers.Wait(); panel.FileMenuInspector = old; c.OnResult(-1) })
	p.refresh()
	select {
	case <-started:
	case <-time.After(4 * time.Second):
		t.Fatal("first context menu preview never reached the inspector")
	}
	p.refresh()
	// Force the older result to arrive last so it cannot pass by luck.
	awaitFileMenuUI(t, func() bool { return len(p.entries) != 0 })
	close(release)
	p.workers.Wait()
	drained := false
	vtui.FrameManager.PostTask(func() { drained = true })
	awaitFileMenuUI(t, func() bool { return drained })
	entries := p.entries
	for _, entry := range p.entries {
		if entry.ID == "open-with" {
			entries = entry.Children
			break
		}
	}
	if len(entries) != 1 || entries[0].Key != "test" || entries[0].Label != "Current" {
		t.Fatalf("stale preview replaced current result: %+v", entries)
	}
}
