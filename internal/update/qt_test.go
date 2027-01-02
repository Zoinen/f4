package update

import (
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func qtReleaseFixture() Release {
	release := Release{
		TagName:     "v2026.12.31",
		PublishedAt: "2026-12-31T01:31:25Z",
		Assets:      []Asset{},
	}
	for _, name := range []string{
		"f4-lite-linux-amd64.tar.gz", "f4-windows-amd64.7z", "f4-darwin-arm64.tar.gz",
		"f4-darwin-amd64.app.zip", "f4-darwin-arm64.app.zip", "f4-linux-amd64.tar.gz",
		"f4-linux-arm64.tar.gz", "f4-windows-amd64.zip", "f4-windows-arm64.zip",
	} {
		release.Assets = append(release.Assets, Asset{
			Name:               name,
			BrowserDownloadURL: "https://github.com/Zoinen/f4/releases/download/v2026.12.31/" + name,
			Digest:             fmt.Sprintf("sha256:%x", sha256.Sum256([]byte("archive"))),
		})
	}
	return release
}

func TestQtCheckUsesForkEvenWithSavedNightly(t *testing.T) {
	if qtAPIURL != "https://api.github.com/repos/Zoinen/f4/releases" {
		t.Fatal(qtAPIURL)
	}
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/repos/Zoinen/f4/releases/latest" {
			t.Errorf("unexpected request %s", r.URL)
			http.NotFound(w, r)
			return
		}
		if err := json.NewEncoder(w).Encode(qtReleaseFixture()); err != nil {
			t.Error(err)
		}
	}))
	defer server.Close()
	oldAPI, oldQt, oldOS, oldArch := APIURL, qtAPIURL, CurrentOS, CurrentArch
	t.Cleanup(func() { APIURL, qtAPIURL, CurrentOS, CurrentArch = oldAPI, oldQt, oldOS, oldArch })
	APIURL = server.URL + "/repos/unxed/f4/releases"
	qtAPIURL = server.URL + "/repos/Zoinen/f4/releases"
	cfg := Settings{Channel: ChannelNightly, LastVersion: "2026-12-30T00:00:00Z"}
	build := Build{Qt: true, Version: "v2026.12.28", IsRelease: true}
	for _, tc := range []struct{ name, os, arch, kind string }{
		{name: "f4-darwin-arm64.app.zip", os: "darwin", arch: "arm64", kind: "appzip"},
		{name: "f4-darwin-amd64.app.zip", os: "darwin", arch: "amd64", kind: "appzip"},
		{name: "f4-linux-arm64.tar.gz", os: "linux", arch: "arm64", kind: "targz"},
		{name: "f4-linux-amd64.tar.gz", os: "linux", arch: "amd64", kind: "targz"},
		{name: "f4-windows-amd64.zip", os: "windows", arch: "amd64", kind: "zip"},
		{name: "f4-windows-arm64.zip", os: "windows", arch: "arm64", kind: "zip"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			CurrentOS, CurrentArch = tc.os, tc.arch
			got, err := Check(t.Context(), cfg, build)
			if err != nil {
				t.Fatal(err)
			}
			want := "https://github.com/Zoinen/f4/releases/download/v2026.12.31/" + tc.name
			if !got.NeedsUpdate || got.DownloadURL != want || got.ArchiveKind != tc.kind {
				t.Fatalf("wrong Qt asset %+v", got)
			}
			if got.UpdateKey != "v2026.12.31" || got.DisplayVersion != got.UpdateKey {
				t.Fatalf("expected release tag, got %+v", got)
			}
		})
	}
	CurrentOS, CurrentArch = "linux", "amd64"
	noSave := func(Settings) { t.Error("a check must not overwrite the saved channel") }
	checkout := build
	checkout.CheckOnly = true
	if got := RunCLI("", cfg, checkout, noSave); got != 0 {
		t.Fatalf("checkout must stop after checking for updates, exit %d", got)
	}
	build.Version = "v2027.01.01"
	if got := RunCLI("", cfg, build, noSave); got != 0 {
		t.Fatalf("Qt CLI did not use latest, exit %d", got)
	}
	if got := RunCLI("nightly", cfg, build, noSave); got != 2 {
		t.Fatalf("explicit nightly accepted, exit %d", got)
	}
}

func TestQtCandidateGuards(t *testing.T) {
	oldOS, oldArch := CurrentOS, CurrentArch
	CurrentOS, CurrentArch = "darwin", "arm64"
	t.Cleanup(func() { CurrentOS, CurrentArch = oldOS, oldArch })
	release := qtReleaseFixture()
	for _, tc := range []struct {
		name  string
		build Build
	}{
		{name: "same release", build: Build{Version: release.TagName, IsRelease: true}},
		{name: "newer release", build: Build{Version: "v2027.01.01", IsRelease: true}},
		{name: "newer checkout", build: Build{Version: "abc1234", TimeText: "2027-01-01 01:00"}},
	} {
		t.Run(tc.name, func(t *testing.T) {
			got, err := qtCandidate(release, tc.build, "2026-12-31T00:00:00Z")
			if err != nil || got.NeedsUpdate {
				t.Fatalf("offered a downgrade or duplicate %+v, %v", got, err)
			}
		})
	}
	for _, tc := range []struct {
		name   string
		change func(*Release)
	}{
		{name: "missing desktop asset", change: func(r *Release) { r.Assets = r.Assets[:3] }},
		{name: "wrong project", change: func(r *Release) {
			for i := range r.Assets {
				a := &r.Assets[i]
				a.BrowserDownloadURL = strings.ReplaceAll(a.BrowserDownloadURL, "Zoinen", "unxed")
			}
		}},
		{name: "invalid date", change: func(r *Release) { r.TagName = "v2026.12.32" }},
		{name: "prerelease", change: func(r *Release) { r.Prerelease = true }},
		{name: "draft", change: func(r *Release) { r.Draft = true }},
	} {
		t.Run(tc.name, func(t *testing.T) {
			bad := qtReleaseFixture()
			tc.change(&bad)
			if _, err := qtCandidate(bad, Build{}, ""); err == nil {
				t.Fatal("accepted invalid Qt release")
			}
		})
	}
}

func TestQtDownloadChecksDigest(t *testing.T) {
	oldOS, oldArch := CurrentOS, CurrentArch
	CurrentOS, CurrentArch = "windows", "amd64"
	t.Cleanup(func() { CurrentOS, CurrentArch = oldOS, oldArch })
	got, err := qtCandidate(qtReleaseFixture(), Build{}, "")
	if err != nil {
		t.Fatal(err)
	}
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = w.Write([]byte(strings.TrimPrefix(r.URL.Path, "/")))
	}))
	defer server.Close()
	got.DownloadURL = server.URL + "/broken"
	if data, err := got.Download(t.Context(), func(int) {}); err == nil || data != nil {
		t.Fatal("accepted damaged archive")
	}
	got.DownloadURL = server.URL + "/archive"
	if _, err := got.Download(t.Context(), func(int) {}); err != nil {
		t.Fatal(err)
	}
}
