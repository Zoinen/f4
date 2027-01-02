package app

import (
	"context"
	"fmt"
	"os"
	"os/exec"
	"strings"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/internal/dialog"
	"github.com/unxed/f4/internal/i18n"
	"github.com/unxed/f4/internal/panel"
	"github.com/unxed/f4/internal/update"
	"github.com/unxed/f4/internal/viewer"
	"github.com/unxed/vtui"
)

// sessionDismissedUpdateKey remembers which update the user
// declined during the current f4 session, so an interval-driven
// auto-check does not re-prompt for the same version this run.
// The dismissal deliberately does NOT persist across restarts —
// see #374 — and a manual "Check for updates" always ignores it.
var SessionDismissedUpdateKey string

// updateSettings and applyUpdateSettings are how internal/update reaches the
// configuration: it takes the four fields as values, so the package does not
// depend on where they are stored.
func updateSettings() update.Settings {
	return update.Settings{
		Channel:     config.App.UpdateChannel,
		Interval:    config.App.UpdateInterval,
		LastCheck:   config.App.LastUpdateCheck,
		LastVersion: config.App.LastUpdateVersion,
	}
}

func applyUpdateSettings(s update.Settings) {
	config.App.UpdateChannel = s.Channel
	config.App.UpdateInterval = s.Interval
	config.App.LastUpdateCheck = s.LastCheck
	config.App.LastUpdateVersion = s.LastVersion
	config.SaveConfig()
}

// currentBuild describes this binary to the update check. A release tag is an
// exact version marker; a manually built binary exposes a commit hash instead
// and is dated by its build timestamp.
func currentBuild() update.Build {
	return buildForBackend(vtui.ActiveBackend())
}

// --update runs before a frontend is active. Honor an explicit --gui=qt
// there too, including the development launcher's separate host.
func buildForBackend(backend string) update.Build {
	version := GetCurrentVersion()
	_, _, buildTime := GetVCSInfo()
	packaged := packagedQt()
	qt := packaged || strings.EqualFold(backend, "qt")
	return update.Build{
		Qt:        qt,
		CheckOnly: qt && !packaged,
		Version:   version,
		IsRelease: IsReleaseVersion(version),
		TimeText:  buildTime,
	}
}

// Packaged cores must keep their distribution even before --update has
// selected a frontend. A developer's side-by-side Qt host can check for
// releases too, but should never overwrite the checkout with a package.
func packagedQt() bool {
	return portableQtDefault() || update.InAppBundle()
}

func GetCurrentVersion() string {
	api := &CoreAPI{}
	ver := api.GetVersion()
	parts := strings.Split(ver, "-")
	if len(parts) >= 3 {
		return strings.Join(parts[:len(parts)-1], "-")
	}
	return ver
}

func ShouldCheck() bool {
	if config.App.UpdateInterval == 0 {
		return false
	}
	if config.App.LastUpdateCheck == 0 {
		return true
	}
	last := time.Unix(config.App.LastUpdateCheck, 0)
	now := time.Now()
	switch config.App.UpdateInterval {
	case 1:
		return true
	case 2:
		return now.Sub(last) >= 24*time.Hour
	case 3:
		return now.Sub(last) >= 7*24*time.Hour
	}
	return false
}

func CheckForUpdates(pf *panel.PanelsFrame, manual bool) {
	checkForUpdates(pf, manual, false)
}

// checkForUpdates is CheckForUpdates for a caller that knows the user has just
// picked a different channel: moving from nightly to stable then offers the
// stable release even when it is older than the running build (#1218).
func checkForUpdates(pf *panel.PanelsFrame, manual, switchedChannel bool) {
	if !manual && !ShouldCheck() {
		return
	}

	config.App.LastUpdateCheck = time.Now().Unix()
	config.SaveConfig()

	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()

	cfg := updateSettings()
	cfg.SwitchedChannel = switchedChannel
	cand, err := update.Check(ctx, cfg, currentBuild())
	if err != nil {
		ReportUpdateError(manual, err.Error())
		return
	}

	if !manual && !cand.NeedsUpdate {
		return
	}

	// An update is available, but the user already said "no" to this
	// exact release earlier in this session. Skip the auto-prompt so
	// the next interval-driven check does not nag; a manual "Check
	// for updates" from the settings dialog goes through regardless
	// (see #374).
	if !manual && SessionDismissedUpdateKey == cand.UpdateKey {
		vtui.DebugLog("UPDATER: skipping prompt — update %q dismissed this session", cand.UpdateKey)
		return
	}

	vtui.FrameManager.PostTask(func() {
		if cand.ReleaseURL != "" {
			showQtUpdate(pf, cand)
			return
		}
		if !cand.NeedsUpdate {
			vtui.ShowMessage(" Auto Update ", "You are using the latest version.", []string{"&Ok"})
			return
		}
		msg := updatePromptText(cand)
		dlg := vtui.ShowMessage(" Auto Update ", msg, []string{"&Yes", "&No"})
		dlg.OnResult = func(code int) {
			if code == 0 {
				PerformUpdate(pf, cand)
				return
			}
			// User declined. Remember only for this session — the
			// next restart (or a manual check) will offer it again.
			// config.App.LastUpdateVersion is deliberately NOT touched
			// here: that field is the "we already installed this
			// version" marker and must survive across restarts, while
			// a declined prompt must not (see #374).
			SessionDismissedUpdateKey = cand.UpdateKey
		}
	})
}

