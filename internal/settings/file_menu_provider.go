package settings

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"slices"

	"github.com/unxed/f4/internal/filemenu"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/sdk/f4settings"
)

const fileMenuPolicyField = "filemenu.policy"

type fileMenuSettingsProvider struct{}

func (fileMenuSettingsProvider) Catalog() f4settings.Catalog {
	return f4settings.Catalog{ID: "filemenu", Categories: Categories, Background: true, Fields: []f4settings.Field{{ID: fileMenuPolicyField, Category: "file-context-menu", Group: "Rules", Kind: f4settings.Multiline, Label: f4settings.Text{English: "Context menu rules", Key: "FileContext.Rules.Rules"}, Description: f4settings.Text{English: "Customize the F4 menu. Native menus retain their operating-system layout.", Key: "FileContext.Rules.Description"}, Timing: "live"}}}
}

func fileMenuPolicyValue(p filemenu.Policy) string { data, _ := json.Marshal(p); return string(data) }
func parseFileMenuPolicy(value string) (filemenu.Policy, error) {
	var p filemenu.Policy
	if err := json.Unmarshal([]byte(value), &p); err != nil {
		return p, err
	}
	return p, p.Validate()
}

func (fileMenuSettingsProvider) Begin(context.Context) (*f4settings.Draft, error) {
	path := filemenu.PolicyPath()
	p, err := filemenu.ReadPolicy(path)
	if err != nil {
		return nil, err
	}
	before, _ := os.ReadFile(path)
	d := f4settings.NewDraft(map[string]string{fileMenuPolicyField: fileMenuPolicyValue(p)}, nil)
	d.ValidateFunc = func(d *f4settings.Draft) map[string]error {
		if _, err := parseFileMenuPolicy(d.Values[fileMenuPolicyField]); err != nil {
			return map[string]error{fileMenuPolicyField: err}
		}
		current, _ := os.ReadFile(path)
		if !slices.Equal(before, current) {
			return map[string]error{fileMenuPolicyField: fmt.Errorf("context menu rules changed outside Settings; reopen to reload")}
		}
		return nil
	}
	d.CommitFunc = func(ctx context.Context, d *f4settings.Draft) f4settings.Result {
		if err := ctx.Err(); err != nil {
			return f4settings.Result{Errors: map[string]error{fileMenuPolicyField: err}}
		}
		if failures := d.Validate(); len(failures) > 0 {
			return f4settings.Result{Errors: failures}
		}
		p, err := parseFileMenuPolicy(d.Values[fileMenuPolicyField])
		if err == nil {
			for _, r := range p.Rules {
				for _, patch := range r.Patches {
					if patch.Added != nil && patch.Added.Custom != nil {
						if err = panel.TrackContextMenuReference(*patch.Added.Custom); err != nil {
							break
						}
					}
				}
				if err != nil {
					break
				}
			}
		}
		if err == nil {
			p.Initialized = true
			err = p.Save(path)
		}
		if err != nil {
			return f4settings.Result{Errors: map[string]error{fileMenuPolicyField: err}}
		}
		before, _ = os.ReadFile(path)
		return f4settings.Result{Applied: []string{fileMenuPolicyField}, Values: map[string]string{fileMenuPolicyField: fileMenuPolicyValue(p)}}
	}
	return d, nil
}
