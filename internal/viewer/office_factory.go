package viewer

import "context"

// The Qt workspace supplies this factory via qt/office/overlay.json. Keeping
// Ivy in its own module lets terminal and legacy builds stay on Go 1.26.
var officeFactory func(string, []byte) (func(context.Context, string) ([]byte, error), func())
