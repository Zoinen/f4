//go:build !lite

package netfox

import (
	"testing"

	"github.com/unxed/f4/internal/testutil"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/vtui"
)

func TestSMBNetworkEditorCreatesAndUpdatesLogin(t *testing.T) {
	previous := vfs.CustomConfigDir
	vfs.CustomConfigDir = t.TempDir()
	t.Cleanup(func() { vfs.CustomConfigDir = previous })
	t.Cleanup(testutil.SwapFrameManager(t))
	screen := vtui.NewSilentScreenBuf()
	screen.AllocBuf(90, 32)
	vtui.FrameManager.Init(screen)
	nf := NewNetFoxVFS(netFoxConnectionsPath())
	importSSH := false
	if err := nf.savePreferences(netFoxPreferences{ImportSSHProfiles: &importSSH}); err != nil {
		t.Fatal(err)
	}
	if err := nf.SaveConfig("office", NetFoxConfig{Type: "sftp", Host: "other"}); err != nil {
		t.Fatal(err)
	}
	p := protocolURIProvider("smb")
	for i, password := range []string{"example1", "example2"} {
		saved := false
		p.EditSMBConnection(&mockApp{}, "office", func() { saved = true })
		dialog := vtui.FrameManager.GetTopFrame().(vtui.Container)
		var fields []*vtui.Edit
		var save *vtui.Button
		for _, child := range dialog.GetChildren() {
			switch c := child.(type) {
			case *vtui.Edit:
				fields = append(fields, c)
			case *vtui.Button:
				if c.IsDefault {
					save = c
				}
			}
		}
		if len(fields) < 5 || fields[1].GetText() != "office" || fields[2].GetText() != "445" || !fields[4].PasswordMode || save == nil {
			t.Fatal("SMB endpoint or masked login fields missing")
		}
		if i > 0 && fields[3].GetText() != "account" {
			t.Fatal("saved login missing when reopening the dialog")
		}
		fields[3].SetText("account")
		fields[4].SetText(password)
		save.OnClick()
		cfg, err := nf.loadConfigs()
		if err != nil {
			t.Fatal(err)
		}
		if !saved || len(cfg) != 2 || cfg["office"].Type != "sftp" || cfg["office (2)"].Pass != password {
			t.Fatalf("edit %d: saved=%t profiles=%d original=%q SMB=%q", i, saved, len(cfg), cfg["office"].Type, cfg["office (2)"].Type)
		}
		if hosts := p.SavedSMBHosts(); len(hosts) != 1 || hosts[0] != "office" {
			t.Fatal("expected only a bare SMB host, without any user information")
		}
	}
}
