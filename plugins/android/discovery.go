package androidfs

import (
	"context"
	"errors"
	"fmt"
	"net"
	"os"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/unxed/f4/internal/config/devicenames"
	"github.com/unxed/f4/vfs"
)

type adbEndpoint struct{ network, address string }

func parseServerSocket(spec string) (adbEndpoint, error) {
	kind, value, _ := strings.Cut(spec, ":")
	switch kind {
	case "localfilesystem", "localabstract":
		if value != "" {
			if kind == "localabstract" {
				value = "@" + value
			}
			return adbEndpoint{"unix", value}, nil
		}
	case "tcp":
		host, port, err := net.SplitHostPort(value)
		if err != nil {
			host = ""
			port = value
		}
		n, err := strconv.ParseUint(port, 10, 16)
		if err == nil && n != 0 {
			if host == "" || host == "localhost" || host == "0.0.0.0" {
				host = "127.0.0.1"
			}
			if host == "::" {
				host = "::1"
			}
			return adbEndpoint{"tcp", net.JoinHostPort(host, strconv.Itoa(int(n)))}, nil
		}
	}
	return adbEndpoint{}, fmt.Errorf("unsupported ADB server socket %q", spec)
}

func configuredServer() (adbEndpoint, error) {
	if spec := os.Getenv("ADB_SERVER_SOCKET"); spec != "" {
		return parseServerSocket(spec)
	}
	host := os.Getenv("ANDROID_ADB_SERVER_ADDRESS")
	port := os.Getenv("ANDROID_ADB_SERVER_PORT")
	if port == "" {
		port = "5037"
	}
	return parseServerSocket("tcp:" + net.JoinHostPort(host, port))
}

func (e adbEndpoint) local() bool {
	if e.network == "unix" {
		return true
	}
	host, _, _ := net.SplitHostPort(e.address)
	return net.ParseIP(host).IsLoopback()
}

// adb's fork-server and foreground server both advertise their listener with -L.
func processEndpoints(output string) []adbEndpoint {
	var endpoints []adbEndpoint
	for _, line := range strings.Split(output, "\n") {
		// Split at the first option to preserve executable paths containing spaces.
		executable, args, ok := strings.Cut(strings.TrimSpace(line), " -")
		if !ok {
			continue
		}
		path := strings.ReplaceAll(strings.Trim(executable, "\""), "\\", "/")
		name := path[strings.LastIndex(path, "/")+1:]
		if name != "adb" && !strings.EqualFold(name, "adb.exe") {
			continue
		}
		fields := strings.Fields("-" + args)
		var socket, port string
		isServer := false
		for i := 0; i < len(fields); i++ {
			switch fields[i] {
			case "-L", "-P":
				if i+1 < len(fields) {
					if fields[i] == "-L" {
						socket = fields[i+1]
					} else {
						port = fields[i+1]
					}
					i++
				}
			case "fork-server", "server", "nodaemon":
				isServer = true
			}
		}
		if !isServer {
			continue
		}
		if socket == "" && port != "" {
			socket = "tcp:" + port
		}
		endpoint, err := parseServerSocket(socket)
		if err == nil && endpoint.local() {
			endpoints = append(endpoints, endpoint)
		}
	}
	sort.Slice(endpoints, func(i, j int) bool { return endpoints[i].address < endpoints[j].address })
	return endpoints
}

type serverDiscovery struct {
	names    devicenames.Store
	identify func(context.Context, DeviceInfo) string
	discover func(context.Context) []adbEndpoint
	mu       sync.Mutex
	plugins  map[adbEndpoint]*Plugin
}

func NewPlugin() *Plugin {
	d := &serverDiscovery{discover: runningADBServers, names: devicenames.New(vfs.CustomConfigDir, "android-device-names.json"), identify: deviceIdentity, plugins: make(map[adbEndpoint]*Plugin)}
	open := func(ctx context.Context, parent vfs.VFS, device DeviceInfo) (vfs.VFS, error) {
		if device.owner == nil {
			return nil, ErrNoDeviceOpener
		}
		return device.owner.Opener.OpenDevice(ctx, parent, device)
	}
	return &Plugin{Source: d, Opener: DeviceOpenerFunc(open), closer: d, info: newDeviceInfoService(nil)}
}

