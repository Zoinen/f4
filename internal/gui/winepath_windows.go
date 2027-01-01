//go:build windows && (amd64 || arm64)

package gui

import (
	"github.com/unxed/vtui"
	"sync"
	"syscall"
	"unsafe"
)

// Wine is the only thing that knows how the prefix maps drives onto the
// file system, and it exports that knowledge from ntdll for exactly this
// purpose. Guessing instead is what breaks drag and drop: "Z:\" is merely
// the usual spelling of "/", and a payload can just as well arrive as
// "C:\users\...", or through "D:" that the user pointed at /mnt/data
// himself, or as "\\?\unix\..." when no drive covers the file at all. A
// string rule can enumerate the spellings it has seen; only Wine knows the
// mapping.
//
// Both exports are cdecl. That only matters on 32-bit x86, where the
// caller cleans the stack and syscall.LazyProc does not; on the amd64 and
// arm64 builds this file is limited to there is one convention and the
// distinction disappears. On real Windows the exports are absent, Find
// fails, and every function here reports false so the caller keeps its own
// handling.
var (
	ntdllDLL                = syscall.NewLazyDLL("ntdll.dll")
	procWineGetUnixFileName = ntdllDLL.NewProc("wine_get_unix_file_name")
	procWineGetDosFileName  = ntdllDLL.NewProc("wine_get_dos_file_name")

	kernel32DLL        = syscall.NewLazyDLL("kernel32.dll")
	procGetProcessHeap = kernel32DLL.NewProc("GetProcessHeap")
	procHeapFree       = kernel32DLL.NewProc("HeapFree")
)

// logWinePathSupport says once whether the exports are actually there. A
// path that Wine did not translate still usually comes out looking right,
// because the string fallback covers the common Z: spelling -- so without
// this line a log cannot distinguish "Wine answered" from "Wine was never
// asked", and those want opposite fixes.
var logWinePathSupportOnce sync.Once

func logWinePathSupport() {
	logWinePathSupportOnce.Do(func() {
		toUnix := procWineGetUnixFileName.Find()
		toDos := procWineGetDosFileName.Find()
		vtui.DebugLog("WINEPATH: ntdll!wine_get_unix_file_name available=%v (%v), ntdll!wine_get_dos_file_name available=%v (%v)",
			toUnix == nil, toUnix, toDos == nil, toDos)
	})
}

// HostUnixPath translates a DOS path into the POSIX path it names. The
// second result is false when the translation is unavailable -- on real
// Windows, or for a path no drive covers.
func HostUnixPath(dos string) (string, bool) {
	logWinePathSupport()
	if dos == "" || procWineGetUnixFileName.Find() != nil {
		return "", false
	}
	in, err := syscall.UTF16PtrFromString(dos)
	if err != nil {
		return "", false
	}
	out, _, _ := procWineGetUnixFileName.Call(uintptr(unsafe.Pointer(in)))
	if out == 0 {
		return "", false
	}
	defer freeProcessHeap(out)
	return stringFromCString(out), true
}

// HostDosPath is the other direction: the DOS path a Wine application can
// open, for a POSIX path we already hold.
func HostDosPath(unix string) (string, bool) {
	logWinePathSupport()
	if unix == "" || procWineGetDosFileName.Find() != nil {
		return "", false
	}
	in, err := syscall.BytePtrFromString(unix)
	if err != nil {
		return "", false
	}
	out, _, _ := procWineGetDosFileName.Call(uintptr(unsafe.Pointer(in)))
	if out == 0 {
		return "", false
	}
	defer freeProcessHeap(out)
	return stringFromWideCString(out), true
}

// freeProcessHeap releases a buffer Wine allocated for us. Both exports
// hand back memory from the process heap and leave freeing it to the
// caller.
func freeProcessHeap(p uintptr) {
	if p == 0 {
		return
	}
	heap, _, _ := procGetProcessHeap.Call()
	if heap == 0 {
		return
	}
	procHeapFree.Call(heap, 0, p)
}

// stringFromCString reads a NUL-terminated byte string. Wine returns unix
// paths in UTF-8, which is what Go strings already hold.
//
// The address Wine returned becomes a pointer once, and each step from it
// is unsafe.Add. checkptr, which -race turns on, has no origin for a
// pointer made from a uintptr and stops the process when a step from it
// lands in Go memory, which is what the test hands in; the memory this
// reads is Wine's, so the two readers are exempted the way the FFI
// libraries exempt their own foreign-pointer helpers.
//
//go:nocheckptr
func stringFromCString(p uintptr) string {
	base := unsafe.Pointer(p)
	var b []byte
	for i := 0; i < 32*1024; i++ {
		c := *(*byte)(unsafe.Add(base, i))
		if c == 0 {
			break
		}
		b = append(b, c)
	}
	return string(b)
}

// stringFromWideCString reads a NUL-terminated UTF-16 string, stepping
// the way stringFromCString does and exempted for the same reason.
//
//go:nocheckptr
func stringFromWideCString(p uintptr) string {
	base := unsafe.Pointer(p)
	var u []uint16
	for i := 0; i < 32*1024; i++ {
		c := *(*uint16)(unsafe.Add(base, i*2))
		if c == 0 {
			break
		}
		u = append(u, c)
	}
	return syscall.UTF16ToString(u)
}
