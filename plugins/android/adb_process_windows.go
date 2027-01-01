package androidfs

import (
	"context"
	"os/exec"
	"syscall"

	"golang.org/x/sys/windows"
)

func configureADBCommand(command *exec.Cmd) {
	command.SysProcAttr = &syscall.SysProcAttr{
		HideWindow:    true,
		CreationFlags: windows.CREATE_NO_WINDOW,
	}
}

func runningADBServers(ctx context.Context) []adbEndpoint {
	cmd := exec.CommandContext(ctx, "powershell.exe", "-NoProfile", "-NonInteractive", "-Command", `(Get-CimInstance Win32_Process -Filter "Name='adb.exe'").CommandLine`)
	configureADBCommand(cmd)
	output, _ := cmd.Output()
	return processEndpoints(string(output))
}
