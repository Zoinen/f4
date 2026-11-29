package plughost

import (
	"context"
	"fmt"
	"time"

	"github.com/unxed/f4/internal/config"
	"github.com/unxed/f4/sdk/f4plugin"
	"github.com/unxed/f4/sdk/f4rpc"
	"github.com/unxed/f4/vfs"
	"github.com/unxed/ffibridge"
	"github.com/unxed/vtinput"
	"github.com/unxed/vtui"
	msgpack "github.com/vmihailenco/msgpack/v5"
)

// pluginInitTimeout bounds the Plugin.Init handshake. A plugin that never
// answers must not hang f4's startup: a subprocess can be launched but broken,
// and a wasm module can be perfectly valid and simply never speak. It is a
// variable so tests need not wait it out.
var pluginInitTimeout = 15 * time.Second

// startPluginSession brings a transport's session up: it installs the shared
// host methods, starts serving, asks the plugin what it provides and registers
// its drives.
//
// Everything a transport does once it has a pair of byte streams lives here,
// so adding a transport is a matter of producing those streams and nothing
// else.
func startPluginSession(sess *f4rpc.Session, api vfs.HostAPI, name string, bridge *ffibridge.Bridge, onServeExit func(error)) (vfs.Registration, error) {
	driveAPI := api
	if intercepted, ok := api.(*extractedURIHost); ok {
		// Preserve optional command/panel/settings capabilities for RPC too;
		// only drive registration belongs to the deferred URI decorator.
		api = intercepted.HostAPI
	}
	registrations := &PluginSessionRegistrations{}
	back := newUIGuard(sess)
	sess.OnError = func(err error) {
		vtui.DebugLog("RPC Plugin %q: %v", name, err)
	}
	for method, handler := range newHostMethods(api, back, name, bridge) {
		sess.Register(method, handler)
	}

	go func() {
		err := sess.Serve()
		registrations.Unregister()
		if onServeExit != nil {
			onServeExit(err)
		}
	}()

	var res PluginInitResponse
	done := make(chan error, 1)
	go func() {
		done <- sess.Call("Plugin.Init", nil, &res)
	}()

	select {
	case err := <-done:
		if err != nil {
			registrations.Unregister()
			return nil, fmt.Errorf("Plugin.Init failed: %w", err)
		}
	case <-time.After(pluginInitTimeout):
		registrations.Unregister()
		return nil, fmt.Errorf("Plugin.Init timed out after %s", pluginInitTimeout)
	}

	if err := RegisterRPCPluginCommands(api, back, name, res.Commands, registrations); err != nil {
		registrations.Unregister()
		return nil, err
	}
	if err := RegisterRPCPluginPanels(api, back, name, res.Panels, registrations); err != nil {
		registrations.Unregister()
		return nil, err
	}
	for _, drive := range res.Drives {
		driveName := drive // closure capture
		driveAPI.RegisterDrive(driveName, func() vfs.VFS {
			return NewRPCVFS(back, driveName)
		})
	}
	return registrations, nil
}

// PluginTransport is the one call shape every plugin transport implements.
// Out of process it is a MessagePack request over a pipe; embedded it is a
// direct dispatch into an interpreter. Everything above this interface, the
// VFS proxy and the host API included, is written once and works for both.
type PluginTransport interface {
	Call(method string, params any, result any) error
}

