package git

import (
	"github.com/unxed/f4/internal/popupkeys"
	"github.com/unxed/vtui"
)

// The four Git views each own a table and close on Esc even when its
// quick search is nonempty. BranchView also captures Del before the table.
func tableViewKeys(table *vtui.Table) []popupkeys.Action {
	actions := []popupkeys.Action{
		popupkeys.Msg("F10", "GitLog.Close", "x"),
		popupkeys.Msg("Esc", "GitLog.Close", "x"),
	}
	if table.ItemCount > 1 {
		actions = append(actions, popupkeys.Navigation()...)
	}
	if table.QuickSearch && table.SearchText() != "" {
		actions = append(actions,
			popupkeys.Msg("BS", "GitLog.EraseLeft", "delete"),
			popupkeys.Msg("Del", "GitLog.EraseRight", "delete"),
			popupkeys.Msg("Left", "GitLog.SearchLeft", "arrow-left"),
			popupkeys.Msg("Right", "GitLog.SearchRight", "arrow-right"),
			popupkeys.Msg("CtrlHome", "GitLog.SearchStart", "chevron-first"),
			popupkeys.Msg("CtrlEnd", "GitLog.SearchEnd", "chevron-last"),
		)
	}
	return actions
}

func (v *BranchView) PopupKeys() []popupkeys.Action {
	actions := append(tableViewKeys(v.table),
		popupkeys.Msg("F5", "GitBranch.Refresh", "refresh-cw"),
		popupkeys.Msg("Ins", "GitBranch.NewTitle", "git-branch-plus"),
	)
	if entry, ok := v.selectedEntry(); ok && !entry.Current {
		actions = append(actions,
			popupkeys.Msg("Enter", "GitBranch.Switch", "git-branch"),
			popupkeys.Msg("F6", "GitBranch.Merge", "git-merge"),
			popupkeys.Msg("F8", "GitBranch.Delete", "trash-2"),
			popupkeys.Msg("Del", "GitBranch.Delete", "trash-2"),
		)
	} else {
		actions = append(actions, popupkeys.Action{Key: "Del"})
	}
	if v.table.SearchText() == "" {
		return popupkeys.InsertAliases(actions)
	}
	return actions
}

func (v *LogView) PopupKeys() []popupkeys.Action {
	actions := append(tableViewKeys(v.table), popupkeys.Msg("F5", "GitLog.Refresh", "refresh-cw"))
	if _, ok := v.selectedEntry(); ok {
		actions = append(actions, popupkeys.Msg("Enter", "GitLog.Diff", "file-diff"))
	}
	return actions
}

func (v *LogDiffFilesView) PopupKeys() []popupkeys.Action {
	actions := tableViewKeys(v.table)
	if _, ok := v.selectedEntry(); ok {
		actions = append(actions, popupkeys.Msg("Enter", "GitLog.Diff", "file-diff"))
	}
	return actions
}

func (v *HunkView) PopupKeys() []popupkeys.Action {
	actions := tableViewKeys(v.table)
	if _, ok := v.cursorRow(); ok {
		actions = append(actions, popupkeys.Msg("Space", "GitHunks.Toggle", "list-checks"), popupkeys.Msg("Ins", "GitHunks.Toggle", "list-checks"))
	}
	if v.patch.selectedCount() > 0 {
		label := v.msg("GitHunks.Stage", "GitHunks.Unstage", "GitHunks.Discard")
		actions = append(actions, popupkeys.Action{Key: "F2", Label: label, Icon: "check"}, popupkeys.Action{Key: "Enter", Label: label, Icon: "check"})
	}
	if v.table.SearchText() == "" {
		return popupkeys.InsertAliases(actions)
	}
	return actions
}
