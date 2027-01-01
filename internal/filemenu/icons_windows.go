package filemenu

import (
	"encoding/base64"
	"unsafe"

	"github.com/unxed/f4/internal/winshell"
	"github.com/zzl/go-win32api/v2/win32"
)

// Only use bitmaps returned by the existing menu query. In particular never
// ask an extension to draw a callback bitmap or resolve an executable icon.
// Handles are borrowed and may be reused as soon as this menu is destroyed.
type menuBitmaps struct {
	remaining int
	copied    map[win32.HBITMAP]string
}

func (b *menuBitmaps) read(info win32.MENUITEMINFOW) string {
	handle := info.HbmpItem
	if handle == 0 {
		// Some extensions use the checkmark slot for their application logo.
		handle = info.HbmpUnchecked
		if info.FState&win32.MFS_CHECKED != 0 {
			handle = info.HbmpChecked
		}
	}
	if handle <= win32.HBMMENU_POPUP_MINIMIZE || handle == win32.HBMMENU_CALLBACK || b.remaining <= 0 {
		return ""
	}
	icon, ok := b.copied[handle]
	if !ok {
		icon = copyMenuBitmap(handle, b.remaining)
		b.copied[handle] = icon
	}
	// Repeated bitmaps also consume space in the bounded helper reply.
	if len(icon) > b.remaining {
		return ""
	}
	b.remaining -= len(icon)
	return icon
}

func copyMenuBitmap(handle win32.HBITMAP, budget int) string {
	var bm win32.BITMAP
	if win32.GetObjectW(win32.HGDIOBJ(handle), int32(unsafe.Sizeof(bm)), unsafe.Pointer(&bm)) == 0 {
		return ""
	}
	w, h := bm.BmWidth, bm.BmHeight
	const prefix = "shell-rgba:"
	if w < 1 || h < 1 || w > 64 || h > 64 || len(prefix)+base64.RawURLEncoding.EncodedLen(2+int(w*h)*4) > budget {
		return ""
	}
	pixels, err := winshell.BitmapRGBA(handle, w, h)
	if err != nil {
		return ""
	}
	// Width and height in bytes followed by top-down, premultiplied RGBA.
	// The Qt image provider can scale this directly without PNG compression.
	raw := make([]byte, 2+len(pixels))
	raw[0], raw[1] = byte(w), byte(h)
	copy(raw[2:], pixels)
	return prefix + base64.RawURLEncoding.EncodeToString(raw)
}
