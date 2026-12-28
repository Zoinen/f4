//go:build windows

package vtui

import (
	"runtime"
	"slices"
	"testing"
	"unsafe"

	"github.com/unxed/vtinput"
	"golang.org/x/sys/windows"
)

func loadedKeyboardLayouts(t *testing.T) []uintptr {
	t.Helper()
	list := user32.NewProc("GetKeyboardLayoutList")
	n, _, err := list.Call(0, 0)
	if n == 0 {
		t.Fatalf("count keyboard layouts: %v", err)
	}
	layouts := make([]uintptr, n)
	n, _, err = list.Call(n, uintptr(unsafe.Pointer(&layouts[0])))
	if n == 0 {
		t.Fatalf("list keyboard layouts: %v", err)
	}
	return layouts[:n]
}

func TestGUIKeyTranslationWindowsLayouts(t *testing.T) {
	if !textProbeSupported {
		t.Skip("non-mutating translation requires Windows 10 build 14393")
	}
	load := user32.NewProc("LoadKeyboardLayoutW")
	activate := user32.NewProc("ActivateKeyboardLayout")
	unload := user32.NewProc("UnloadKeyboardLayout")
	for _, tc := range []struct {
		name, layout string
		vk           uint16
		mods         vtinput.ControlKeyState
		want         int
	}{
		{"GermanAt", "00000407", vtinput.VK_Q, vtinput.LeftCtrlPressed | vtinput.RightAltPressed, 1},
		{"GermanEuro", "00000407", vtinput.VK_E, vtinput.LeftCtrlPressed | vtinput.RightAltPressed, 1},
		{"PolishUpperA", "00000415", vtinput.VK_A, vtinput.LeftCtrlPressed | vtinput.RightAltPressed | vtinput.ShiftPressed, 1},
		{"GermanTilde", "00000407", vtinput.VK_OEM_PLUS, vtinput.LeftCtrlPressed | vtinput.RightAltPressed, 1},
		{"InternationalTildeDeadKey", "00020409", vtinput.VK_OEM_3, vtinput.ShiftPressed, -1},
		{"OrdinaryAltCharacter", "00000407", vtinput.VK_Q, vtinput.LeftAltPressed, 1},
		{"CtrlAltNoText", "00000407", vtinput.VK_F, vtinput.LeftCtrlPressed | vtinput.RightAltPressed, 0},
	} {
		t.Run(tc.name, func(t *testing.T) {
			runtime.LockOSThread()
			defer runtime.UnlockOSThread()
			original, _, _ := textGetKeyboardLayout.Call(0)
			if original == 0 {
				t.Fatal("cannot determine original keyboard layout")
			}
			before := loadedKeyboardLayouts(t)
			klid, err := windows.UTF16PtrFromString(tc.layout)
			if err != nil {
				t.Fatal(err)
			}
			layout, _, _ := load.Call(uintptr(unsafe.Pointer(klid)), 0)
			if layout == 0 {
				t.Skipf("layout %s unavailable", tc.layout)
			}
			// Loading a layout can change the whole desktop's layout list.
			// Restore this thread first, and never unload a user's existing layout.
			owned := layout != original && !slices.Contains(before, layout)
			defer func() {
				if ok, _, err := activate.Call(original, 0); ok == 0 {
					t.Errorf("restore keyboard layout: %v", err)
				}
				if owned {
					if ok, _, err := unload.Call(layout); ok == 0 {
						t.Errorf("unload layout %s: %v", tc.layout, err)
					}
				}
				if slices.Contains(loadedKeyboardLayouts(t), layout) != slices.Contains(before, layout) {
					t.Errorf("test changed availability of layout %s", tc.layout)
				}
			}()
			if result, _, _ := activate.Call(layout, 0); result == 0 {
				t.Skip("cannot activate test thread layout")
			}
			// Repeating a non-mutating probe must not consume/advance a dead key.
			for range 2 {
				if got := guiKeyTranslation(tc.vk, 0, tc.mods); got != tc.want {
					t.Fatalf("translation = %d, want %d", got, tc.want)
				}
			}
		})
	}
}
