package settings

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"strings"
	"testing"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/internal/update"
	"github.com/unxed/vtui"
)

type qtUpdateTestHost struct{ testHost }

func (qtUpdateTestHost) UpdateBuild() update.Build {
	return update.Build{Qt: true, Version: "v2026.12.28", IsRelease: true}
}

func (qtUpdateTestHost) CheckUpdates(ctx context.Context) error {
	if _, ok := ctx.(*vtui.TaskContext); !ok {
		return fmt.Errorf("lost the UI task during update check")
	}
	RunOnUI(ctx, func() { config.App.LastUpdateCheck = 1798675200 })
	return nil
}

func TestQtUpdatesPage(t *testing.T) {
	settingsProfileSetup(t)
	t.Cleanup(testutil.SwapFrameManager(t))
	old := host
	Configure(qtUpdateTestHost{})
	t.Cleanup(func() { Configure(old) })
	config.App.UpdateChannel = update.ChannelNightly
	config.App.UpdateInterval = 3
	config.App.LastUpdateCheck = 0
	center, screen, ctx := settingsProfileCenter(t)
	vtui.FrameManager.Init(screen)
	vtui.FrameManager.Push(center)
	center.navigate("updates", "", "", false)
	center.SetPosition(0, 0, 99, 49)
	center.Show(screen)
	dialog := center.SemanticNode(ctx)
	nodes := map[string]map[string]any{}
	for _, node := range settingsSemanticNodes(dialog) {
		nodes[fmt.Sprint(node["id"])] = node
	}
	if nodes["id:setting:UpdateChannel"] != nil {
		t.Fatal("Qt offered the unavailable nightly channel")
	}
	if interval := nodes["id:setting:UpdateInterval"]; interval["selected"] != 3 || interval["kind"] != "comboBox" {
		t.Errorf("startup interval = %v", interval)
	}
	if got := nodes["id:setting:updates.version"]["text"]; got != "F4-Qt v2026.12.28" {
		t.Errorf("version = %v", got)
	}
	if got := nodes["id:settings-command:updates.releases"]["text"]; !strings.Contains(fmt.Sprint(got), "Zoinen/f4") {
		t.Errorf("release link = %v", got)
	}
	if path := os.Getenv("F4_UPDATES_SCENE"); path != "" {
		data, err := json.MarshalIndent(dialog, "", "  ")
		if err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, data, 0o600); err != nil {
			t.Fatal(err)
		}
	}
	if !center.HandleSemanticAction(map[string]any{
		"action": "control.select", "target": "id:setting:UpdateInterval", "index": 2,
	}) {
		t.Fatal("could not select Daily")
	}
	action := map[string]any{"action": "control.activate", "target": "id:settings-command:updates.check"}
	if !center.HandleSemanticAction(action) || center.running == nil {
		t.Fatal("Check now did not start a background check")
	}
	timeout := time.After(5 * time.Second)
	for center.running != nil {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-timeout:
			t.Fatal("background update check timed out")
		}
	}
	if config.App.LastUpdateCheck == 0 || config.App.UpdateChannel != update.ChannelNightly || config.App.UpdateInterval != 3 {
		t.Fatalf("check failed or changed the shared profile, status %q", center.status)
	}
	for _, node := range settingsSemanticNodes(center.SemanticNode(ctx)) {
		nodes[fmt.Sprint(node["id"])] = node
	}
	if got := nodes["id:setting:UpdateInterval"]["selected"]; got != 2 {
		t.Errorf("check lost the pending interval, got %v", got)
	}
	if got := nodes["id:setting:updates.status"]["text"]; got != lastUpdateCheck() {
		t.Errorf("last check did not refresh in the open settings page, got %v", got)
	}
}