// newHostMethods builds the host side of the F4-RPC surface: the methods a
// plugin may call on f4.
//
// back is how the host reaches the plugin, for the calls that are answers to
// something the plugin asked for (a hotkey it registered, a progress task it
// started). Keeping it an interface is what makes this set of methods shared
// between transports instead of copied per transport.
func newHostMethods(api vfs.HostAPI, back PluginTransport, name string, bridge *ffibridge.Bridge) map[string]f4rpc.Handler {
	methods := make(map[string]f4rpc.Handler)
	// A transport that cannot reach native code on its own gets the host's
	// FFI over the same protocol. A subprocess passes nil: it can dlopen
	// perfectly well by itself and has no need of a proxy.
	if bridge != nil {
		for method, handler := range newFFIHostMethods(bridge, back) {
			methods[method] = handler
		}
	}

	methods["Host.Log"] = func(data msgpack.RawMessage) (any, error) {
		var msg string
		msgpack.Unmarshal(data, &msg)
		api.Log(msg)
		return nil, nil
	}

	methods["Host.Message"] = func(data msgpack.RawMessage) (any, error) {
		var msg string
		msgpack.Unmarshal(data, &msg)
		api.Message(msg)
		return nil, nil
	}

	methods["Host.GetVersion"] = func(data msgpack.RawMessage) (any, error) {
		return api.GetVersion(), nil
	}
	// Host.Language is the interface language for a plugin that localizes its
	// own dialogs and messages (f4#272): the codes to try in order, the
	// interface language first, then its fallback, then "en". The language can
	// change while f4 runs, so a plugin asks when it builds a text, not once.
	methods["Host.Language"] = func(data msgpack.RawMessage) (any, error) {
		return pluginCommandLanguageCandidates(), nil
	}
	methods["Host.RunAction"] = func(data msgpack.RawMessage) (any, error) {
		var req string
		msgpack.Unmarshal(data, &req)
		return api.RunAction(req), nil
	}

	methods["Host.RegisterHighlighter"] = func(data msgpack.RawMessage) (any, error) {
		api.RegisterHighlighter(&rpcHighlighterProvider{transport: back, name: name})
		return nil, nil
	}

	methods["Host.RegisterGlobalHotkey"] = func(data msgpack.RawMessage) (any, error) {
		var req HotkeyReq
		msgpack.Unmarshal(data, &req)
		api.RegisterGlobalHotkey(req.VK, vtinput.ControlKeyState(req.Mods), func(app vfs.App) {
			_ = back.Call("Plugin.OnHotkey", req, nil)
		})
		return nil, nil
	}

	// State of the progress task currently owned by this plugin.
	var taskUpdate func(string, int)
	var taskCtx context.Context
	var taskAnchor vtui.Frame

	methods["Host.RunProgressTask"] = func(data msgpack.RawMessage) (any, error) {
		var req ProgressTaskReq
		msgpack.Unmarshal(data, &req)
		vtui.FrameManager.PostTask(func() {
			app := currentApp()
			if app == nil {
				return
			}

			app.RunProgressTask(req.Title, req.StartMsg, req.Forked, func(ctx context.Context, update func(msg string, percent int)) error {
				taskUpdate = update
				taskCtx = ctx
				taskAnchor = vtui.FrameManager.GetTopFrame()
				return back.Call("Plugin.OnProgressTask", nil, nil)
			}, func(err error) {
				taskUpdate = nil
				taskCtx = nil
				taskAnchor = nil
			})
		})
		return nil, nil
	}

	methods["Host.UpdateProgress"] = func(data msgpack.RawMessage) (any, error) {
		var req ProgressUpdateReq
		msgpack.Unmarshal(data, &req)
		if taskUpdate != nil {
			taskUpdate(req.Msg, req.Percent)
		}
		return nil, nil
	}

	methods["Host.IsProgressCancelled"] = func(data msgpack.RawMessage) (any, error) {
		if taskCtx != nil {
			return taskCtx.Err() != nil, nil
		}
		return false, nil
	}

	methods["Host.AskOverwrite"] = func(data msgpack.RawMessage) (any, error) {
		var req AskOverwriteReq
		msgpack.Unmarshal(data, &req)
		ctx := taskCtx
		if ctx == nil {
			ctx = context.Background()
		}
		if App == nil {
			return AskOverwriteRes{}, nil
		}
		choice, remember := App.AskOverwrite(ctx, req.Path, req.Src, req.Dst, taskAnchor)
		return AskOverwriteRes{Choice: choice, Remember: remember}, nil
	}

	methods["Host.AskError"] = func(data msgpack.RawMessage) (any, error) {
		var req AskErrorReq
		msgpack.Unmarshal(data, &req)
		ctx := taskCtx
		if ctx == nil {
			ctx = context.Background()
		}
		if App == nil {
			return 0, nil
		}
		return App.AskError(ctx, req.Op, fmt.Errorf("%s", req.Err), taskAnchor), nil
	}

	methods["Host.GetProfile"] = func(msgpack.RawMessage) (any, error) {
		return f4plugin.ProfileInfo{Dir: config.GetF4ConfigDir(), Portable: config.IsPortableProfile()}, nil
	}
	methods["Host.Prompt"] = func(data msgpack.RawMessage) (any, error) { return rpcPrompt(back, data) }

	methods["Host.InputBox"] = func(data msgpack.RawMessage) (any, error) {
		var req InputBoxReq
		msgpack.Unmarshal(data, &req)
		if uiBlockedFor(back) {
			return nil, errUIBlocked
		}
		resChan := make(chan string, 1)
		vtui.FrameManager.PostTask(func() {
			vtui.InputBox(req.Title, req.Prompt, req.Default, func(s string) {
				resChan <- s
			})
		})
		return <-resChan, nil
	}

	methods["Host.Menu"] = func(data msgpack.RawMessage) (any, error) {
		var req MenuReq
		msgpack.Unmarshal(data, &req)
		if uiBlockedFor(back) {
			return nil, errUIBlocked
		}
		resChan := make(chan int, 1)
		vtui.FrameManager.PostTask(func() {
			if app := currentApp(); app != nil {
				app.Menu(req.Title, req.Items, func(idx int) { resChan <- idx })
			} else {
				resChan <- -1
			}
		})
		return <-resChan, nil
	}

	return methods
}

type rpcHighlighterProvider struct {
	transport PluginTransport
	name      string
}

func (r *rpcHighlighterProvider) Name() string           { return r.name }
func (r *rpcHighlighterProvider) Match(f, c string) bool { return true }
func (r *rpcHighlighterProvider) Create(f, c string) vtui.Highlighter {
	return &rpcHighlighter{transport: r.transport}
}

type rpcHighlighter struct {
	transport PluginTransport
}

func (h *rpcHighlighter) Highlight(line string, prev any, base uint64) ([]uint64, any) {
	var res HighlightRes
	err := h.transport.Call("VFS.Highlight", HighlightReq{Line: line, Prev: prev, Base: base}, &res)
	if err != nil {
		return nil, nil
	}
	return res.Attrs, res.Next
}
