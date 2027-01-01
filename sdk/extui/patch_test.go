package extui

import (
	"reflect"
	"testing"

	"github.com/vmihailenco/msgpack/v5"
)

func TestPanelPatchSelectionOnWire(t *testing.T) {
	for _, tc := range []struct {
		name  string
		patch PanelPatch
		want  []any
	}{
		{"clear last mark", PanelPatch{Op: "selection_replace", SelectedEntryIDs: []string{}}, []any{}},
		{"empty replacement", PanelPatch{Op: "selection_replace"}, []any{}},
		{"replace marks", PanelPatch{Op: "selection_replace", SelectedEntryIDs: []string{"a", "b"}}, []any{"a", "b"}},
		{"delta", PanelPatch{Op: "selection_delta", SelectionChanges: []M{{"index": 0, "entryId": "a", "selected": false}}}, nil},
	} {
		t.Run(tc.name, func(t *testing.T) {
			payload, err := msgpack.Marshal(tc.patch.ToMap())
			if err != nil {
				t.Fatal(err)
			}
			var decoded M
			if err := msgpack.Unmarshal(payload, &decoded); err != nil {
				t.Fatal(err)
			}
			got, present := decoded["selectedEntryIds"]
			if present != (tc.want != nil) || present && !reflect.DeepEqual(got, tc.want) {
				t.Fatalf("selectedEntryIds = %#v (present %t), want %#v", got, present, tc.want)
			}
		})
	}
}
