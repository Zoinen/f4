package netbrowse

import (
	"context"
	"net/netip"
	"os/exec"
	"strings"
	"sync"
	"time"
)

// macOS can obtain a Windows computer name for a local IP even when it
// has neither a reverse DNS record nor a Bonjour service.
func computerNames(hosts []string) map[string]string {
	ctx, cancel := context.WithTimeout(context.Background(), time.Second)
	defer cancel()
	labels := make(map[string]string)
	var mu sync.Mutex
	var workers sync.WaitGroup
	slots := make(chan struct{}, 4)
	for _, host := range hosts {
		ip, err := netip.ParseAddr(host)
		if err != nil || !ip.Is4() || !ip.IsPrivate() {
			continue
		}
		select {
		case slots <- struct{}{}:
		case <-ctx.Done():
			workers.Wait()
			return labels
		}
		workers.Go(func() {
			defer func() { <-slots }()
			cmd := exec.CommandContext(ctx, "/usr/bin/smbutil", "status", ip.String())
			cmd.Env = []string{"LC_ALL=C"}
			out, err := cmd.Output()
			if err != nil {
				return
			}
			for line := range strings.SplitSeq(string(out), "\n") {
				if value, ok := strings.CutPrefix(strings.TrimSpace(line), "Server:"); ok {
					name := strings.TrimSpace(value)
					if validHostName(name) && name != host {
						mu.Lock()
						labels[host] = name
						mu.Unlock()
					}
					return
				}
			}
		})
	}
	workers.Wait()
	return labels
}
