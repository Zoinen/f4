//go:build windows

package app

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/terminal"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

// startLocalConPTY brings up a panel.PanelsFrame on a real ConPTY and waits until
// cmd.exe has printed its first prompt. Starting a command before that races
// the prompt-driven completion guard: the startup prompt may be delivered
// after the command has armed ignoreNextPrompt. That ordering is covered by
// the state-machine tests; the integration tests here focus on completion.
//
// The caller closes the frame with `defer pf.Close()`, not t.Cleanup: the
// shell is `cd`ed into t.TempDir() by the test, and cleanups run in reverse
// order, so a Close registered before TempDir would run after the RemoveAll
// and leave cmd.exe holding the directory it is asked to delete.
// waitForLocalConPTYPrompt waits until a local shell other than previous is
// published and has printed its first prompt.
func drainFrameTasks() {
	for {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		default:
			return
		}
	}
}

func startLocalConPTY(t *testing.T) *panel.PanelsFrame {
	t.Helper()
	if !terminal.ConPTYAvailable() {
		t.Skip("ConPTY unavailable")
	}

	oldSpawn := panel.SpawnLocalShellPTY
	oldConfig := config.App
	t.Cleanup(func() {
		panel.SpawnLocalShellPTY = oldSpawn
		config.App = oldConfig
	})
	panel.SpawnLocalShellPTY = true
	config.App.ConsoleMode = "own"
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	// Init keeps the task queue, and tasks other tests left in it would run
	// below, on this frame. TestQueuedTrashUsesActionBoundaryPathSnapshot and
	// TestPanelsFrame_AIHotkeyCanBeUnbound leave one each, and with both
	// before it the startup prompt never arrived (main cfd559df0,
	// -shuffle=1792292986636179300, windows/amd64 and windows/arm64).
	drainFrameTasks()

	pf := panel.NewPanelsFrame()
	pf.ResizeConsole(80, 25)
	waitForLocalConPTYPrompt(t, pf, nil)
	return pf
}

// localConPTYStartTimeout is how long cmd.exe gets to start in a ConPTY and
// print its first prompt. Five seconds was not enough on the windows/arm64
// runner with the rest of the package's tests running beside it (main
// 60ee6e81a, 14-10-2026: "startup prompt did not arrive" at 5.03s, with no
// change near the terminal). The wait ends as soon as the prompt is there,
// so a long limit costs nothing when the shell is quick.
const localConPTYStartTimeout = 30 * time.Second

func waitForLocalConPTYPrompt(t *testing.T, pf *panel.PanelsFrame, previous terminal.PtyBackend) {
	t.Helper()
	deadline := time.Now().Add(localConPTYStartTimeout)
	for pf.GetActivePTY() == nil || pf.GetActivePTY() == previous {
		drainFrameTasks()
		if time.Now().After(deadline) {
			t.Fatal("local ConPTY did not start")
		}
		time.Sleep(10 * time.Millisecond)
	}
	promptDeadline := time.Now().Add(localConPTYStartTimeout)
	for !pf.ShellPromptReady {
		drainFrameTasks()
		if time.Now().After(promptDeadline) {
			// The prompt settles only once cmd.exe has no console child; say
			// which ones it has, so a red run shows what held it.
			if inspector, ok := pf.GetActivePTY().(interface {
				ChildProcesses() []terminal.ChildProcess
			}); ok {
				t.Logf("children of the shell at the deadline: %+v", inspector.ChildProcesses())
			}
			t.Fatal("local ConPTY startup prompt did not arrive")
		}
		time.Sleep(10 * time.Millisecond)
	}
}

func TestActionExecuteBatchDoesNotReturnPanelsEarly(t *testing.T) {
	pf := startLocalConPTY(t)
	defer pf.Close()

	dir := t.TempDir()
	finished := filepath.Join(dir, "finished.marker")
	script := filepath.Join(dir, "f4-batch-probe.cmd")
	// ECHO stays on deliberately: with it cmd prints the prompt (and the
	// prompt mark f4 injects) in front of every batch line, which is what
	// made the panels return while the batch was still running (#409).
	// timeout spawns no child process, so the child check cannot help.
	content := "echo started>started.marker\r\ntimeout /t 3 /nobreak >nul\r\necho finished>finished.marker\r\ntimeout /t 2 /nobreak >nul\r\n"
	if err := os.WriteFile(script, []byte(content), 0644); err != nil {
		t.Fatal(err)
	}

	ActionExecute(pf, vfs.NewOSVFS(dir), dir, filepath.Base(script), script)
	start := time.Now()
	for pf.ShowPanels {
		drainFrameTasks()
		if time.Since(start) > 5*time.Second {
			t.Fatal("ActionExecute did not hide panels")
		}
		time.Sleep(10 * time.Millisecond)
	}
	panelsReturned := time.Duration(0)
	completionDeadline := time.Now().Add(15 * time.Second)
	for time.Now().Before(completionDeadline) {
		drainFrameTasks()
		if pf.ShowPanels {
			panelsReturned = time.Since(start)
			break
		}
		time.Sleep(10 * time.Millisecond)
	}
	if panelsReturned == 0 {
		if _, err := os.Stat(finished); err == nil {
			t.Fatal("batch finished but panels did not return")
		}
		t.Fatal("panels did not return after batch completion")
	}
	if _, err := os.Stat(finished); err != nil {
		t.Fatalf("panels returned after %v before batch finished: %v", panelsReturned, err)
	}
	t.Logf("panels returned after batch completion in %v", panelsReturned)
}

