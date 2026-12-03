package editor

import (
	"context"
	"os"
	"path/filepath"
	"testing"

	"github.com/unxed/f4/internal/piecetable"
	"github.com/unxed/f4/internal/terminal"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestAutoDetectAfterOpeningUTF8AsANSI(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	const original = "плейлист"
	dir := t.TempDir()
	path := filepath.Join(dir, "speech.txt")
	if err := os.WriteFile(path, []byte(original), 0600); err != nil {
		t.Fatal(err)
	}
	fs := vfs.NewOSVFS(dir)
	decoded, err := vfs.DecodeBytes([]byte(original), 1252)
	if err != nil {
		t.Fatal(err)
	}
	ev := NewEditorView(piecetable.New(decoded), fs, path)
	defer ev.Close()
	ev.Codepage = 1252
	ev.File, err = fs.Open(context.Background(), path)
	if err != nil {
		t.Fatal(err)
	}
	ev.ReloadWithAutoDetect()
	if ev.Codepage != 65001 || ev.GetText() != original || ev.Modified {
		t.Fatalf("codepage=%d text=%q modified=%v", ev.Codepage, ev.GetText(), ev.Modified)
	}
}

func TestEditorView_PastePreservesUnicodeAcrossCodepages(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	source := NewEditorView(piecetable.New([]byte("Привет")), nil, "")
	source.Codepage = 11111 // ANSI
	source.CursorPos = len([]byte("Привет"))
	source.SelActive = true
	source.SelAnchorOffset = 0
	source.CopySelection()
	terminal.WaitForAsyncClipboard()
	defer source.Close()

	target := NewEditorView(piecetable.New(nil), nil, "")
	target.Codepage = 22222 // OEM
	target.PasteText(vtui.GetClipboard())
	defer target.Close()

	if got := target.GetText(); got != "Привет" {
		t.Fatalf("pasted text = %q, want %q", got, "Привет")
	}
}

func TestEditorView_CodepageSwitchCycleUsesOriginalBytes(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	const want = "Привет, мир — UTF-8"
	ev := NewEditorView(piecetable.New([]byte(want)), nil, "")
	defer ev.Close()
	ev.Codepage = 65001

	// Each switch must reinterpret the original stream. The old
	// implementation re-encoded the already reinterpreted text and could not
	// get back to the original after UTF-8 -> ANSI -> OEM -> UTF-8.
	ev.ReloadWithCodepage(11111)
	ev.ReloadWithCodepage(22222)
	ev.ReloadWithCodepage(65001)

	if got := ev.GetText(); got != want {
		t.Fatalf("cycled text = %q, want %q", got, want)
	}
}
