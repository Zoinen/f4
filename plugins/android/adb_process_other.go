//go:build !windows

package androidfs

import (
	"context"
	"os"
	"os/exec"
	"strconv"
	"strings"
)

func configureADBCommand(command *exec.Cmd) {}

func runningADBServers(ctx context.Context) []adbEndpoint {
	output, _ := exec.CommandContext(ctx, "ps", "-ww", "-U", strconv.Itoa(os.Getuid()), "-o", "ucomm=,args=").Output()
	var commands []string
	for _, line := range strings.Split(string(output), "\n") {
		fields := strings.Fields(line)
		if len(fields) > 1 && (fields[0] == "adb" || strings.HasSuffix(fields[0], "/adb")) {
			commands = append(commands, strings.TrimSpace(strings.TrimPrefix(strings.TrimSpace(line), fields[0])))
		}
	}
	return processEndpoints(strings.Join(commands, "\n"))
}