func (d *serverDiscovery) plugin(e adbEndpoint, primary bool) *Plugin {
	d.mu.Lock()
	defer d.mu.Unlock()
	if p := d.plugins[e]; p != nil {
		return p
	}
	server := NewServer(WithADBAddress(e.address))
	server.network = e.network
	server.passive = !primary || !e.local()
	// Authorization recovery must operate on the daemon which owns the device.
	server.restartServer = func(ctx context.Context, path string) error {
		if !e.local() {
			return errors.New("authorization recovery requires a local ADB server")
		}
		spec := "tcp:" + e.address
		if e.network == "unix" {
			spec = "localfilesystem:" + e.address
			if strings.HasPrefix(e.address, "@") {
				spec = "localabstract:" + e.address[1:]
			}
		}
		return restartADBAt(ctx, path, []string{"-L", spec})
	}
	p := pluginForServer(server)
	d.plugins[e] = p
	return p
}

func (d *serverDiscovery) ListDevices(ctx context.Context) ([]DeviceInfo, error) {
	primary, err := configuredServer()
	if err != nil {
		return nil, err
	}
	probe, cancel := context.WithTimeout(ctx, 2*time.Second)
	endpoints := append([]adbEndpoint{primary}, d.discover(probe)...)
	cancel()
	seen := make(map[adbEndpoint]bool)
	positions := make(map[string]int)
	var devices []DeviceInfo
	var failures []error
	responded := false
	for _, e := range endpoints {
		if seen[e] {
			continue
		}
		seen[e] = true
		p := d.plugin(e, e == primary)
		query, cancel := context.WithTimeout(ctx, 3*time.Second)
		list, err := p.Source.ListDevices(query)
		cancel()
		if ctx.Err() != nil {
			return nil, ctx.Err()
		}
		if err != nil {
			failures = append(failures, fmt.Errorf("%s: %w", e.address, err))
			continue
		}
		responded = true
		for _, device := range list {
			device.owner = p
			if i, ok := positions[device.Serial]; ok {
				if devices[i].State != DeviceStateOnline && device.State == DeviceStateOnline {
					devices[i] = device
				}
			} else {
				positions[device.Serial] = len(devices)
				devices = append(devices, device)
			}
		}
	}
	if !responded {
		return nil, errors.Join(failures...)
	}
	names, err := d.names.Read()
	if err != nil {
		return nil, fmt.Errorf("android: read device names: %w", err)
	}
	byIdentity := make(map[string]bool)
	unique := devices[:0]
	for _, device := range devices {
		device.identity = d.identify(ctx, device)
		if device.identity != "" {
			if byIdentity[device.identity] {
				continue
			}
			byIdentity[device.identity] = true
			device.nickname = names[device.identity]
		}
		unique = append(unique, device)
	}
	return unique, ctx.Err()
}

// RefreshDiscovery is the explicit recovery action on the manager. A normal
// listing never restarts ADB, and an active transport suppresses recovery.
func (d *serverDiscovery) RefreshDiscovery(ctx context.Context) error {
	devices, err := d.ListDevices(ctx)
	if err != nil || len(devices) > 0 {
		return err
	}
	primary, err := configuredServer()
	if err != nil || !primary.local() {
		return err
	}
	source := d.plugin(primary, true).Source.(serverDeviceSource)
	return source.server.RefreshDiscovery(ctx)
}

func (d *serverDiscovery) Close() error {
	d.mu.Lock()
	defer d.mu.Unlock()
	var errs []error
	for _, p := range d.plugins {
		errs = append(errs, p.Close())
	}
	clear(d.plugins)
	return errors.Join(errs...)
}
