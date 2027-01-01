package git

import (
	"github.com/unxed/f4/internal/popupkeys"
)

// The four Git views share list navigation and close on Esc even during search.
func tableViewKeys() []popupkeys.Action {
	actions := []popupkeys.Action{
		popupkeys.Msg("F10", "GitLog.Close", "x"),
		popupkeys.Msg("Esc", "GitLog.Close", "x"),
	}
	return actions
}

func (v *BranchView) PopupKeys() []popupkeys.Action {
	actions := append(tableViewKeys(),
		popupkeys.Msg("F5", "GitBranch.Refresh", "refresh-cw"),
		popupkeys.Msg("Ins", "GitBranch.NewTitle", "git-branch-plus"),
	)
	entry, ok := v.selectedEntry()
	actions = append(actions, popupkeys.Msg("Enter", "GitBranch.Switch", "git-branch").When(ok && !entry.Current),
		popupkeys.Msg("F6", "GitBranch.Merge", "git-merge").When(ok && !entry.Current),
		popupkeys.Msg("F8", "GitBranch.Delete", "trash-2").When(ok && !entry.Current),
		popupkeys.Msg("Del", "GitBranch.Delete", "trash-2").When(ok && !entry.Current),
	)
	if v.table.SearchText() == "" {
		return popupkeys.InsertAliases(actions)
	}
	return actions
}

func (v *LogView) PopupKeys() []popupkeys.Action {
	actions := append(tableViewKeys(), popupkeys.Msg("F5", "GitLog.Refresh", "refresh-cw"))
	_, ok := v.selectedEntry()
	actions = append(actions, popupkeys.Msg("Enter", "GitLog.Diff", "file-diff").When(ok))
	return actions
}

func (v *LogDiffFilesView) PopupKeys() []popupkeys.Action {
	actions := tableViewKeys()
	_, ok := v.selectedEntry()
	actions = append(actions, popupkeys.Msg("Enter", "GitLog.Diff", "file-diff").When(ok))
	return actions
}

func (v *HunkView) PopupKeys() []popupkeys.Action {
	actions := tableViewKeys()
	_, ok := v.cursorRow()
	actions = append(actions, popupkeys.Msg("Space", "GitHunks.Toggle", "list-checks").When(ok), popupkeys.Msg("Ins", "GitHunks.Toggle", "list-checks").When(ok))
	disabled := v.patch.selectedCount() == 0
	label := v.msg("GitHunks.Stage", "GitHunks.Unstage", "GitHunks.Discard")
	actions = append(actions, popupkeys.Action{Key: "F2", Label: label, Icon: "check", Disabled: disabled}, popupkeys.Action{Key: "Enter", Label: label, Icon: "check", Disabled: disabled})
	if v.table.SearchText() == "" {
		return popupkeys.InsertAliases(actions)
	}
	return actions
}
