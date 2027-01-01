package panel

import (
	"context"
	"os/exec"
	"strings"
	"sync"
	"time"

	"github.com/unxed/vtui"
)

const promptGitCacheTTL = 5 * time.Second

type promptGitCacheEntry struct {
	branch string
	until  time.Time
}

var promptGitCache = struct {
	sync.Mutex
	entries map[string]promptGitCacheEntry
}{entries: make(map[string]promptGitCacheEntry)}

func (pf *PanelsFrame) promptGitBranch(path string) string {
	if vtui.ActiveBackend() == "qt" && vtui.FrameManager != nil {
		return pf.cachedPromptGitBranch(path, vtui.FrameManager.PostTaskWithRedrawDecision)
	}
	return pf.cachedPromptGitBranch(path, nil)
}

// Even a negative lookup starts a process. Keep at most one outstanding
// lookup per panels frame and never block Qt's catalog on it.
func (pf *PanelsFrame) cachedPromptGitBranch(path string, post func(func() bool)) string {
	promptGitCache.Lock()
	cached := promptGitCache.entries[path]
	promptGitCache.Unlock()
	if time.Now().Before(cached.until) {
		return cached.branch
	}
	if post == nil {
		return refreshPromptGitBranch(path)
	}
	busy := pf.gitPromptPending != ""
	pf.gitPromptPending = path
	if busy {
		return cached.branch
	}
	go func() {
		branch := refreshPromptGitBranch(path)
		post(func() bool {
			requested := pf.gitPromptPending
			pf.gitPromptPending = ""
			if pf.Closed || pf.CmdLine == nil {
				return false
			}
			active, ok := pf.Active().(*FileSystemPanel)
			if !ok {
				return false
			}
			current := active.PersistentPath()
			if current != path {
				if current == requested {
					pf.cachedPromptGitBranch(current, post)
				}
				return false
			}
			if branch == cached.branch {
				return false
			}
			pf.CmdLine.SetRichPrompt(pf.BuildPrompt())
			return true
		})
	}()
	return cached.branch
}

func refreshPromptGitBranch(path string) string {
	ctx, cancel := context.WithTimeout(context.Background(), 250*time.Millisecond)
	defer cancel()
	output, err := exec.CommandContext(ctx, "git", "-C", path, "branch", "--show-current").Output()
	branch := ""
	if err == nil {
		branch = strings.TrimSpace(string(output))
	}

	promptGitCache.Lock()
	now := time.Now()
	for cachedPath, cached := range promptGitCache.entries {
		if !now.Before(cached.until) {
			delete(promptGitCache.entries, cachedPath)
		}
	}
	promptGitCache.entries[path] = promptGitCacheEntry{branch: branch, until: now.Add(promptGitCacheTTL)}
	promptGitCache.Unlock()
	return branch
}
