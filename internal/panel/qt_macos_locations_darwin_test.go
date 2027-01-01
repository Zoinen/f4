//go:build darwin

package panel

import (
	"context"
	"errors"
	"github.com/unxed/f4/internal/plughost"
	"github.com/unxed/vtui"
	"testing"
	"time"
)

func TestMacOSLocationsLocalizedRetry(t *testing.T) {
	original := vtui.SnapshotStrings()
	t.Cleanup(func() { vtui.ReplaceStrings(original) })
	vtui.AddStrings(map[string]string{"Btn.Retry": "&Повторить"})

	state := &macOSLocationsMenuState{err: errors.New("A&B")}
	for _, item := range state.open().Items {
		if item.ID != "retry" {
			continue
		}
		text, key, _ := vtui.ParseAmpersandString(item.Text)
		t.Logf("[FIX] locations retry: text=%q hotkey=%q", text, key)
		if text != "Повторить — A&B" || key != 'п' || !item.KeepOpen || item.OnClick == nil {
			t.Fatalf("unexpected retry item: text=%q hotkey=%q keepOpen=%v actionable=%v", text, key, item.KeepOpen, item.OnClick != nil)
		}
		return
	}
	t.Fatal("missing retry item after a locations error")
}

func TestMacOSLocationsPublishesOnlyCompleteMenus(t *testing.T) {
	vtui.FrameManager.Init(vtui.NewSilentScreenBuf())
	defer storeMacOSLocations(cachedMacOSLocations())
	storeMacOSLocations(nil)
	first := make(chan struct{})
	next := make(chan struct{})
	client := testMacOSPlatformServices(func(ctx context.Context, op string, _ map[string]any, respond func(plughost.PlatformResponse) error) error {
		if op != "macos.locations" {
			t.Errorf("unexpected operation: %s", op)
		}
		send := func(id, section string, final bool) error {
			return respond(plughost.PlatformResponse{Chunk: !final, Final: final, Payload: map[string]any{
				"items": []map[string]any{{"id": id, "label": id, "section": section, "order": int64(1)}},
			}})
		}
		if err := send("home", "locations", false); err != nil {
			return err
		}
		close(first)
		select {
		case <-ctx.Done():
			return ctx.Err()
		case <-next:
			return send("green", "tags", true)
		}
	})
	state := &macOSLocationsMenuState{}
	defer state.close()
	state.refresh(client)
	select {
	case <-first:
	case <-time.After(time.Second):
		t.Fatal("no initial batch")
	}
	if len(cachedMacOSLocations()) != 0 {
		t.Fatal("partial result entered the cache")
	}
	closed := state.open()
	closed.OnClose()
	open := state.open()
	if len(open.Items) != 1 || open.Items[0].ID != "locations-loading" {
		t.Fatal("partial results would show a smaller submenu")
	}
	close(next)
	deadline := time.After(2 * time.Second)
	for state.cancel != nil {
		select {
		case task := <-vtui.FrameManager.TaskChan:
			task()
		case <-deadline:
			t.Fatal("timed out waiting for final locations")
		}
	}
	if len(closed.Items) != 1 || len(open.Items) != 5 || open.Items[3].ID != "green" || len(cachedMacOSLocations()) != 2 {
		t.Fatalf("unexpected menu sizes: closed=%d open=%d cache=%d", len(closed.Items), len(open.Items), len(cachedMacOSLocations()))
	}
	warm := state.open()
	state.finish(state.rows[:1], nil)
	if len(warm.Items) != 5 || len(state.open().Items) != 4 {
		t.Fatal("a refresh must only change the next opening of a populated menu")
	}
}
