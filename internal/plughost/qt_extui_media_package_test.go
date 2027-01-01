package plughost

import (
	"archive/tar"
	"archive/zip"
	"bytes"
	"context"
	"errors"
	"fmt"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

func TestAPKIconMediaRequest(t *testing.T) {
	var buf bytes.Buffer
	w := zip.NewWriter(&buf)
	f, err := w.Create("res/mipmap-xxxhdpi/ic_launcher.png")
	if err != nil {
		t.Fatal(err)
	}
	pixels := []byte("\x89PNG\r\n\x1a\nartwork")
	if _, err := f.Write(pixels); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	checkPackageIconRequest(t, "Sample.ApK", "apkIcon", buf.Bytes(), pixels)
}

func TestIPKIconMediaRequest(t *testing.T) {
	var data bytes.Buffer
	w := tar.NewWriter(&data)
	pixels := []byte("\x89PNG\r\n\x1a\nartwork")
	if err := w.WriteHeader(&tar.Header{Name: "./usr/palm/applications/app/icon.png", Size: int64(len(pixels))}); err != nil {
		t.Fatal(err)
	}
	if _, err := w.Write(pixels); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	header := fmt.Sprintf("!<arch>\n%-48s%-10d\x60\n", "data.tar/", data.Len())
	checkPackageIconRequest(t, "Sample.IpK", "packageIcon", append([]byte(header), data.Bytes()...), pixels)
}

func checkPackageIconRequest(t *testing.T, name, op string, data, pixels []byte) {
	t.Helper()
	server, err := newExtUiMediaServer()
	if err != nil {
		t.Fatal(err)
	}
	defer server.Close()
	fs := newCountingMediaVFS(data)
	fs.item.Name = name
	desc := registerCountingMediaSource(t, server.broker, fs)
	if fs.openCount != 0 {
		t.Fatal("listing opened a package")
	}
	conn := dialExtUiMediaTestServer(t, server)
	if err := extUiMediaSendMessage(conn, map[string]any{
		"type": "request", "requestId": "icon-1", "op": op, "resourceId": desc.ResourceID,
	}); err != nil {
		t.Fatal(err)
	}
	reply, err := extUiMediaReadMessage(conn)
	if err != nil || !ExtUiBool(reply, "ok") {
		t.Fatalf("icon request: %v, %v", reply, err)
	}
	layers, ok := reply["entries"].([]any)
	if !ok || len(layers) != 1 {
		t.Fatalf("icon payload: %#v", reply)
	}
	layer := layers[0].(map[string]any)
	if layer["format"] != "png" || !bytes.Equal(layer["data"].([]byte), pixels) {
		t.Fatalf("unexpected icon: %#v", layer)
	}
	server.broker.CommitPanel("panel-1", 2, nil)
	if _, err := server.broker.packageIcon(t.Context(), desc.ResourceID); !errors.Is(err, errMediaUnknownResource) {
		t.Fatalf("retired package source: %v", err)
	}
}

func TestPackageIconMediaCancellationAndCost(t *testing.T) {
	broker, err := NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer broker.Close()
	fs := newCountingMediaVFS(make([]byte, 1024))
	fs.item.Name = "app.apk"
	fs.profile = vfs.ReadAccessMaterializeOnce
	desc := registerCountingMediaSource(t, broker, fs)
	if layers, err := broker.packageIcon(t.Context(), desc.ResourceID); err != nil || len(layers) != 0 || fs.openCount != 0 {
		t.Fatal("materialized a package for an icon")
	}
	fs = newCountingMediaVFS(make([]byte, 1024))
	fs.item.Name = "other.ipk"
	fs.item.Revision = "new"
	fs.gate = make(chan struct{})
	fs.started = make(chan struct{})
	desc = registerCountingMediaSource(t, broker, fs)
	ctx, cancel := context.WithTimeout(t.Context(), 3*time.Second)
	defer cancel()
	done := make(chan error, 1)
	go func() { _, err := broker.packageIcon(ctx, desc.ResourceID); done <- err }()
	select {
	case <-fs.started:
		cancel()
	case <-ctx.Done():
		t.Fatal("read did not start")
	}
	select {
	case err := <-done:
		if !errors.Is(err, context.Canceled) {
			t.Fatalf("cancel: %v", err)
		}
	case <-time.After(time.Second):
		t.Fatal("package read did not stop")
	}
}
