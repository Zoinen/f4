package plughost

import "context"

// The Qt overlay supplies the Office renderer. Plain Go builds advertise
// neither document previews nor a dependency on the renderer.
var officeThumbnailRenderer func(context.Context, string, []byte) ([]byte, error)
