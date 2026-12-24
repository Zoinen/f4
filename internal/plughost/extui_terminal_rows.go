package plughost

import (
	"maps"

	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/f4/sdk/extui"
)

// terminalWindowPayload runs under the sender lock, in actual wire order.
// Snapshots, including revision-gap recovery, are always self-contained.
func (s *extUiMessageSender) terminalWindowPayload(streamID, kind string, payload map[string]any) map[string]any {
	if !s.terminalWindowRows {
		return payload
	}
	base := s.lastTerminalWindow
	s.lastTerminalWindow = nil
	if streamID != "shell" {
		// A panel-stream patch can carry shell state too. Reestablish a
		// complete baseline after any intervening stream transaction.
		return payload
	}
	if kind == extui.KindSnapshot {
		shell := semantic.AppMap(semantic.AppMap(payload["state"])["shell"])
		terminal := semantic.AppMap(shell["terminal"])
		if terminal["altScreen"] == true {
			s.lastTerminalWindow = terminal
		}
		return payload
	}
	if kind != extui.KindPatch || payload["type"] != "scene_patch" {
		return payload
	}
	shell := semantic.AppMap(payload["shell"])
	set := semantic.AppMap(shell["set"])
	current := semantic.AppMap(set["terminal"])
	if current["altScreen"] != true {
		return payload
	}
	s.lastTerminalWindow = current
	terminal := compactTerminalRows(base, current)
	if terminal == nil {
		return payload
	}
	wire := maps.Clone(payload)
	shell = maps.Clone(shell)
	set = maps.Clone(set)
	set["terminal"] = terminal
	shell["set"] = set
	wire["shell"] = shell
	return wire
}

func compactTerminalRows(base, current map[string]any) map[string]any {
	if base == nil || base["altScreen"] != true ||
		semantic.String(base["id"]) == "" || base["id"] != current["id"] ||
		semantic.String(base["windowContentKey"]) == "" || semantic.String(current["windowContentKey"]) == "" {
		return nil
	}
	for _, field := range []string{"columns", "viewportRows", "windowStart", "windowEnd"} {
		if base[field] == nil || base[field] != current[field] {
			return nil
		}
	}
	oldRows, newRows := semantic.AppMapSlice(base["windowRows"]), semantic.AppMapSlice(current["windowRows"])
	if len(newRows) == 0 || len(newRows) != len(oldRows) ||
		len(newRows) != semantic.Int(current["windowEnd"])-semantic.Int(current["windowStart"]) {
		return nil
	}
	updates := make([]map[string]any, 0)
	for i, row := range newRows {
		key, ok := row["contentKey"].(string)
		if !ok || key == "" || semantic.Int(row["index"]) != i || row["index"] == nil {
			return nil
		}
		if oldRows[i]["contentKey"] != key {
			updates = append(updates, row)
		}
	}
	if len(updates)*2 > len(newRows) {
		return nil
	}
	next := maps.Clone(current)
	delete(next, "windowRows")
	next["baseWindowContentKey"] = base["windowContentKey"]
	next["windowRowUpdates"] = updates
	return next
}
