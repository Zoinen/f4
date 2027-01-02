package dialog

import (
	"encoding/json"
	"os"
	"strings"
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/internal/update"
	"github.com/unxed/vtui"
)

func TestQtUpdateDialog(t *testing.T) {
	for _, tc := range []struct {
		name               string
		available, install bool
	}{
		{name: "packaged", available: true, install: true},
		{name: "sidecar", available: true},
		{name: "current"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			t.Cleanup(testutil.SwapFrameManager(t))
			screen := vtui.NewSilentScreenBuf()
			screen.AllocBuf(140, 50)
			vtui.FrameManager.Init(screen)
			candidate := update.Candidate{DisplayVersion: "v2026.12.31", NeedsUpdate: tc.available}
			dlg := ShowQtUpdate("v2026.12.28", candidate, tc.install)
			node := dlg.SemanticNode(&vtui.SemanticContext{Width: 140, Height: 50})
			children := node["children"].([]map[string]any)
			body := children[0]["text"].(string)
			for _, part := range []string{"v2026.12.28", candidate.DisplayVersion, "Zoinen/f4"} {
				if !strings.Contains(body, part) {
					t.Errorf("missing %s from %q", part, body)
				}
			}
			if (children[1]["id"] == "id:qt-update-install") != tc.install || children[2]["id"] != "id:qt-update-notes" {
				t.Fatalf("unexpected actions %v", children)
			}
			if tc.install && children[3]["id"] != "id:qt-update-later" {
				t.Fatal("missing Later action")
			}
			if path := os.Getenv("F4_UPDATE_PROMPT_SCENE"); tc.install && path != "" {
				data, err := json.MarshalIndent(node, "", "  ")
				if err != nil {
					t.Fatal(err)
				}
				if err := os.WriteFile(path, data, 0o600); err != nil {
					t.Fatal(err)
				}
			}
		})
	}
}