func TestActionExecuteBatchExitRestartsShell(t *testing.T) {
	pf := startLocalConPTY(t)
	defer pf.Close()
	oldPTY := pf.GetActivePTY()

	dir := t.TempDir()
	after := filepath.Join(dir, "after.marker")
	script := filepath.Join(dir, "f4-batch-exit.cmd")
	content := "echo started>started.marker\r\nexit\r\necho after>after.marker\r\n"
	if err := os.WriteFile(script, []byte(content), 0644); err != nil {
		t.Fatal(err)
	}

	ActionExecute(pf, vfs.NewOSVFS(dir), dir, filepath.Base(script), script)
	start := time.Now()
	for pf.ShowPanels {
		drainFrameTasks()
		if time.Since(start) > 5*time.Second {
			t.Fatal("ActionExecute did not hide panels")
		}
		time.Sleep(10 * time.Millisecond)
	}
	deadline := time.Now().Add(15 * time.Second)
	for !pf.ShowPanels {
		drainFrameTasks()
		if time.Now().After(deadline) {
			t.Fatalf("panels did not return after the batch exited the shell (executing=%v)", pf.Executing)
		}
		time.Sleep(10 * time.Millisecond)
	}
	if pf.Executing {
		t.Fatal("execution still marked running after the shell exited")
	}
	if _, err := os.Stat(after); err == nil {
		t.Fatal("the line after exit ran: exit did not end the shell, the test proves nothing")
	}

	waitForLocalConPTYPrompt(t, pf, oldPTY)
	if pf.GetActivePTY() == oldPTY {
		t.Fatal("the dead shell was not replaced")
	}
	if pf.IsPtyBusy() {
		t.Fatal("the fresh shell reports busy at its prompt")
	}
	t.Logf("panels returned and the shell was replaced in %v", time.Since(start))
}

func TestLocalConPTYResizePreservesCompletedOutput(t *testing.T) {
	pf := startLocalConPTY(t)
	defer pf.Close()

	cwd, err := os.Getwd()
	if err != nil {
		t.Fatal(err)
	}
	// Keep cmd's directory prefix and each test command on one physical row.
	width := 2*len(cwd) + 100
	pf.ResizeConsole(width, 25)

	run := func(command, finalLine string) {
		t.Helper()
		pf.SetCommandLineFocus(true)
		pf.CmdLine.Edit.SetText(command)
		pf.ProcessKey(&vtinput.InputEvent{
			Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN,
		})
		deadline := time.Now().Add(8 * time.Second)
		for {
			drainFrameTasks()
			if !pf.Executing && strings.Contains(string(pf.TermView.GetAllLogBytes()), "\n"+finalLine+"\n") {
				return
			}
			if time.Now().After(deadline) {
				t.Fatalf("command %q did not finish with %q", command, finalLine)
			}
			time.Sleep(10 * time.Millisecond)
		}
	}

	const lines = 120
	run("for /L %i in (1,1,120) do @echo F4_RESIZE_%i_END", "F4_RESIZE_120_END")
	before := string(pf.TermView.GetAllLogBytes())
	wantLines := map[string]int{}
	for i := 1; i <= lines; i++ {
		line := fmt.Sprintf("\nF4_RESIZE_%d_END\n", i)
		if count := strings.Count(before, line); count > 0 {
			wantLines[line] = count
		}
	}
	if len(wantLines) <= 24 {
		t.Fatalf("fixture did not fill scrollback: got %d output lines", len(wantLines))
	}
	t.Logf("checking %d retained output lines", len(wantLines))
	checkHistory := func(stage string) {
		t.Helper()
		log := string(pf.TermView.GetAllLogBytes())
		for line, want := range wantLines {
			if count := strings.Count(log, line); count != want {
				t.Fatalf("%s: found %d copies of %q, want %d", stage, count, strings.TrimSpace(line), want)
			}
		}
	}
	for _, size := range [][2]int{{width + 12, 150}, {width + 12, 18}, {width, 38}, {width, 25}} {
		pf.ResizeConsole(size[0], size[1])
		checkHistory(fmt.Sprintf("immediately after resize to %dx%d", size[0], size[1]))
		probe := fmt.Sprintf("F4_AFTER_%d_%d", size[0], size[1])
		run("echo "+probe, probe)
		checkHistory(fmt.Sprintf("after ConPTY output at %dx%d", size[0], size[1]))
	}
}

