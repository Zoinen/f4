//go:build !windows

package panel

// Local listings already include stat metadata on these platforms.
type panelModeReader struct{}

func (*FileSystemPanel) stopPanelModeReader()                                        {}
func (*FileSystemPanel) requestPanelModeMetadata(semanticPagedEntrySource, int, int) {}
