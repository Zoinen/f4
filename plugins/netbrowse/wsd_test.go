package netbrowse

import (
	"net"
	"os"
	"strings"
	"testing"
	"time"
)

func TestWSDComputerReply(t *testing.T) {
	id := "urn:uuid:abc"
	msg := `<s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope" xmlns:w="urn:wsd">
	<s:Header><RelatesTo>urn:uuid:abc</RelatesTo></s:Header>
	<s:Body><w:ProbeMatches><w:ProbeMatch><w:Types>wsdp:Device pub:Computer</w:Types>
	<w:XAddrs>http://untrusted/</w:XAddrs></w:ProbeMatch></w:ProbeMatches></s:Body></s:Envelope>`
	if !computerReply([]byte(msg), id) || computerReply([]byte(msg), "other") ||
		computerReply([]byte(strings.Replace(msg, "Computer", "Printer", 1)), id) ||
		computerReply([]byte(msg[:len(msg)/2]), id) {
		t.Fatal("expected only a complete, matching computer reply")
	}
}

func TestWSDSilentNetworkRetriesOnce(t *testing.T) {
	c, err := net.ListenUDP("udp4", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	defer c.Close()
	attempts := 0
	hosts := computerResponses(c, nil, "no-reply", 20*time.Millisecond, func() { attempts++ })
	if attempts != 2 || len(hosts) != 0 {
		t.Fatalf("got %d probes and %d responses", attempts, len(hosts))
	}
}

func TestLiveWSD(t *testing.T) {
	host := os.Getenv("F4_TEST_WSD_HOST")
	if host == "" {
		t.Skip("set F4_TEST_WSD_HOST to a computer advertising WS-Discovery")
	}
	ips, err := net.LookupIP(host)
	if err != nil {
		t.Fatal(err)
	}
	found := wsdComputers(1500 * time.Millisecond)
	t.Logf("received replies from %d computers", len(found))
	for _, ip := range ips {
		for _, address := range found {
			if ip.String() == address {
				return
			}
		}
	}
	t.Fatal("no WS-Discovery response from requested host")
}
