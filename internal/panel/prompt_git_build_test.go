package panel

import (
	"os/exec"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestBuiltInPromptShowsGitBranch(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())

	repo := t.TempDir()
	if output, err := exec.Command("git", "-C", repo, "init", "--quiet").CombinedOutput(); err != nil {
		t.Fatalf("git init: %v: %s", err, output)
	}
	if output, err := exec.Command("git", "-C", repo, "symbolic-ref", "HEAD", "refs/heads/feature/prompt").CombinedOutput(); err != nil {
		t.Fatalf("set test branch: %v: %s", err, output)
	}

	oldUsePromptFormat := config.App.UsePromptFormat
	config.App.UsePromptFormat = false
	t.Cleanup(func() { config.App.UsePromptFormat = oldUsePromptFormat })

	pf := NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(120, 25)
	pf.Panels[0].(*FileSystemPanel).Vfs = vfs.NewOSVFS(repo)
	pf.ActiveIdx = 0

	var prompt strings.Builder
	for _, cell := range pf.BuildPrompt() {
		if cell.Char != vtui.WideCharFiller {
			prompt.WriteRune(testutil.Rune(cell.Char))
		}
	}
	if got := prompt.String(); !strings.Contains(got, "{feature/prompt}") {
		t.Fatalf("built-in prompt = %q, want Git branch in braces", got)
	}
}

func TestBuiltInPromptOmitsGitBranchOutsideWorktree(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	oldUsePromptFormat := config.App.UsePromptFormat
	config.App.UsePromptFormat = false
	t.Cleanup(func() { config.App.UsePromptFormat = oldUsePromptFormat })

	pf := NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(120, 25)
	pf.Panels[0].(*FileSystemPanel).Vfs = vfs.NewOSVFS(t.TempDir())
	pf.ActiveIdx = 0

	var prompt strings.Builder
	for _, cell := range pf.BuildPrompt() {
		if cell.Char != vtui.WideCharFiller {
			prompt.WriteRune(testutil.Rune(cell.Char))
		}
	}
	if got := prompt.String(); strings.Contains(got, "{") || strings.Contains(got, "}") {
		t.Fatalf("built-in prompt outside Git worktree = %q, want no branch label", got)
	}
}

func TestPromptGitLookupCoalescesObsoleteDirectories(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	pf := NewPanelsFrame()
	defer pf.Close()
	pf.ResizeConsole(120, 25)
	pf.ActiveIdx = 0
	active := pf.Panels[0].(*FileSystemPanel)
	old, current := t.TempDir(), t.TempDir()
	if output, err := exec.Command("git", "-C", current, "init", "-b", "nav", "--quiet").CombinedOutput(); err != nil {
		t.Fatalf("git init: %v: %s", err, output)
	}
	jobs := make(chan func() bool, 3)
	post := func(job func() bool) { jobs <- job }
	finish := func() bool {
		t.Helper()
		select {
		case job := <-jobs:
			return job()
		case <-time.After(3 * time.Second):
			t.Fatal("Git lookup never posted its result")
			return false
		}
	}
	active.Vfs = vfs.NewOSVFS(old)
	pf.cachedPromptGitBranch(old, post)
	active.Vfs = vfs.NewOSVFS(current)
	for range 3 {
		if got := pf.cachedPromptGitBranch(current, post); got != "" {
			t.Fatalf("cold prompt blocked on Git and returned %q", got)
		}
	}
	if finish() {
		t.Fatal("obsolete folder changed the prompt")
	}
	if !finish() || pf.gitPromptPending != "" || pf.cachedPromptGitBranch(current, post) != "nav" {
		t.Fatal("latest branch was not published and cached")
	}
}
