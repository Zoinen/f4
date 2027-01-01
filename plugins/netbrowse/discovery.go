package netbrowse

import (
	"sync"
	"time"

	"github.com/unxed/f4/vfs"
)

// Send the two local discovery requests concurrently. Neither service
// requires a connection to an SMB server or any credentials.
var discoverHosts = func() []string {
	const wait = 1200 * time.Millisecond
	bonjour := make(chan []string, 1)
	go func() { bonjour <- mdnsDiscover(wait) }()
	windows := wsdComputers(wait)
	return mergeHosts(windows, <-bonjour)
}

const discoveryTTL = 2 * time.Minute

var discovery = struct {
	sync.Mutex
	at     time.Time
	hosts  []string
	labels map[string]string
}{}

// Keep the endpoints separate from display labels. In particular an
// advertised name must never redirect a saved login to another address.
func discoveredHosts() ([]string, map[string]string) {
	discovery.Lock()
	defer discovery.Unlock()
	ttl := discoveryTTL
	if len(discovery.hosts) == 0 {
		ttl = 5 * time.Second
	}
	if discovery.at.IsZero() || time.Since(discovery.at) > ttl {
		hosts := discoverHosts()
		if saved, ok := vfs.FindURIProvider("smb://").(interface{ SavedSMBHosts() []string }); ok {
			for _, host := range saved.SavedSMBHosts() {
				if validSMBEndpoint(host) {
					hosts = append(hosts, host)
				}
			}
		}
		discovery.hosts = mergeHosts(nil, hosts)
		discovery.labels = computerNames(discovery.hosts)
		discovery.at = time.Now()
	}
	return discovery.hosts, discovery.labels
}
