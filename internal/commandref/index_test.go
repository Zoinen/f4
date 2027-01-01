package commandref

import "testing"

func TestAssignFollowsEditsAndReorders(t *testing.T) {
	initial := Assign("source", nil, []Record{{Anchor: "A", Fingerprint: "cmd1"}, {Anchor: "B", Fingerprint: "cmd2"}})
	changed := Assign("source", initial, []Record{{Anchor: "B renamed", Fingerprint: "cmd2"}, {Anchor: "A", Fingerprint: "edited command"}})
	if changed[0].ID != initial[1].ID || changed[1].ID != initial[0].ID {
		t.Fatal("references changed after rename/reorder/command edit")
	}
	unrelated := Assign("source", initial, []Record{{Anchor: "other", Fingerprint: "other"}})
	if unrelated[0].ID == initial[0].ID || unrelated[0].ID == initial[1].ID {
		t.Fatal("reference reassigned by position")
	}
}

func TestAssignDoesNotGuessAmbiguousReferences(t *testing.T) {
	old := []Record{{ID: "one", Anchor: "same", Fingerprint: "same"}, {ID: "two", Anchor: "same", Fingerprint: "same"}}
	current := Assign("source", old, []Record{{Anchor: "same", Fingerprint: "same"}, {Anchor: "same", Fingerprint: "same"}})
	for _, r := range current {
		if r.ID == "one" || r.ID == "two" {
			t.Fatal("ambiguous reference guessed")
		}
	}
	if current[0].ID == current[1].ID {
		t.Fatal("ambiguous records share an identity")
	}
}
