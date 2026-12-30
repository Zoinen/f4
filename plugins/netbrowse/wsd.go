package netbrowse

import (
	"encoding/xml"
	"errors"
	"net"
	"os"
	"strings"
	"time"

	"github.com/google/uuid"
	"golang.org/x/net/ipv4"
)

// Windows Function Discovery and Samba's wsdd publish computers via
// WS-Discovery, even when the server doesn't advertise _smb._tcp.
func computerProbe(id string) []byte {
	return []byte(`<s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope"
 xmlns:a="http://schemas.xmlsoap.org/ws/2004/08/addressing"
 xmlns:d="http://schemas.xmlsoap.org/ws/2005/04/discovery"
 xmlns:p="http://schemas.xmlsoap.org/ws/2006/02/devprof">
<s:Header><a:To>urn:schemas-xmlsoap-org:ws:2005:04:discovery</a:To>
<a:Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</a:Action>
<a:MessageID>` + id + `</a:MessageID></s:Header>
<s:Body><d:Probe><d:Types>p:Device</d:Types></d:Probe></s:Body></s:Envelope>`)
}

// Only use the sender address of a matching computer reply. Never follow
// metadata URLs or use a host supplied by the message for SMB authentication.
func computerReply(data []byte, id string) bool {
	var reply struct {
		RelatesTo string   `xml:"Header>RelatesTo"`
		Types     []string `xml:"Body>ProbeMatches>ProbeMatch>Types"`
	}
	if xml.Unmarshal(data, &reply) != nil || strings.TrimSpace(reply.RelatesTo) != id {
		return false
	}
	for _, types := range reply.Types {
		for _, t := range strings.Fields(types) {
			if t == "Computer" || strings.HasSuffix(t, ":Computer") {
				return true
			}
		}
	}
	return false
}

func wsdComputers(wait time.Duration) []string {
	interfaces, err := net.Interfaces()
	if err != nil {
		return nil
	}
	c, err := net.ListenUDP("udp4", nil)
	if err != nil {
		return nil
	}
	defer c.Close()
	p := ipv4.NewPacketConn(c)
	if p.SetMulticastTTL(1) != nil {
		return nil
	}
	id := uuid.New().URN()
	query := computerProbe(id)
	dst := &net.UDPAddr{IP: net.IPv4(239, 255, 255, 250), Port: 3702}
	var locals []*net.IPNet
	var links []net.Interface
	for _, iface := range interfaces {
		if iface.Flags&net.FlagUp == 0 || iface.Flags&net.FlagMulticast == 0 ||
			iface.Flags&(net.FlagLoopback|net.FlagPointToPoint) != 0 {
			continue
		}
		addrs, _ := iface.Addrs()
		for _, addr := range addrs {
			if subnet, ok := addr.(*net.IPNet); ok && subnet.IP.To4() != nil {
				links = append(links, iface)
				locals = append(locals, subnet)
				break
			}
		}
	}
	if len(locals) == 0 {
		return nil
	}
	send := func() {
		for i := range links {
			if p.SetMulticastInterface(&links[i]) == nil {
				_, _ = c.WriteToUDP(query, dst)
			}
		}
	}
	return computerResponses(c, locals, id, wait, send)
}

func computerResponses(c *net.UDPConn, locals []*net.IPNet, id string, wait time.Duration, send func()) []string {
	start := time.Now()
	if c.SetDeadline(start.Add(wait/2)) != nil {
		return nil
	}
	send()
	seen := make(map[string]bool)
	var hosts []string
	buf := make([]byte, 16384)
	first := true
	for len(hosts) < 128 {
		n, from, err := c.ReadFromUDP(buf)
		if err != nil {
			// Retry a lost multicast once on the same socket. Keep
			// listening for late responses within the original budget.
			if first && errors.Is(err, os.ErrDeadlineExceeded) && c.SetDeadline(start.Add(wait)) == nil {
				first = false
				if len(hosts) == 0 {
					send()
				}
				continue
			}
			break
		}
		host := from.IP.String()
		if seen[host] || !from.IP.IsGlobalUnicast() {
			continue
		}
		for _, subnet := range locals {
			if subnet.Contains(from.IP) && !subnet.IP.Equal(from.IP) && computerReply(buf[:n], id) {
				seen[host] = true
				hosts = append(hosts, host)
				break
			}
		}
	}
	return hosts
}
