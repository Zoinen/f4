package plughost

import (
	"bytes"
	"context"
	"errors"
	"sync/atomic"
	"testing"
	"time"

	"github.com/unxed/f4/vfs"
)

func TestOfficePanelThumbnail(t *testing.T) {
	original := officeThumbnailRenderer
	defer func() { officeThumbnailRenderer = original }()
	doc := bytes.Repeat([]byte{123}, extUiMediaMaxRangeSize+1)
	officeThumbnailRenderer = func(ctx context.Context, name string, data []byte) ([]byte, error) {
		if name != "Document.DOC" || !bytes.Equal(doc, data) {
			return nil, errors.New("wrong document")
		}
		return []byte("page"), ctx.Err()
	}
	server, err := newExtUiMediaServer()
	if err != nil {
		t.Fatal(err)
	}
	defer server.Close()
	fs := newCountingMediaVFS(doc)
	fs.item.Name = "Document.DOC"
	desc := registerCountingMediaSource(t, server.broker, fs)
	if fs.openCount != 0 {
		t.Fatal("listing rendered a page")
	}
	conn := dialExtUiMediaTestServer(t, server)
	defer conn.Close()
	err = extUiMediaSendMessage(conn, map[string]any{"type": "request", "op": "officeThumbnail",
		"requestId": "preview", "resourceId": desc.ResourceID})
	if err != nil {
		t.Fatal(err)
	}
	reply, err := extUiMediaReadMessage(conn)
	if err != nil || !ExtUiBool(reply, "ok") || !bytes.Equal(reply["data"].([]byte), []byte("page")) {
		t.Fatalf("thumbnail response: %v, %v", reply, err)
	}
	server.broker.CommitPanel("panel-1", 2, nil)
	if _, err := server.broker.officeThumbnail(t.Context(), desc.ResourceID); !errors.Is(err, errMediaUnknownResource) {
		t.Fatal("rendered a retired resource")
	}
	fs = newCountingMediaVFS(doc)
	fs.item.Name = "remote.docx"
	fs.profile = vfs.ReadAccessMaterializeOnce
	desc = registerCountingMediaSource(t, server.broker, fs)
	if _, err := server.broker.officeThumbnail(t.Context(), desc.ResourceID); err == nil || fs.openCount != 0 {
		t.Fatal("materialized a remote document")
	}
}

func TestOfficeWireAndLifetime(t *testing.T) {
	server, err := newExtUiMediaServer()
	if err != nil {
		t.Fatal(err)
	}
	defer server.Close()
	conn := dialExtUiMediaTestServer(t, server)
	defer conn.Close()
	payload := bytes.Repeat([]byte{0x41}, extUiMediaMaxRangeSize+37)
	closed := make(chan struct{})
	var renders atomic.Int32
	id, release := server.broker.RegisterDocument(func(ctx context.Context, q string) ([]byte, error) {
		renders.Add(1)
		if q != "page:0" {
			return nil, errors.New("bad query")
		}
		return payload, ctx.Err()
	}, func() { close(closed) })
	defer release()
	call := func(id, q string, offset int) map[string]any {
		t.Helper()
		err := extUiMediaSendMessage(conn, map[string]any{"type": "request", "op": "office", "requestId": "office-test",
			"resourceId": id, "query": q, "offset": offset})
		if err != nil {
			t.Fatal(err)
		}
		m, err := extUiMediaReadMessage(conn)
		if err != nil {
			t.Fatal(err)
		}
		return m
	}
	if ExtUiBool(call("other", "page:0", 0), "ok") {
		t.Fatal("read an unregistered document")
	}
	m := call(id, "page:0", 0)
	if !ExtUiBool(m, "ok") || ExtUiInt(m, "size") != len(payload) {
		t.Fatalf("first chunk: %v", m["error"])
	}
	if !bytes.Equal(m["data"].([]byte), payload[:extUiMediaMaxRangeSize]) {
		t.Fatal("wrong first chunk")
	}
	if ExtUiBool(call(id, "page:1", extUiMediaMaxRangeSize), "ok") {
		t.Fatal("mixed different queries")
	}
	m = call(id, "page:0", extUiMediaMaxRangeSize)
	if !ExtUiBool(m, "ok") || !bytes.Equal(m["data"].([]byte), payload[extUiMediaMaxRangeSize:]) || renders.Load() != 1 {
		t.Fatal("chunking rerendered or corrupted the response")
	}
	release()
	if ExtUiBool(call(id, "page:0", 0), "ok") {
		t.Fatal("read a closed document")
	}
	select {
	case <-closed:
	case <-time.After(2 * time.Second):
		t.Fatal("document leaked")
	}
}

func TestOfficeClosingCancelsRendering(t *testing.T) {
	b, err := NewExtUiMediaBroker()
	if err != nil {
		t.Fatal(err)
	}
	defer b.Close()
	started := make(chan struct{})
	done := make(chan error, 1)
	id, release := b.RegisterDocument(func(ctx context.Context, _ string) ([]byte, error) {
		close(started)
		<-ctx.Done()
		return nil, ctx.Err()
	}, func() {})
	go func() {
		_, _, err := b.officeChunk(t.Context(), id, "page:0", 0)
		done <- err
	}()
	<-started
	release()
	select {
	case err := <-done:
		if !errors.Is(err, context.Canceled) {
			t.Fatalf("cancel returned %v", err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("render was left running")
	}
}
