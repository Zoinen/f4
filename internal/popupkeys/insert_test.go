package popupkeys

import (
	"testing"

	"github.com/unxed/f4/internal/keymap"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
)

func TestInsertAliasesFollowTheToolkit(t *testing.T) {
	insert := Action{Key: "Ins", Label: "Add column", Icon: "plus"}
	actions := InsertAliases([]Action{insert})
	if len(actions) != 4 {
		t.Fatalf("insert shortcuts = %v", actions)
	}
	for _, a := range actions {
		e := vtui.DialogInsertKey(keymap.ParseFarKey(a.Key))
		if e.VirtualKeyCode != vtinput.VK_INSERT || a.Label != insert.Label || a.Icon != insert.Icon {
			t.Errorf("shortcut %+v does not activate the same Insert action", a)
		}
	}
}
