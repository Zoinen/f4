package panel

import (
	"github.com/unxed/f4/internal/semantic"
	"github.com/unxed/vtui"
)

// Quick View presentation requests never mutate the source panel's cursor.
// The native host owns its preferences; these fields last only for this frame.
func (pf *PanelsFrame) handleQuickViewPresentation(action map[string]any) bool {
	name := semantic.String(action["action"])
	if name == "quickView.configure" {
		if semantic.String(action["target"]) != vtui.SemanticID(pf) {
			return false
		}
		pf.quickViewNativeImages = semantic.Bool(action["nativeImages"])
		// Compatibility contract: hosts that have not sent nativeVideos retain
		// the historical text/provider fallback for video files.
		pf.quickViewNativeVideos = semantic.Bool(action["nativeVideos"])
		for _, alt := range pf.AltPanels {
			if q, ok := alt.(*QuickViewPanel); ok {
				q.setNativeMedia(pf.quickViewNativeImages,
					pf.quickViewNativeVideos)
			}
		}
		return true
	}
	for _, alt := range pf.AltPanels {
		q, ok := alt.(*QuickViewPanel)
		if !ok || semantic.String(action["target"]) != vtui.SemanticID(q) {
			continue
		}
		return q.applyPreviewRequest(action)
	}
	return false
}

func (q *QuickViewPanel) setNativeImages(native bool) {
	q.setNativeMedia(native, q.nativeVideos)
}

func (q *QuickViewPanel) setNativeVideos(native bool) {
	q.setNativeMedia(q.nativeImages, native)
}

func (q *QuickViewPanel) setNativeMedia(images, videos bool) {
	if q.nativeImages == images && q.nativeVideos == videos {
		return
	}
	q.nativeImages = images
	q.nativeVideos = videos
	q.cacheValid = false
	q.imageLoadGen++
	q.imageSurf = nil
	q.clearSemanticImage()
	vtui.DebugLog("QUICKVIEW: native images=%v videos=%v", images, videos)
}

func (q *QuickViewPanel) applyPreviewRequest(action map[string]any) bool {
	if q.src == nil || q.src.Vfs == nil ||
		semantic.String(action["sourcePanelId"]) != vtui.SemanticID(q.src) ||
		semantic.Int64(action["catalogRevision"]) != q.src.catalogRevision {
		return false
	}
	generation := semantic.Int64(action["generation"])
	if generation <= q.previewRequestGeneration {
		return false
	}
	entryID := semantic.String(action["entryId"])
	entryIndex := -1
	if entryID != "" {
		var ok bool
		entryIndex, ok = q.src.semanticEntryIndex(action)
		if !ok {
			return false
		}
	}
	q.previewRequestGeneration = generation
	q.previewEntryID = entryID
	q.previewEntryIndex = entryIndex
	q.previewCatalogRevision = q.src.catalogRevision
	q.previewCursorIndex = q.src.GetCursorIndex()
	q.prepareSelection()
	vtui.DebugLog("[FIX:quick-view-hover] preview generation=%d index=%d entry=%q", generation, entryIndex, entryID)
	return true
}

func (q *QuickViewPanel) previewIndex() int {
	index := q.src.GetCursorIndex()
	if q.previewEntryID == "" {
		return index
	}
	if q.previewCatalogRevision != q.src.catalogRevision || index != q.previewCursorIndex {
		q.previewEntryID = ""
		return index
	}
	// Paged catalogs have no complete ID map. Reuse the resolved position
	// as a hint so the live row is still checked against the stable ID.
	preview, ok := q.src.semanticEntryIndex(map[string]any{
		"entryId": q.previewEntryID, "catalogRevision": q.previewCatalogRevision,
		"index": q.previewEntryIndex,
	})
	if !ok {
		q.previewEntryID = ""
		return index
	}
	q.previewEntryIndex = preview
	return preview
}