func showQtUpdate(pf *panel.PanelsFrame, cand update.Candidate) {
	canInstall := cand.NeedsUpdate && pf != nil && packagedQt()
	dlg := dialog.ShowQtUpdate(GetCurrentVersion(), cand, canInstall)
	dlg.OnResult = func(code int) {
		switch {
		case canInstall && code == 0:
			PerformUpdate(pf, cand)
		case code == 1:
			viewer.OpenExternalURLAsync(cand.ReleaseURL)
			if canInstall {
				showQtUpdate(pf, cand)
			}
		case cand.NeedsUpdate:
			SessionDismissedUpdateKey = cand.UpdateKey
		}
	}
}

// updatePromptText words the offer. A stable release offered after a move
// from nightly can be older than the running build, and the user should know
// that before agreeing to it.
func updatePromptText(cand update.Candidate) string {
	if cand.OlderThanRunning {
		return fmt.Sprintf("The stable channel offers %s.\nIt is older than the build you are running.\n\nDo you want to download and install it now?", cand.DisplayVersion)
	}
	return fmt.Sprintf("An update is available: %s\n\nDo you want to download and install it now?", cand.DisplayVersion)
}

func ReportUpdateError(manual bool, msg string) {
	vtui.DebugLog("UPDATER ERROR: %s", msg)
	if manual {
		vtui.FrameManager.PostTask(func() {
			vtui.ShowMessage(" Update Error ", msg, []string{"&Ok"})
		})
	}
}

func restartCommand(executable string, args []string, workingDir string) *exec.Cmd {
	cmd := update.SelfCommand(executable, args...)
	cmd.Dir = workingDir
	return cmd
}

// restartLog and startRestart are variables so that a test can observe the
// diagnostic lines and replace the real process start.
var (
	restartLog   = vtui.DebugLog
	startRestart = func(cmd *exec.Cmd) (int, error) {
		if err := cmd.Start(); err != nil {
			return 0, err
		}
		return cmd.Process.Pid, nil
	}
)

// launchRestart starts the new f4 and writes every step to debug.log: a
// successful start is otherwise invisible, and "Restart" that sometimes does
// not bring up a new copy (f4#1817) could not be told apart from a failed one.
func launchRestart(executable string, args []string, workingDir string) error {
	cmd := restartCommand(executable, args, workingDir)
	restartLog("UPDATER: restarting %s %q (dir %q)", executable, args, workingDir)
	pid, err := startRestart(cmd)
	if err != nil {
		restartLog("UPDATER: restart failed: %v", err)
		return fmt.Errorf("cannot restart the updated f4: %w", err)
	}
	restartLog("UPDATER: restart started pid=%d", pid)
	return nil
}

func startUpdatedF4(workingDir string) error {
	executable, err := update.Executable()
	if err != nil {
		restartLog("UPDATER: restart failed: %v", err)
		return fmt.Errorf("cannot locate the updated f4 executable: %w", err)
	}
	return launchRestart(executable, os.Args[1:], workingDir)
}

func PerformUpdate(pf *panel.PanelsFrame, cand update.Candidate) {
	if pf == nil {
		return
	}
	previousLastVersion := config.App.LastUpdateVersion
	// Finder starts the core inside Contents/MacOS. After a bundle exchange
	// Getwd would resolve that directory inside the temporary backup.
	workingDir, err := os.Getwd()
	if err != nil {
		ReportUpdateError(true, err.Error())
		return
	}
	var installed *update.Installation
	pf.RunProgressTask(" Updating f4 ", "Downloading...", false, func(ctx context.Context, updateProgress func(msg string, percent int)) error {
		if _, err := update.TargetDir(); err != nil {
			return err
		}

		lastPercent := -1
		data, err := cand.Download(ctx, func(percent int) {
			if percent == lastPercent {
				return
			}
			lastPercent = percent
			updateProgress("Downloading update...", percent)
		})
		if err != nil {
			return err
		}
		if err := ctx.Err(); err != nil {
			return err
		}

		updateProgress("Extracting and installing...", -1)
		installed, err = cand.Install(data, func() {
			updateProgress("Checking the new build...", -1)
		})
		if err != nil && cand.ReleaseURL == "" {
			return fmt.Errorf("%w\n(Close other f4 instances, check Task Manager for ghost f4 processes, or try running as admin/root)", err)
		}
		return err
	}, func(err error) {
		if err != nil {
			if err != context.Canceled {
				vtui.ShowMessage(" Update Failed ", err.Error(), []string{"&Ok"})
			}
			return
		}

		config.App.LastUpdateVersion = cand.UpdateKey
		config.SaveConfig()

		title := " Update Successful "
		message := "f4 has been updated successfully.\nRestart the application now to apply changes?"
		buttons := []string{"&Restart now", "&Later"}
		if cand.ReleaseURL != "" {
			title = i18n.Msg("UpdateSettings.QtTitle")
			message = fmt.Sprintf(i18n.Msg("UpdateSettings.QtInstalled"), cand.DisplayVersion)
			buttons = []string{i18n.Msg("UpdateSettings.Restart"), i18n.Msg("UpdateSettings.Later")}
		}
		dlg := vtui.ShowMessage(title, message, buttons)
		dlg.OnResult = func(code int) {
			if code == 0 {
				if err := startUpdatedF4(workingDir); err != nil {
					if restoreErr := installed.Rollback(); restoreErr != nil {
						err = fmt.Errorf("%v; rollback failed: %w", err, restoreErr)
					}
					config.App.LastUpdateVersion = previousLastVersion
					config.SaveConfig()
					vtui.ShowMessage(" Update Failed ", err.Error(), []string{"&Ok"})
					return
				}
			}
			if err := installed.Commit(); err != nil {
				vtui.DebugLog("UPDATER: %v", err)
			}
			if code == 0 {
				panel.CancelOperationsForShutdown()
				vtui.FrameManager.Shutdown()
			}
		}
	})
}