func TestLocalConPTYHistoryKeepsStartupBeforeCommands(t *testing.T) {
	for _, inherit := range []bool{false, true} {
		name := "fresh-history"
		if inherit {
			name = "inherited-history"
		}
		t.Run(name, func(t *testing.T) { checkLocalConPTYWorkspaceHistory(t, inherit) })
	}
}

func checkLocalConPTYWorkspaceHistory(t *testing.T, inherit bool) {
	t.Helper()
	pf := startLocalConPTY(t)
	defer pf.Close()
	run := func(frame *panel.PanelsFrame, output string) {
		t.Helper()
		frame.SetCommandLineFocus(true)
		frame.CmdLine.Edit.SetText("echo " + output)
		frame.ProcessKey(&vtinput.InputEvent{
			Type: vtinput.KeyEventType, KeyDown: true, VirtualKeyCode: vtinput.VK_RETURN,
		})
		deadline := time.Now().Add(8 * time.Second)
		for {
			drainFrameTasks()
			if !frame.Executing && strings.Contains(string(frame.TermView.GetAllLogBytes()), "\n"+output+"\n") {
				return
			}
			if time.Now().After(deadline) {
				t.Fatalf("command did not finish: executing=%v log=%q", frame.Executing, frame.TermView.GetAllLogBytes())
			}
			time.Sleep(10 * time.Millisecond)
		}
	}
	run(pf, "F4_FIRST_OUTPUT")
	pf.ResizeConsole(100, 45)
	run(pf, "F4_SECOND_OUTPUT")
	text := string(pf.TermView.GetAllLogBytes())
	if strings.LastIndex(text, "Microsoft Windows") > strings.Index(text, "F4_FIRST_OUTPUT") {
		t.Fatalf("startup banner appeared after a command: %q", text)
	}
	config.App.InheritTerminalHistory = inherit
	clone := pf.Clone()
	defer clone.Close()
	waitForLocalConPTYPrompt(t, clone, nil)
	if clone.GetActivePTY() == pf.GetActivePTY() {
		t.Fatal("new workspace shares the source shell")
	}
	for _, output := range []string{"\nF4_FIRST_OUTPUT\n", "\nF4_SECOND_OUTPUT\n"} {
		want := 0
		if inherit {
			want = 1
		}
		if text := string(clone.TermView.GetAllLogBytes()); strings.Count(text, output) != want {
			t.Fatalf("history inheritance=%v: wanted %d copies of %q, got %q", inherit, want, output, text)
		}
	}
	run(clone, "F4_CLONED_OUTPUT")
	text = string(clone.TermView.GetAllLogBytes())
	if strings.Count(text, "\nF4_CLONED_OUTPUT\n") != 1 {
		t.Fatalf("new workspace lost or duplicated its command output: %q", text)
	}
	run(pf, "F4_SOURCE_LATER_OUTPUT")
	if got := string(clone.TermView.GetAllLogBytes()); got != text {
		t.Fatalf("source shell output changed the new workspace history: %q", got)
	}
	sourceText := string(pf.TermView.GetAllLogBytes())
	for _, output := range []string{"\nF4_FIRST_OUTPUT\n", "\nF4_SECOND_OUTPUT\n", "\nF4_SOURCE_LATER_OUTPUT\n"} {
		if strings.Count(sourceText, output) != 1 {
			t.Fatalf("source workspace lost or duplicated command output %q: %q", output, sourceText)
		}
	}
	if strings.Contains(sourceText, "F4_CLONED_OUTPUT") {
		t.Fatalf("new shell output leaked into the source workspace: %q", sourceText)
	}
	if strings.LastIndex(text, "Microsoft Windows") > strings.LastIndex(text, "F4_CLONED_OUTPUT") {
		t.Fatalf("new shell banner appeared after its command: %q", text)
	}
	clone.TermView.SetVisible(true)
	clone.TermView.SetFocus(true)
	model := clone.TermView.SemanticModelWithBottomOverlay(nil, 1)
	if model.CursorVisible {
		t.Fatal("idle shell cursor is visible beside the separate command input")
	}
	prompt := strings.TrimSpace(clone.TermView.PromptSnapshot().Text)
	for _, row := range model.WindowRows {
		var line strings.Builder
		for _, run := range row.Runs {
			line.WriteString(run.Text)
		}
		if prompt != "" && strings.TrimSpace(line.String()) == prompt {
			t.Fatalf("standalone shell prompt leaked into native history: %q", line.String())
		}
	}
}
