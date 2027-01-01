package settings

import (
	"github.com/unxed/f4/internal/commandref"
	"github.com/unxed/f4/sdk/f4settings"
)

func settingsMenuReferenceRecords(rows []f4settings.Record, prefix string) []commandref.Record {
	var records []commandref.Record
	var walk func(string, string)
	walk = func(parentID, parentAnchor string) {
		for _, r := range rows {
			if r.Values[prefix+"Parent"] != parentID {
				continue
			}
			anchor := parentAnchor + "/" + r.Values[prefix+"HotKey"] + ":" + r.Values[prefix+"Label"]
			records = append(records, commandref.Record{ID: r.ID, Anchor: anchor, Fingerprint: commandref.Fingerprint(r.Values[prefix+"Commands"])})
			walk(r.ID, anchor)
		}
	}
	walk("", "")
	return records
}
