package extui

import (
	"encoding/binary"
	"hash/fnv"
	"strconv"
)

const (
	Schema       = "app"
	SceneVersion = 4
)

type M = map[string]any

// Scene является корневым объектом для экспорта состояния f4
type Scene struct {
	Revision             uint64
	Width                int
	Height               int
	ActiveScreen         int
	WorkspaceCount       int
	WorkspaceTabs        M
	Presentation         string
	QmlIconSet           string
	FileGroupIconCatalog string
	Shell                *ShellModel
	MenuBar              *MenuModel
	KeyBar               *KeyBarModel
	Toast                *ToastModel
	Dialogs              []DialogModel
	Menus                []MenuModel
	Surface              *SurfaceModel
	OperationsQueue      *OperationsQueueModel
	Legacy               M
}

type ShellModel struct {
	HidePanelPathBar bool
	ID               string
	Title            string
	Mode             string
	ActivePanel      int
	ShowPanels       bool
	ShowLeftPanel    bool
	ShowRightPanel   bool
	Wide             bool
	WidePanel        int
	PanelLayout      PanelLayoutModel
	ShowKeyBar       bool
	TerminalBusy     bool
	TerminalActive   bool
	MacroRecording   bool
	Fallback         bool
	FallbackReason   string
	Panels           []PanelModel
	InfoPanels       []InfoPanelModel
	TreePanels       []TreePanelModel
	QuickViews       []QuickViewModel
	CommandLine      *CommandLineModel
	Terminal         *TerminalModel

	GalleryPageLabels M
}

// PanelLayoutModel is the small, presentation-independent part of commander
// geometry. SplitColumn is the first column owned by the right panel. The
// bottom insets describe rows exposed beneath each panel for the terminal.
// Keeping this in the shell header lets native frontends reproduce a saved
// layout without receiving either panel's file catalog.
type PanelLayoutModel struct {
	Columns              int
	SplitColumn          int
	LeftBottomInsetRows  int
	RightBottomInsetRows int
}

// TreePanelModel contains the expanded directory rows in display order.
type TreePanelModel struct {
	ID     string
	Side   int
	Active bool
	Title  string
	Cursor int
	Rows   []TreeRowModel
}

type TreeRowModel struct {
	Name, Path           string
	Depth                int
	Expandable, Expanded bool
}

type InfoPanelModel struct {
	ID         string
	Side       int
	Active     bool
	Title      string
	BottomHint string
	Rows       []InfoPanelRowModel
}

type InfoPanelRowModel struct {
	Kind      string
	Label     string
	Value     string
	Percent   int
	TotalText string
	UsedText  string
	FreeText  string
}

// QuickViewModel is the embedded Ctrl+Q panel.  Its chrome and source
// identity live beside a regular bounded SurfaceModel so native frontends can
// reuse the same smooth-scrolling viewport as Viewer and Editor without
// mistaking the preview for a standalone document frame.
type QuickViewModel struct {
	SourcePanelID     string
	EntryID           string
	CatalogRevision   int64
	PreviewGeneration int64
	ImageRenderer     string
	ID                string
	Side              int
	SourceSide        int
	Active            bool
	Title             string
	BottomHint        string
	ContentKey        string
	Name              string
	Path              string
	SizeText          string
	PreviewKind       string
	Label             string
	Error             string
	Loading           bool
	Wrap              bool
	HeaderRows        []TextRowModel
	ImageSource       string
	ImageWidth        int
	ImageHeight       int
	Surface           SurfaceModel
}

type PanelGroupModel struct {
	Key, Title        string
	StartIndex, Count int
}

type PanelModel struct {
	PathIcon            string
	CanGoBack           bool
	CanGoForward        bool
	CanGoUp             bool
	UseSortGroups       bool
	SelectedFiles       int
	SelectedDirectories int
	TotalFiles          int
	TotalDirectories    int
	DiskTotalSpace      uint64
	FreeSpace           uint64
	FreeSpaceKnown      bool
	SymlinkTarget       string
	StatusText          string

	ID                    string
	Side                  int
	Active                bool
	Path                  string
	Title                 string
	ViewMode              string
	ShowFileInfo          bool
	GalleryLayoutMode     string
	GalleryColumnCount    int
	GalleryDensity        int
	GalleryDensities      map[string]int
	GalleryLayoutRevision int64
	SourceKind            string
	DropAllowed           bool
	PreviewCapable        bool
	CatalogRevision       int64
	SelectionRevision     int64
	// MetadataDeferred means Entries contains only the interactive catalog
	// identity.  Expensive filesystem/display metadata is fetched separately
	// with the exact CatalogRevision and MetadataRevision advertised here.
	MetadataDeferred bool
	MetadataRevision int64
	// CatalogRowsDeferred means Entries is a bounded, absolute-indexed window
	// into TotalCount. Native clients keep a sparse model and request only
	// ranges which enter the viewport.
	CatalogRowsDeferred bool
	// CatalogDelta maps unchanged rows from baseCatalogRevision. It travels
	// with a catalog transaction, never in a row-free state_update.
	CatalogDelta           M
	HighlightRevision      int64
	HighlightStyles        map[string]HighlightStyleModel
	CursorEntryID          string
	CursorRevealRevision   int64
	GroupBy                string
	GroupReverse           bool
	GroupFoldersSeparately bool
	// GroupsDeferred means Groups contains no partial catalog. Native peers
	// must request the bounded group pages and install them as one snapshot.
	GroupsDeferred bool
	GroupTotal     int
	DisplayTop     int
	Groups         []PanelGroupModel
	SortMode       string
	SortReverse    bool
	// SortAscending is the effective direction displayed by native panels.
	// SortReverse alone is ambiguous for restored time/size modes.
	SortAscending          bool
	SeparateFileExtensions bool
	Cursor                 int
	Loading                bool
	CatalogProvisional     bool
	FastFind               bool
	FastFindNoMatch        bool
	FastFindText           string
	FastFindMatchColor     string
	FastFindMatches        map[string]FastFindMatchModel
	SelectedCount          int
	SelectedSize           int64
	TotalCount             int
	TotalSize              int64
	Top                    int
	GalleryColumns         []PanelColumnModel
	FileFieldDescriptors   []FileFieldDescriptor
	FileFieldSort          string
	GroupFileField         string
	FileFieldFilters       []FileFieldFilterModel
	FileFieldFilterAny     bool
	FileFieldPendingCount  int
	Entries                []FileEntryModel
}

// FastFindMatchModel identifies the contiguous rune span painted by f4's
// quick-search matcher for one stable catalog entry.
type FastFindMatchModel struct {
	Start  int
	Length int
}

type FileFieldFilterModel struct {
	FieldID   string
	Operation string
	Value     string
}

func (f FileFieldFilterModel) ToMap() M {
	return M{"fieldId": f.FieldID, "operation": f.Operation, "value": f.Value}
}

type PanelColumnModel struct {
	ID        string
	Role      string
	Index     int
	Title     string
	Width     int
	AutoWidth bool
	Alignment string
	SortMode  string
	Sortable  bool
	// PresetField identifies a formatted file-panel mode cell, independent
	// of the user's editable Details columns and media metadata.
	PresetField   string
	StripeFields  []string
	Percent       bool
	Mark          bool
	UppercaseDirs bool
}

type FileEntryModel struct {
	Index            int
	EntryID          string
	Name             string
	DisplayBaseName  string
	DisplayExtension string
	DisplayFields    M
	Path             string
	LocalPath        string
	Size             int64
	SizeText         string
	IsDir            bool
	IsUp             bool
	IsHidden         bool
	IsExecutable     bool
	IsImage          bool
	// NativeFileIcon allows only a direct local file's artwork request
	// to carry its path and version before deferred metadata arrives.
	NativeFileIcon bool
	// ThumbnailKind selects a native preview for non-images. "video" renders
	// a contact sheet and "text" renders the beginning of a Markdown or TXT file.
	ThumbnailKind      string
	Selected           bool
	SizeCalculated     bool
	MTime              string
	MTimeNanos         int64
	Version            string
	Source             *ImageSourceModel
	DirectorySource    *DirectorySourceModel
	Mode               string
	HighlightStyleID   string
	FileFields         map[string]FileFieldValue
	FileFieldsComplete bool
}

// DirectorySourceModel grants bounded enumeration of one observed VFS folder.
type DirectorySourceModel struct {
	ResourceID string
	SourceKey  string
	Version    string
}

func (s DirectorySourceModel) ToMap() M {
	return M{"resourceId": s.ResourceID, "sourceKey": s.SourceKey, "version": s.Version}
}

// ImageSourceModel is an opaque, broker-backed source descriptor. Native
// frontends use ResourceID only on the separately authenticated media channel;
// SourceKey and Version identify reusable derived artifacts.
type ImageSourceModel struct {
	ResourceID      string
	SourceKey       string
	Version         string
	VersionStrength string
	Size            int64
	SizeKnown       bool
	AccessProfile   string
	StorageClass    string
	Generation      int64
}

func (s ImageSourceModel) ToMap() M {
	return M{
		"resourceId":      s.ResourceID,
		"sourceKey":       s.SourceKey,
		"version":         s.Version,
		"versionStrength": s.VersionStrength,
		"size":            s.Size,
		"sizeKnown":       s.SizeKnown,
		"accessProfile":   s.AccessProfile,
		"storageClass":    s.StorageClass,
		"generation":      s.Generation,
	}
}

// FileEntryMetadataModel is the deferred, revision-bound portion of a file
// catalog row consumed by the native gallery. EntryID and Index join it back
// to the minimal row in PanelModel; identity/type fields already carried by
// that base row are deliberately not repeated here.
type FileEntryMetadataModel struct {
	Index            int
	EntryID          string
	LocalPath        string
	Size             int64
	SizeText         string
	DisplayFields    M
	MTime            string
	MTimeNanos       int64
	Mode             string
	HighlightStyleID string
}

// PanelCatalogMetadataModel is one bounded response to a frontend pull.  All
// chunks for a catalog share the same revisions; Final marks the last chunk.
type PanelCatalogMetadataModel struct {
	PanelID           string
	Path              string
	CatalogRevision   int64
	MetadataRevision  int64
	HighlightRevision int64
	Offset            int
	Limit             int
	Total             int
	TotalSize         int64
	Final             bool
	Entries           []FileEntryMetadataModel
	HighlightStyles   map[string]HighlightStyleModel
}

// PanelCatalogRowsModel is a bounded page of the current immutable catalog.
// Index values in Entries are absolute and must fall in [Offset, Offset+Limit).
type PanelCatalogRowsModel struct {
	PanelID         string
	Path            string
	CatalogRevision int64
	Offset          int
	Limit           int
	Total           int
	Entries         []FileEntryModel
	HighlightStyles map[string]HighlightStyleModel
}

// PanelGroupPageModel is a bounded page of the immutable group index. Group
// offsets are absolute source-entry indexes; the page offset addresses the
// group ordinal, not a file row.
type PanelGroupPageModel struct {
	PanelID         string
	Path            string
	CatalogRevision int64
	Offset          int
	Limit           int
	Total           int
	Groups          []PanelGroupModel
}

type HighlightGroupModel struct {
	ID   string
	Name string
}

type HighlightColorPatchModel struct {
	Foreground         string
	Background         string
	FileNameForeground string `json:",omitempty"`
}

type HighlightStyleModel struct {
	TintIcon   *bool  `json:",omitempty"`
	IconSource string `json:",omitempty"`
	// IconChoices is optional. Older clients can keep using Icon/IconKey.
	IconChoices map[string]HighlightIconChoiceModel `json:",omitempty"`
	Groups      []HighlightGroupModel
	Marker      string
	// IconKey is the presentation-neutral name of an icon supplied by the
	// embedding shell (for example "folder-up").  Icon remains available for
	// genuinely external/custom URLs; bundled host resource paths must not be
	// required by reusable renderers.
	IconKey        string
	Icon           string
	Normal         HighlightColorPatchModel
	Selected       HighlightColorPatchModel
	Cursor         HighlightColorPatchModel
	SelectedCursor HighlightColorPatchModel
}

type HighlightIconChoiceModel struct {
	Order                int
	Kind, Value, GroupID string
	OverrideNative       bool
}

type CommandLineModel struct {
	ID      string
	Visible bool
	Focused bool
	CanUndo bool
	CanRedo bool
	// OwnsNavigation routes panel navigation keys to the command line even when empty.
	OwnsNavigation    bool
	AutoHide          bool
	Multiline         bool
	WordWrap          bool
	Prompt            string
	PromptRuns        []RunModel
	Text              string
	Empty             bool
	Runs              []RunModel
	InputX            int
	CursorPrefixRuns  []RunModel
	CursorX           int
	CursorPosition    int
	SelectionStart    int
	SelectionEnd      int
	BlockSelection    bool
	BlockAnchorRow    int
	BlockAnchorColumn int
	BlockFocusRow     int
	BlockFocusColumn  int
	CursorVisible     bool
	CursorShape       string
}

// TerminalSearchMatch locates a match in visual rows and terminal cell columns.
type TerminalSearchMatch struct {
	Sequence    uint64
	StartRow    int
	StartColumn int
	EndRow      int
	EndColumn   int
}

type TerminalModel struct {
	ID                    string
	Title                 string
	Columns               int
	DefaultBackground     string
	Visible               bool
	Focused               bool
	AltScreen             bool
	Busy                  bool
	FollowTail            bool
	CursorX               int
	CursorY               int
	CursorAbsoluteRow     int64
	CursorVisible         bool
	CursorShape           string
	MouseTrackingMode     int
	SelectionEnabled      bool
	SelectionActiveStart  int64
	SelectionActiveOffset int
	DocumentKey           string
	ScrollAction          string
	ScrollUnit            string
	WindowStart           int64
	WindowEnd             int64
	ViewportStart         int64
	ViewportSpan          int64
	ContentStart          int64 // First content row; leading screen padding keeps its absolute IDs.
	ContentExtent         int64
	ContentExtentKnown    bool
	ViewportRow           int
	ViewportRows          int
	WindowGeneration      uint64
	WindowContentKey      string
	SearchMatch           *TerminalSearchMatch
	Rows                  []TextRowModel
	WindowRows            []TextRowModel
}

// CaretModel carries a secondary editor caret and its independent selection.
type CaretModel struct {
	CursorAbsoluteRow     int64
	CursorAbsoluteColumn  int
	Selection             bool
	SelectionAnchorRow    int64
	SelectionAnchorColumn int
}

func CaretsToMaps(carets []CaretModel) []map[string]any {
	result := make([]map[string]any, 0, len(carets))
	for _, c := range carets {
		result = append(result, map[string]any{"cursorAbsoluteRow": c.CursorAbsoluteRow,
			"cursorAbsoluteColumn": c.CursorAbsoluteColumn, "selection": c.Selection,
			"selectionAnchorRow": c.SelectionAnchorRow, "selectionAnchorColumn": c.SelectionAnchorColumn})
	}
	return result
}

// ViewerModeModel is a direct choice for the current file, independent of
// the modifier shortcuts advertised by its key bar.
type ViewerModeModel struct {
	ID, Text, Icon string
}

type SurfaceModel struct {
	SecondaryCarets   []CaretModel
	ID                string
	Kind              string
	DefaultBackground string
	Title             string
	Path              string
	// LocalPath is the optional native filesystem path for this document.
	// Virtual/search VFSes provide it when their result can be decoded directly
	// by the native frontend; remote documents intentionally leave it empty.
	LocalPath   string
	BaseName    string
	Mode        string
	ViewerModes []ViewerModeModel
	// A non-nil source selects formatted Markdown for a viewer or a live
	// preview beside an editor. An empty document is still a preview.
	MarkdownSource *string
	MarkdownAnchor string
	OfficeCommand  string
	OfficeSequence int
	// TopBarLeft and TopBarRight are the already-localized status strings
	// rendered by the console viewer/editor bar. Native surfaces use Path for
	// an ordinary standalone document caption, while retaining TopBarLeft for
	// explicit generated-buffer titles and as a compatibility fallback.
	// TopBarRight remains the shared status presentation.
	TopBarLeft  string
	TopBarRight string
	// IconColor is the normal file-highlighter foreground for this document.
	// An empty value means that the native frontend should use its ordinary
	// file-icon color.
	IconColor            string
	FileStyle            *HighlightStyleModel
	Busy                 bool
	Dirty                bool
	Saving               bool
	HexMode              bool
	DecodeMode           bool
	WrapMode             bool
	WordWrap             bool
	Overtype             bool
	TopOffset            int64
	Size                 int64
	CursorLine           int
	CursorPos            int
	CursorVisualRow      int
	CursorVisualColumn   int
	CursorVisible        bool
	CursorShape          string
	CursorAbsoluteColumn int
	ScrollTop            int
	ScrollLeft           int
	// DocumentKey changes when the content represented by a persistent native
	// viewport changes. ScrollAction names the semantic action used to request
	// another bounded window.
	DocumentKey  string
	ScrollAction string
	// ScrollUnit describes the absolute coordinate space used by the bounded
	// semantic text window: "bytes" for Viewer and "rows" for Editor.
	ScrollUnit              string
	WindowStart             int64
	WindowEnd               int64
	ViewportStart           int64
	ViewportSpan            int64
	ContentExtent           int64
	ContentExtentKnown      bool
	ViewportRow             int
	ViewportRows            int
	CursorAbsoluteRow       int64
	WindowGeneration        uint64
	WindowRequestGeneration uint64
	// Native document layout negotiation is independent of the console grid.
	ViewportColumns  int
	GeometryRevision uint64
	LayoutRevision   uint64
	LayoutPending    bool
	LoadError        string
	// WindowContentKey fingerprints every row and styled run in WindowRows.
	// Native renderers use it to avoid re-serializing a multi-megabyte model
	// merely to discover that an unrelated scene update left the window intact.
	WindowContentKey      string
	PointerReleaseID      *string
	Selection             bool
	SelectionAnchorRow    int64
	SelectionAnchorColumn int
	SelectionForeground   string
	OccurrenceBackground  string `json:",omitempty"`
	SelectionBackground   string
	SelectionBold         bool
	SelectionUnderline    bool
	SelectionStrikeout    bool
	Autocomplete          M
	Rows                  []TextRowModel
	WindowRows            []TextRowModel
}

// OperationsQueueModel is the native representation of the background
// operations workspace.  It deliberately exposes only the operations that
// exist in the terminal UI: selecting a row, opening its details, cancelling
// a cancellable task and clearing terminal tasks.
type OperationsQueueModel struct {
	ID              string
	Title           string
	Selected        int
	SelectedTaskID  int
	Top             int
	WorkspaceIndex  int
	WorkspaceNumber int
	TabID           string
	ActiveCount     int
	QueuedCount     int
	RunningCount    int
	CompletedCount  int
	ErrorCount      int
	CancelledCount  int
	HasActive       bool
	CanClear        bool
	CanClose        bool
	CancelText      string
	ClearText       string
	EmptyText       string
	DetailsText     string
	Columns         []OperationsQueueColumnModel
	Items           []OperationsQueueItemModel
}

type OperationsQueueColumnModel struct {
	ID        string
	Title     string
	Width     int
	Alignment string
}

type OperationsQueueItemModel struct {
	ID              string
	TaskID          int
	Index           int
	Type            string
	Description     string
	State           string
	StateClass      string
	Action          string
	CurrentFile     string
	DisplayText     string
	CurrentProgress int
	Progress        int
	TotalText       string
	Elapsed         string
	ETA             string
	Speed           string
	Error           string
	Cancellable     bool
	Pausable        bool
	Resumable       bool
	HasDetails      bool
	Terminal        bool
	Active          bool
	CancelPrompt    string
}

type TextRowModel struct {
	Index              int
	VisualRow          int
	LogicalLine        int
	Offset             int64
	EndOffset          int64
	DisplayColumn      int `json:"-"`
	VisualWidth        int
	HasVisualWidth     bool
	Text               string
	Runs               []RunModel
	OccurrenceText     string     `json:",omitempty"`
	OccurrenceStart    int        `json:",omitempty"`
	OccurrenceColumns  []int      `json:",omitempty"`
	OccurrenceBaseRuns []RunModel `json:",omitempty"`
	HasLogicalRowSpan  bool
	LogicalRowStart    int
	LogicalRowEnd      int
	CommandSeparator   string `json:",omitempty"`
	// ContentKey identifies the rendered contents of one absolute document
	// row. It deliberately excludes Index, which is local to a moving bounded
	// window, so native views can retain an overlapping delegate while that
	// window slides around it.
	ContentKey string
}

type RunModel struct {
	Text       string
	Attr       uint64
	Foreground string
	Background string
	Bold       bool
	Underline  bool
	Strikeout  bool
}

type MenuModel struct {
	// StackOrder is the one-based position in the shared menu/dialog frame stack.
	// Zero means the sender did not provide stacking information.
	StackOrder   int
	ID           string
	Role         string
	Title        string
	Active       bool
	Selected     int
	OwnerID      string
	Presentation string
	ParentID     string
	AnchorIndex  int
	Items        []MenuItemModel
	Legacy       M
}

type MenuItemModel struct {
	Details    map[string]string
	Index      int
	ID         string
	Text       string
	RawText    string
	Hotkey     string
	Icon       string
	IconColor  string
	Shortcut   string
	Command    int
	Separator  bool
	Header     bool
	Disabled   bool
	Checked    bool
	HasSubmenu bool
	Items      []MenuItemModel
	Legacy     M
}

type KeyBarModel struct {
	ID       string
	Visible  bool
	Modifier string
	Items    []KeyBarItemModel
	Popup    bool
	X, Y     int
	W, H     int
	// Deprecated: put all popup actions in Items. Older callers can still
	// supply Shortcuts alongside their twelve function-key slots.
	Shortcuts []KeyBarShortcut
}

// KeyBarShortcut is the non-function-key descriptor used by older clients.
// Deprecated: use KeyBarItemModel.
type KeyBarShortcut struct {
	Key, Label, Icon, Shortcut string
	VK, Ch, Mods               int
}

type KeyBarItemModel struct {
	Disabled     bool
	ShortcutHint string // Alternate shortcuts for this action, formatted for display.
	Shortcut     string
	VK, Ch, Mods int
	Index        int
	Key          string
	Text         string
	Label        string
	Icon         string
	Alternatives []KeyBarAlternativeModel
}

// KeyBarAlternativeModel describes the same function-key slot under another
// modifier state. It is intentionally compact: the GUI can render a context
// menu without receiving another scene or the full command tree.
type KeyBarAlternativeModel struct {
	Modifier string
	Text     string
	Icon     string
	Disabled bool
}

type DialogModel struct {
	// IsWarning selects warning chrome independently of the localized title.
	IsWarning bool
	BodyIcon  string
	// StackOrder shares the same bottom-to-top frame order as MenuModel.
	StackOrder int
	// SettingsGlobal allows frontend pages only in the full Settings Center.
	SettingsGlobal bool
	// Layout selects an owner-declared native layout instead of terminal rows.
	Layout    string
	ID        string
	Kind      string
	Title     string
	Modal     bool
	Busy      bool
	Progress  int
	ShowClose bool
	Controls  []ControlModel
	KeyHints  []DialogKeyHint
	PaneSplit *DialogPaneSplit
	Legacy    M
}

// DialogPaneSplit describes two side-by-side panes in semantic column coordinates.
type DialogPaneSplit struct {
	X          int
	LeftTitle  string
	RightTitle string
	Active     string
}

// DialogKeyHint is a localized keyboard legend supplied by the dialog owner.
type DialogKeyHint struct {
	Key      string
	Text     string
	Action   string
	Icon     string
	Disabled bool
}

type ControlModel struct {
	// HorizontalAlignment carries explicit layout intent (currently "center").
	HorizontalAlignment string
	CanUndo             bool
	CanRedo             bool
	FileGroupSample     bool
	PreviewStyle        *HighlightStyleModel
	PreviewName         string
	PreviewCatalog      string
	PreviewDirectory    bool
	PreviewHidden       bool
	ColorMatrixCell     bool
	ColorPreview        *HighlightColorPatchModel
	FileGroupsOverview  bool
	// FullPage keeps an embedded table and its actions in the full Settings content area.
	FullPage      bool
	HeaderControl *ControlModel
	LayoutRole    string
	// HelpTiming optionally separates localized timing from a help paragraph.
	HelpTiming string
	FillWidth  bool
	// ExplainTarget identifies the owner of contextual help; hover never focuses it.
	ExplainTarget string
	DisabledItems []int
	// Scrollable groups expose full content in unscrolled character coordinates.
	// ScrollTop and ContentHeight use rows; each frontend lays them out in pixels.
	Scrollable    bool
	ScrollTop     int
	ContentHeight int
	Bordered      bool
	Dimmed        bool
	WrapText      bool
	ID            string
	Kind          string
	Visible       bool
	Focused       bool
	Disabled      bool
	Text          string
	Title         string
	Hotkey        string
	State         int
	ThreeState    bool
	Default       bool
	Password      bool
	Cursor        int
	Left          int
	Selected      []int
	Items         []string
	// ItemIcons contains optional Lucide names in list-item or table-row display
	// order. Empty entries have no icon; table icons precede the first cell.
	ItemIcons []string
	// ItemStates describes optional row decorations independently of row text.
	ItemStates []ListItemState
	Rows       []M
	Children   []ControlModel
	Legacy     M
}

type ListItemState struct {
	Checkable bool
	Checked   bool
	Dimmed    bool
}

type ToastModel struct {
	Message string
}

func (s Scene) ToMap() M {
	out := M{
		"type":         "scene",
		"schema":       Schema,
		"version":      SceneVersion,
		"width":        s.Width,
		"height":       s.Height,
		"activeScreen": s.ActiveScreen,
	}
	if s.Revision > 0 {
		out["revision"] = s.Revision
	}
	if s.Presentation != "" {
		out["presentation"] = s.Presentation
	}
	if s.QmlIconSet != "" {
		out["qmlIconSet"] = s.QmlIconSet
	}
	if s.FileGroupIconCatalog != "" {
		out["fileGroupIconCatalog"] = s.FileGroupIconCatalog
	}
	if s.WorkspaceCount > 0 {
		out["workspaceCount"] = s.WorkspaceCount
	}
	if s.WorkspaceTabs != nil {
		out["workspaceTabs"] = s.WorkspaceTabs
	}
	if s.Shell != nil {
		out["shell"] = s.Shell.ToMap()
	}
	if s.MenuBar != nil {
		out["menuBar"] = s.MenuBar.ToMap()
	}
	if s.KeyBar != nil {
		bar := s.KeyBar.ToMap()
		if s.KeyBar.Popup && s.KeyBar.H == 0 && s.Height > 0 {
			// Earlier SDK-generated scenes did not include bar geometry.
			bar["y"], bar["w"] = s.Height-1, s.Width
		}
		out["keyBar"] = bar
	}
	if s.Toast != nil {
		out["toast"] = M{"message": s.Toast.Message}
	}
	if len(s.Dialogs) > 0 {
		out["dialogs"] = dialogsToMaps(s.Dialogs)
	}
	if len(s.Menus) > 0 {
		out["menus"] = menusToMaps(s.Menus)
	}
	if s.Surface != nil {
		out["surface"] = s.Surface.ToMap()
	}
	if s.OperationsQueue != nil {
		out["operationsQueue"] = s.OperationsQueue.ToMap()
	}
	if s.Legacy != nil {
		out["legacy"] = s.Legacy
		if frames, ok := s.Legacy["frames"]; ok {
			out["frames"] = frames
		}
		if screens, ok := s.Legacy["screens"]; ok {
			out["screens"] = screens
		}
	}
	return out
}

func (s ShellModel) ToMap() M {
	out := M{
		"id":               s.ID,
		"kind":             "shell",
		"title":            s.Title,
		"mode":             s.Mode,
		"activePanel":      s.ActivePanel,
		"showPanels":       s.ShowPanels,
		"showLeftPanel":    s.ShowLeftPanel,
		"showRightPanel":   s.ShowRightPanel,
		"wide":             s.Wide,
		"panelLayout":      s.PanelLayout.ToMap(),
		"showKeyBar":       s.ShowKeyBar,
		"hidePanelPathBar": s.HidePanelPathBar,
		"terminalBusy":     s.TerminalBusy,
		"terminalActive":   s.TerminalActive,
		"macroRecording":   s.MacroRecording,
		"panels":           panelsToMaps(s.Panels),
	}
	if s.Wide {
		out["widePanel"] = s.WidePanel
	}
	if s.Fallback {
		out["fallback"] = true
		out["reason"] = s.FallbackReason
	}
	if len(s.TreePanels) > 0 {
		trees := make([]M, 0, len(s.TreePanels))
		for _, tree := range s.TreePanels {
			rows := make([]M, 0, len(tree.Rows))
			for _, row := range tree.Rows {
				rows = append(rows, M{"name": row.Name, "path": row.Path, "depth": row.Depth, "expandable": row.Expandable, "expanded": row.Expanded})
			}
			trees = append(trees, M{"id": tree.ID, "kind": "treePanel", "side": tree.Side, "title": tree.Title, "active": tree.Active, "cursor": tree.Cursor, "rows": rows})
		}
		out["treePanels"] = trees
	}
	if len(s.InfoPanels) > 0 {
		out["infoPanels"] = infoPanelsToMaps(s.InfoPanels)
	}
	if len(s.QuickViews) > 0 {
		out["quickViews"] = quickViewsToMaps(s.QuickViews)
	}
	if len(s.GalleryPageLabels) > 0 {
		out["galleryPageLabels"] = s.GalleryPageLabels
	}
	if s.CommandLine != nil {
		out["commandLine"] = s.CommandLine.ToMap()
	}
	if s.Terminal != nil {
		out["terminal"] = s.Terminal.ToMap()
	}
	return out
}

func (p PanelLayoutModel) ToMap() M {
	return M{
		"columns":              p.Columns,
		"splitColumn":          p.SplitColumn,
		"leftBottomInsetRows":  p.LeftBottomInsetRows,
		"rightBottomInsetRows": p.RightBottomInsetRows,
	}
}

func (p InfoPanelModel) ToMap() M {
	rows := make([]M, 0, len(p.Rows))
	for _, row := range p.Rows {
		node := M{
			"kind":  row.Kind,
			"label": row.Label,
			"value": row.Value,
		}
		if row.Kind == "usage" {
			node["percent"] = row.Percent
			node["totalText"] = row.TotalText
			node["usedText"] = row.UsedText
			node["freeText"] = row.FreeText
		}
		rows = append(rows, node)
	}
	return M{
		"id":         p.ID,
		"kind":       "infoPanel",
		"side":       p.Side,
		"active":     p.Active,
		"title":      p.Title,
		"bottomHint": p.BottomHint,
		"rows":       rows,
	}
}

func (q QuickViewModel) ToMap() M {
	return M{
		"sourcePanelId": q.SourcePanelID, "entryId": q.EntryID,
		"catalogRevision": q.CatalogRevision, "previewGeneration": q.PreviewGeneration,
		"imageRenderer": q.ImageRenderer,
		"id":            q.ID,
		"kind":          "quickViewPanel",
		"side":          q.Side,
		"sourceSide":    q.SourceSide,
		"active":        q.Active,
		"title":         q.Title,
		"bottomHint":    q.BottomHint,
		"contentKey":    q.ContentKey,
		"name":          q.Name,
		"path":          q.Path,
		"sizeText":      q.SizeText,
		"previewKind":   q.PreviewKind,
		"label":         q.Label,
		"error":         q.Error,
		"loading":       q.Loading,
		"wrap":          q.Wrap,
		"headerRows":    rowsToMaps(q.HeaderRows),
		"imageSource":   q.ImageSource,
		"imageWidth":    q.ImageWidth,
		"imageHeight":   q.ImageHeight,
		"surface":       q.Surface.ToMap(),
	}
}

func (p PanelModel) ToMap() M {
	columnsToMaps := func(source []PanelColumnModel) []M {
		columns := make([]M, 0, len(source))
		for _, column := range source {
			item := M{
				"id":        column.ID,
				"role":      column.Role,
				"index":     column.Index,
				"title":     column.Title,
				"width":     column.Width,
				"autoWidth": column.AutoWidth,
				"alignment": column.Alignment,
				"sortMode":  column.SortMode,
				"sortable":  column.Sortable,
			}
			if column.PresetField != "" {
				item["presetField"] = column.PresetField
				if len(column.StripeFields) > 0 {
					item["stripeFields"] = column.StripeFields
				}
				item["percent"] = column.Percent
				item["mark"] = column.Mark
				item["uppercaseDirs"] = column.UppercaseDirs
			}
			columns = append(columns, item)
		}
		return columns
	}
	fileFieldDescriptors := make([]M, 0, len(p.FileFieldDescriptors))
	for _, descriptor := range p.FileFieldDescriptors {
		fileFieldDescriptors = append(fileFieldDescriptors, descriptor.ToMap())
	}
	fileFieldFilters := make([]M, 0, len(p.FileFieldFilters))
	for _, filter := range p.FileFieldFilters {
		fileFieldFilters = append(fileFieldFilters, filter.ToMap())
	}
	galleryDensities := M{}
	for mode, density := range p.GalleryDensities {
		if density > 0 {
			galleryDensities[mode] = density
		}
	}
	out := M{
		"id":                     p.ID,
		"kind":                   "filePanel",
		"side":                   p.Side,
		"active":                 p.Active,
		"path":                   p.Path,
		"pathIcon":               p.PathIcon,
		"canGoBack":              p.CanGoBack,
		"canGoForward":           p.CanGoForward,
		"canGoUp":                p.CanGoUp,
		"title":                  p.Title,
		"useSortGroups":          p.UseSortGroups,
		"groupBy":                p.GroupBy,
		"groupReverse":           p.GroupReverse,
		"groupFoldersSeparately": p.GroupFoldersSeparately,
		"groupTotal":             p.GroupTotal,
		"displayTop":             p.DisplayTop,
		"selectedFiles":          p.SelectedFiles,
		"selectedDirectories":    p.SelectedDirectories,
		"totalFiles":             p.TotalFiles,
		"totalDirectories":       p.TotalDirectories,
		"diskTotalSpace":         p.DiskTotalSpace,
		"freeSpace":              p.FreeSpace,
		"freeSpaceKnown":         p.FreeSpaceKnown,
		"symlinkTarget":          p.SymlinkTarget,
		"statusText":             p.StatusText,
		"showFileInfo":           p.ShowFileInfo,
		"galleryLayoutMode":      p.GalleryLayoutMode,
		"galleryColumnCount":     p.GalleryColumnCount,
		"galleryDensity":         p.GalleryDensity,
		"galleryDensities":       galleryDensities,
		"galleryLayoutRevision":  p.GalleryLayoutRevision,
		"sourceKind":             p.SourceKind,
		"dropAllowed":            p.DropAllowed,
		"previewCapable":         p.PreviewCapable,
		"catalogRevision":        p.CatalogRevision,
		"selectionRevision":      p.SelectionRevision,
		"cursorEntryId":          p.CursorEntryID,
		"sortModeName":           p.SortMode,
		"sortReverse":            p.SortReverse,
		"sortAscending":          p.SortAscending,
		"separateFileExtensions": p.SeparateFileExtensions,
		"cursor":                 p.Cursor,
		"loading":                p.Loading,
		"catalogProvisional":     p.CatalogProvisional,
		"fastFind":               p.FastFind,
		"fastFindNoMatch":        p.FastFindNoMatch,
		"fastFindText":           p.FastFindText,
		"selectedCount":          p.SelectedCount,
		"selectedSize":           p.SelectedSize,
		"totalSize":              p.TotalSize,
		"totalCount":             p.TotalCount,
		"galleryColumns":         columnsToMaps(p.GalleryColumns),
		"fileFieldDescriptors":   fileFieldDescriptors,
		"fileFieldSort":          p.FileFieldSort,
		"groupFileField":         p.GroupFileField,
		"fileFieldFilters":       fileFieldFilters,
		"fileFieldFilterAny":     p.FileFieldFilterAny,
		"fileFieldPendingCount":  p.FileFieldPendingCount,
	}
	if p.FastFindMatchColor != "" {
		out["fastFindMatchColor"] = p.FastFindMatchColor
	}
	if len(p.FastFindMatches) > 0 {
		matches := make(M, len(p.FastFindMatches))
		for entryID, match := range p.FastFindMatches {
			matches[entryID] = M{
				"start":  match.Start,
				"length": match.Length,
			}
		}
		out["fastFindMatches"] = matches
	}
	if p.MetadataDeferred {
		out["metadataDeferred"] = true
		out["metadataRevision"] = p.MetadataRevision
		out["entries"] = minimalEntriesToMaps(p.Entries)
	} else {
		out["highlightRevision"] = p.HighlightRevision
		out["selectedSize"] = p.SelectedSize
		out["totalSize"] = p.TotalSize
		out["entries"] = entriesToMaps(p.Entries)
	}
	if p.CatalogDelta != nil {
		out["catalogDelta"] = p.CatalogDelta
	}
	if p.CursorRevealRevision > 0 {
		out["cursorRevealRevision"] = p.CursorRevealRevision
	}
	if p.CatalogRowsDeferred {
		out["catalogRowsDeferred"] = true
	}
	if p.Groups != nil {
		out["groups"] = panelGroupsToMaps(p.Groups)
	}
	if p.GroupsDeferred {
		out["groupsDeferred"] = true
	}
	if len(p.HighlightStyles) > 0 {
		styles := make(M, len(p.HighlightStyles))
		for id, style := range p.HighlightStyles {
			styles[id] = style.ToMap()
		}
		out["highlightStyles"] = styles
	}
	return out
}

func (p PanelGroupPageModel) ToMap() M {
	return M{
		"type":            "panel_group_page",
		"panelId":         p.PanelID,
		"path":            p.Path,
		"catalogRevision": p.CatalogRevision,
		"offset":          p.Offset,
		"limit":           p.Limit,
		"total":           p.Total,
		"groups":          panelGroupsToMaps(p.Groups),
	}
}

func (e FileEntryModel) ToMap() M {
	out := M{
		"index":            e.Index,
		"entryId":          e.EntryID,
		"name":             e.Name,
		"displayBaseName":  e.DisplayBaseName,
		"displayExtension": e.DisplayExtension,
		"path":             e.Path,
		"localPath":        e.LocalPath,
		"size":             e.Size,
		"sizeText":         e.SizeText,
		"isDir":            e.IsDir,
		"isUp":             e.IsUp,
		"isHidden":         e.IsHidden,
		"isExecutable":     e.IsExecutable,
		"isImage":          e.IsImage,
		"selected":         e.Selected,
		"sizeCalculated":   e.SizeCalculated,
		"mtime":            e.MTime,
		"mtimeNanos":       e.MTimeNanos,
		"version":          e.Version,
		"mode":             e.Mode,
	}
	if e.ThumbnailKind != "" {
		out["thumbnailKind"] = e.ThumbnailKind
	}
	if e.HighlightStyleID != "" {
		out["highlightStyleId"] = e.HighlightStyleID
	}
	if len(e.DisplayFields) > 0 {
		out["displayFields"] = e.DisplayFields
	}
	if len(e.FileFields) > 0 {
		out["fileFields"] = fileFieldValuesToMap(e.FileFields)
	}
	if e.FileFieldsComplete {
		out["fileFieldsComplete"] = true
	}
	if e.Source != nil {
		out["source"] = e.Source.ToMap()
	}
	if e.DirectorySource != nil {
		out["directorySource"] = e.DirectorySource.ToMap()
	}
	return out
}

// MinimalToMap serializes only fields needed to paint and interact with a
// catalog immediately. Stable entry identity plus the catalog-scoped row is
// sufficient for cursor, selection and open intents; the potentially long
// logical/local paths arrive in the revision-bound metadata stream. In
// particular this never exposes zero-valued aliases for deferred metadata,
// because consumers could mistake those for final values while the matching
// metadata chunk is still pending.
func (e FileEntryModel) MinimalToMap() M {
	out := M{
		"index":            e.Index,
		"entryId":          e.EntryID,
		"name":             e.Name,
		"displayBaseName":  e.DisplayBaseName,
		"displayExtension": e.DisplayExtension,
		"isDir":            e.IsDir,
		"isUp":             e.IsUp,
		"isImage":          e.IsImage,
		"selected":         e.Selected,
	}
	// A non-empty label proves a known value (including a real zero). Sizes
	// already carried by the listing need no deferred filesystem work.
	if e.SizeText != "" {
		out["size"] = e.Size
		out["sizeText"] = e.SizeText
		if e.SizeCalculated {
			out["sizeCalculated"] = true
		}
	}
	// A native icon has its own versioned request. The row's metadata
	// (including its local path) still belongs to the deferred stream.
	if e.NativeFileIcon && e.Path != "" && e.MTimeNanos != 0 {
		out["nativeIcon"] = M{"path": e.Path, "mtimeNanos": e.MTimeNanos}
	}
	if e.MTime != "" {
		out["mtime"] = e.MTime
	}
	if e.Mode != "" {
		out["mode"] = e.Mode
	}

	if e.ThumbnailKind != "" {
		out["thumbnailKind"] = e.ThumbnailKind
	}
	// Hidden entries are normally sparse. Absence is the canonical false value,
	// so ordinary large directories pay no per-row payload cost for this
	// first-frame presentation bit.
	if e.IsHidden {
		out["isHidden"] = true
	}
	// The fast base pass already resolves name/dir/hidden-based highlight
	// rules (see FileHighlighter.SemanticStyle's metadataKnown parameter);
	// omitting this field here would silently discard that color/icon until
	// the deferred metadata pass recomputes it.
	if e.HighlightStyleID != "" {
		out["highlightStyleId"] = e.HighlightStyleID
	}
	if len(e.DisplayFields) > 0 {
		out["displayFields"] = e.DisplayFields
	}
	if len(e.FileFields) > 0 {
		out["fileFields"] = fileFieldValuesToMap(e.FileFields)
	}
	if e.FileFieldsComplete {
		out["fileFieldsComplete"] = true
	}
	// Broker-backed source identities are part of the immediately usable
	// catalog even when filesystem/stat metadata is deferred. Without this
	// descriptor virtual-panel images have no readable source for thumbnails.
	if e.Source != nil {
		out["source"] = e.Source.ToMap()
	}
	if e.DirectorySource != nil {
		out["directorySource"] = e.DirectorySource.ToMap()
	}
	return out
}

func (e FileEntryMetadataModel) ToMap() M {
	out := M{
		"index":      e.Index,
		"entryId":    e.EntryID,
		"localPath":  e.LocalPath,
		"size":       e.Size,
		"sizeText":   e.SizeText,
		"mtime":      e.MTime,
		"mtimeNanos": e.MTimeNanos,
		"mode":       e.Mode,
	}
	if len(e.DisplayFields) > 0 {
		out["displayFields"] = e.DisplayFields
	}
	if e.HighlightStyleID != "" {
		out["highlightStyleId"] = e.HighlightStyleID
	}
	return out
}

func (p PanelCatalogMetadataModel) ToMap() M {
	entries := make([]M, 0, len(p.Entries))
	for _, entry := range p.Entries {
		entries = append(entries, entry.ToMap())
	}
	out := M{
		"type":              "panel_catalog_metadata",
		"panelId":           p.PanelID,
		"path":              p.Path,
		"catalogRevision":   p.CatalogRevision,
		"metadataRevision":  p.MetadataRevision,
		"highlightRevision": p.HighlightRevision,
		"offset":            p.Offset,
		"limit":             p.Limit,
		"total":             p.Total,
		"totalSize":         p.TotalSize,
		"final":             p.Final,
		"entries":           entries,
	}
	if len(p.HighlightStyles) > 0 {
		styles := make(M, len(p.HighlightStyles))
		for id, style := range p.HighlightStyles {
			styles[id] = style.ToMap()
		}
		out["highlightStyles"] = styles
	}
	return out
}

func (p PanelCatalogRowsModel) ToMap() M {
	entries := make([]M, 0, len(p.Entries))
	for _, entry := range p.Entries {
		entries = append(entries, entry.MinimalToMap())
	}
	out := M{
		"type":            "panel_catalog_rows",
		"panelId":         p.PanelID,
		"path":            p.Path,
		"catalogRevision": p.CatalogRevision,
		"offset":          p.Offset,
		"limit":           p.Limit,
		"total":           p.Total,
		"entries":         entries,
	}
	if len(p.HighlightStyles) > 0 {
		styles := make(M, len(p.HighlightStyles))
		for id, style := range p.HighlightStyles {
			styles[id] = style.ToMap()
		}
		out["highlightStyles"] = styles
	}
	return out
}

func (p HighlightColorPatchModel) ToMap() M {
	out := M{}
	if p.Foreground != "" {
		out["foreground"] = p.Foreground
	}
	if p.Background != "" {
		out["background"] = p.Background
	}
	if p.FileNameForeground != "" {
		out["fileNameForeground"] = p.FileNameForeground
	}
	return out
}

func (s HighlightStyleModel) ToMap() M {
	groups := make([]M, 0, len(s.Groups))
	for _, group := range s.Groups {
		groups = append(groups, M{"id": group.ID, "name": group.Name})
	}
	out := M{
		"groups":         groups,
		"marker":         s.Marker,
		"iconKey":        s.IconKey,
		"icon":           s.Icon,
		"normal":         s.Normal.ToMap(),
		"selected":       s.Selected.ToMap(),
		"cursor":         s.Cursor.ToMap(),
		"selectedCursor": s.SelectedCursor.ToMap(),
	}
	if len(s.IconChoices) > 0 {
		choices := M{}
		for theme, choice := range s.IconChoices {
			choices[theme] = M{"kind": choice.Kind, "value": choice.Value, "groupId": choice.GroupID, "overrideNative": choice.OverrideNative, "order": choice.Order}
		}
		out["iconChoices"] = choices
	}
	if s.IconSource != "" {
		out["iconSource"] = s.IconSource
	}
	if s.TintIcon != nil {
		out["tintIcon"] = *s.TintIcon
	}
	return out
}

func (c CommandLineModel) ToMap() M {
	out := M{
		"id":               c.ID,
		"kind":             "commandLine",
		"visible":          c.Visible,
		"focused":          c.Focused,
		"canUndo":          c.CanUndo,
		"canRedo":          c.CanRedo,
		"ownsNavigation":   c.OwnsNavigation,
		"autoHide":         c.AutoHide,
		"multiline":        c.Multiline,
		"wordWrap":         c.WordWrap,
		"prompt":           c.Prompt,
		"promptRuns":       runsToMaps(c.PromptRuns),
		"text":             c.Text,
		"empty":            c.Empty,
		"runs":             runsToMaps(c.Runs),
		"inputX":           c.InputX,
		"cursorPrefixRuns": runsToMaps(c.CursorPrefixRuns),
		"cursorX":          c.CursorX,
		"cursorPosition":   c.CursorPosition,
		"selectionStart":   c.SelectionStart,
		"selectionEnd":     c.SelectionEnd,
		"cursorVisible":    c.CursorVisible,
		"cursorShape":      c.CursorShape,
	}
	if c.BlockSelection {
		out["blockSelection"] = true
		out["blockAnchorRow"] = c.BlockAnchorRow
		out["blockAnchorColumn"] = c.BlockAnchorColumn
		out["blockFocusRow"] = c.BlockFocusRow
		out["blockFocusColumn"] = c.BlockFocusColumn
	}
	return out
}

func (t TerminalModel) ToMap() M {
	out := M{
		"id":                    t.ID,
		"kind":                  "terminal",
		"title":                 t.Title,
		"columns":               t.Columns,
		"defaultBackground":     t.DefaultBackground,
		"visible":               t.Visible,
		"focused":               t.Focused,
		"altScreen":             t.AltScreen,
		"busy":                  t.Busy,
		"followTail":            t.FollowTail,
		"cursorX":               t.CursorX,
		"cursorY":               t.CursorY,
		"cursorAbsoluteRow":     t.CursorAbsoluteRow,
		"cursorVisible":         t.CursorVisible,
		"cursorShape":           t.CursorShape,
		"selectionEnabled":      t.SelectionEnabled,
		"mouseTrackingMode":     t.MouseTrackingMode,
		"selectionActiveStart":  t.SelectionActiveStart,
		"selectionActiveOffset": t.SelectionActiveOffset,
		"documentKey":           t.DocumentKey,
		"scrollAction":          t.ScrollAction,
		"scrollUnit":            t.ScrollUnit,
		"windowStart":           t.WindowStart,
		"windowEnd":             t.WindowEnd,
		"viewportStart":         t.ViewportStart,
		"viewportSpan":          t.ViewportSpan,
		"contentStart":          t.ContentStart,
		"contentExtent":         t.ContentExtent,
		"contentExtentKnown":    t.ContentExtentKnown,
		"viewportRow":           t.ViewportRow,
		"viewportRows":          t.ViewportRows,
		"windowGeneration":      t.WindowGeneration,
	}
	if match := t.SearchMatch; match != nil {
		out["searchMatch"] = M{
			"sequence":    match.Sequence,
			"startRow":    match.StartRow,
			"startColumn": match.StartColumn,
			"endRow":      match.EndRow,
			"endColumn":   match.EndColumn,
		}
	}
	if len(t.WindowRows) > 0 || t.ScrollUnit != "" {
		key := t.WindowContentKey
		if key == "" {
			key = WindowRowsContentKey(t.WindowRows)
		}
		out["windowContentKey"] = key
		out["windowRows"] = rowsToMaps(t.WindowRows)
	} else {
		// Compatibility for semantic producers predating the bounded terminal
		// protocol.  A native window never sends the same rows twice.
		out["rows"] = rowsToMaps(t.Rows)
	}
	return out
}

func (d SurfaceModel) ToMap() M {
	out := M{
		"id":                      d.ID,
		"kind":                    d.Kind,
		"defaultBackground":       d.DefaultBackground,
		"title":                   d.Title,
		"path":                    d.Path,
		"localPath":               d.LocalPath,
		"baseName":                d.BaseName,
		"mode":                    d.Mode,
		"topBarLeft":              d.TopBarLeft,
		"topBarRight":             d.TopBarRight,
		"busy":                    d.Busy,
		"dirty":                   d.Dirty,
		"saving":                  d.Saving,
		"hexMode":                 d.HexMode,
		"decodeMode":              d.DecodeMode,
		"wrapMode":                d.WrapMode,
		"wordWrap":                d.WordWrap,
		"overtype":                d.Overtype,
		"topOffset":               d.TopOffset,
		"size":                    d.Size,
		"cursorLine":              d.CursorLine,
		"cursorPos":               d.CursorPos,
		"cursorVisualRow":         d.CursorVisualRow,
		"cursorVisualColumn":      d.CursorVisualColumn,
		"cursorVisible":           d.CursorVisible,
		"cursorShape":             d.CursorShape,
		"cursorAbsoluteColumn":    d.CursorAbsoluteColumn,
		"scrollTop":               d.ScrollTop,
		"scrollLeft":              d.ScrollLeft,
		"documentKey":             d.DocumentKey,
		"scrollAction":            d.ScrollAction,
		"scrollUnit":              d.ScrollUnit,
		"windowStart":             d.WindowStart,
		"windowEnd":               d.WindowEnd,
		"viewportStart":           d.ViewportStart,
		"viewportSpan":            d.ViewportSpan,
		"contentExtent":           d.ContentExtent,
		"contentExtentKnown":      d.ContentExtentKnown,
		"viewportRow":             d.ViewportRow,
		"viewportRows":            d.ViewportRows,
		"cursorAbsoluteRow":       d.CursorAbsoluteRow,
		"windowGeneration":        d.WindowGeneration,
		"windowRequestGeneration": d.WindowRequestGeneration,
		"viewportColumns":         d.ViewportColumns,
		"geometryRevision":        d.GeometryRevision,
		"layoutRevision":          d.LayoutRevision,
		"layoutPending":           d.LayoutPending,
		"loadError":               d.LoadError,
		"windowContentKey":        d.windowContentKey(),
		"selection":               d.Selection,
		"selectionAnchorRow":      d.SelectionAnchorRow,
		"selectionAnchorColumn":   d.SelectionAnchorColumn,
		"selectionForeground":     d.SelectionForeground,
		"selectionBackground":     d.SelectionBackground,
		"selectionBold":           d.SelectionBold,
		"selectionUnderline":      d.SelectionUnderline,
		"selectionStrikeout":      d.SelectionStrikeout,
		"secondaryCarets":         CaretsToMaps(d.SecondaryCarets),
		"rows":                    rowsToMaps(d.Rows),
		"windowRows":              rowsToMaps(d.WindowRows),
	}
	if d.OccurrenceBackground != "" {
		out["occurrenceBackground"] = d.OccurrenceBackground
	}
	if len(d.ViewerModes) > 0 {
		modes := make([]M, 0, len(d.ViewerModes))
		for _, mode := range d.ViewerModes {
			modes = append(modes, M{"id": mode.ID, "text": mode.Text, "icon": mode.Icon})
		}
		out["viewerModes"] = modes
	}
	if d.OfficeSequence > 0 {
		out["officeCommand"] = d.OfficeCommand
		out["officeSequence"] = d.OfficeSequence
	}
	if d.MarkdownSource != nil {
		out["markdownSource"] = *d.MarkdownSource
		if d.MarkdownAnchor != "" {
			out["markdownAnchor"] = d.MarkdownAnchor
		}
	}
	if d.PointerReleaseID != nil {
		out["pointerReleaseId"] = *d.PointerReleaseID
	}
	if d.Autocomplete != nil {
		out["autocomplete"] = d.Autocomplete
	}
	if d.IconColor != "" {
		out["iconColor"] = d.IconColor
	}
	if d.FileStyle != nil {
		out["fileStyle"] = d.FileStyle.ToMap()
	}
	return out
}

func (q OperationsQueueModel) ToMap() M {
	columns := make([]M, 0, len(q.Columns))
	for _, column := range q.Columns {
		columns = append(columns, M{
			"id":        column.ID,
			"title":     column.Title,
			"width":     column.Width,
			"alignment": column.Alignment,
		})
	}
	items := make([]M, 0, len(q.Items))
	for _, item := range q.Items {
		items = append(items, item.ToMap())
	}
	return M{
		"id":              q.ID,
		"kind":            "operationsQueue",
		"title":           q.Title,
		"selected":        q.Selected,
		"selectedTaskId":  q.SelectedTaskID,
		"top":             q.Top,
		"workspaceIndex":  q.WorkspaceIndex,
		"workspaceNumber": q.WorkspaceNumber,
		"tabId":           q.TabID,
		"activeCount":     q.ActiveCount,
		"queuedCount":     q.QueuedCount,
		"runningCount":    q.RunningCount,
		"completedCount":  q.CompletedCount,
		"errorCount":      q.ErrorCount,
		"cancelledCount":  q.CancelledCount,
		"hasActive":       q.HasActive,
		"canClear":        q.CanClear,
		"canClose":        q.CanClose,
		"cancelText":      q.CancelText,
		"clearText":       q.ClearText,
		"emptyText":       q.EmptyText,
		"detailsText":     q.DetailsText,
		"columns":         columns,
		"items":           items,
	}
}

func (i OperationsQueueItemModel) ToMap() M {
	return M{
		"id":              i.ID,
		"taskId":          i.TaskID,
		"index":           i.Index,
		"type":            i.Type,
		"description":     i.Description,
		"state":           i.State,
		"stateClass":      i.StateClass,
		"action":          i.Action,
		"currentFile":     i.CurrentFile,
		"displayText":     i.DisplayText,
		"currentProgress": i.CurrentProgress,
		"progress":        i.Progress,
		"totalText":       i.TotalText,
		"elapsed":         i.Elapsed,
		"eta":             i.ETA,
		"speed":           i.Speed,
		"error":           i.Error,
		"cancellable":     i.Cancellable,
		"pausable":        i.Pausable,
		"resumable":       i.Resumable,
		"hasDetails":      i.HasDetails,
		"terminal":        i.Terminal,
		"active":          i.Active,
		"cancelPrompt":    i.CancelPrompt,
	}
}

func (d SurfaceModel) windowContentKey() string {
	if d.WindowContentKey != "" {
		return d.WindowContentKey
	}
	return WindowRowsContentKey(d.WindowRows)
}

// WindowRowsContentKey returns a deterministic, allocation-light fingerprint
// of the complete semantic window, including every rendering attribute. Row
// extents alone are insufficient: an edit, selection or syntax-state update
// can repaint an existing coordinate range without moving it.
func WindowRowsContentKey(rows []TextRowModel) string {
	h := fnv.New64a()
	var number [8]byte
	writeUint64 := func(value uint64) {
		binary.LittleEndian.PutUint64(number[:], value)
		_, _ = h.Write(number[:])
	}
	writeString := func(value string) {
		writeUint64(uint64(len(value)))
		_, _ = h.Write([]byte(value))
	}

	writeString("f4-window-content-v2")
	writeUint64(uint64(len(rows)))
	for _, row := range rows {
		writeUint64(uint64(int64(row.Index)))
		contentKey := row.ContentKey
		if contentKey == "" {
			contentKey = TextRowContentKey(row)
		}
		writeString(contentKey)
	}
	return "w1-" + strconv.FormatUint(h.Sum64(), 16)
}

// TextRowContentKey fingerprints one absolute rendered document row. Unlike
// WindowRowsContentKey it excludes the window-local Index, which lets a QML
// ListView compare overlapping rows in O(1) as the semantic window moves.
func TextRowContentKey(row TextRowModel) string {
	h := fnv.New64a()
	var number [8]byte
	writeUint64 := func(value uint64) {
		binary.LittleEndian.PutUint64(number[:], value)
		_, _ = h.Write(number[:])
	}
	writeString := func(value string) {
		writeUint64(uint64(len(value)))
		_, _ = h.Write([]byte(value))
	}
	writeBool := func(value bool) {
		if value {
			_, _ = h.Write([]byte{1})
		} else {
			_, _ = h.Write([]byte{0})
		}
	}

	writeString("f4-text-row-content-v1")
	writeUint64(uint64(int64(row.VisualRow)))
	writeUint64(uint64(int64(row.LogicalLine)))
	writeUint64(uint64(row.Offset))
	writeUint64(uint64(row.EndOffset))
	writeBool(row.HasVisualWidth)
	if row.HasVisualWidth {
		writeUint64(uint64(int64(row.VisualWidth)))
	}
	writeBool(row.HasLogicalRowSpan)
	if row.HasLogicalRowSpan {
		writeUint64(uint64(int64(row.LogicalRowStart)))
		writeUint64(uint64(int64(row.LogicalRowEnd)))
	}
	writeString(row.Text)
	if row.CommandSeparator != "" {
		writeString(row.CommandSeparator)
	}
	writeUint64(uint64(len(row.Runs)))
	if row.OccurrenceText != "" {
		writeString(row.OccurrenceText)
		writeUint64(uint64(row.OccurrenceStart))
		for _, col := range row.OccurrenceColumns {
			writeUint64(uint64(col))
		}
	}
	for _, run := range row.OccurrenceBaseRuns {
		writeString(run.Text)
		writeUint64(run.Attr)
	}
	for _, run := range row.Runs {
		writeString(run.Text)
		writeUint64(run.Attr)
		writeString(run.Foreground)
		writeString(run.Background)
		writeBool(run.Bold)
		writeBool(run.Underline)
		writeBool(run.Strikeout)
	}
	return "r1-" + strconv.FormatUint(h.Sum64(), 16)
}

func (r TextRowModel) ToMap() M {
	out := M{
		"index":       r.Index,
		"visualRow":   r.VisualRow,
		"logicalLine": r.LogicalLine,
		"offset":      r.Offset,
		"endOffset":   r.EndOffset,
	}
	if r.DisplayColumn != 0 {
		out["displayColumn"] = r.DisplayColumn
	}
	if r.ContentKey != "" {
		out["contentKey"] = r.ContentKey
	}
	if r.CommandSeparator != "" {
		out["commandSeparator"] = r.CommandSeparator
	}
	if r.OccurrenceText != "" {
		out["occurrenceText"] = r.OccurrenceText
		if r.OccurrenceStart != 0 {
			out["occurrenceStart"] = r.OccurrenceStart
		}
		if len(r.OccurrenceColumns) > 0 {
			out["occurrenceColumns"] = r.OccurrenceColumns
		}
	}
	if len(r.OccurrenceBaseRuns) != 0 {
		out["occurrenceBaseRuns"] = runsToMaps(r.OccurrenceBaseRuns)
	}
	if r.HasLogicalRowSpan {
		out["logicalRowStart"] = r.LogicalRowStart
		out["logicalRowEnd"] = r.LogicalRowEnd
	}
	if r.HasVisualWidth {
		out["visualWidth"] = r.VisualWidth
	}
	if r.Text != "" {
		out["text"] = r.Text
	}
	if len(r.Runs) > 0 {
		out["runs"] = runsToMaps(r.Runs)
	}
	return out
}

func (r RunModel) ToMap() M {
	out := M{
		"text":       r.Text,
		"attr":       r.Attr,
		"foreground": r.Foreground,
		"background": r.Background,
		"bold":       r.Bold,
		"underline":  r.Underline,
		"strikeout":  r.Strikeout,
	}
	// Carry small exact indices separately: QML numbers cannot preserve all
	// flag bits of a 64-bit attribute containing a true-color background.
	foreground, background := -1, -1
	if r.Attr&0x0100 == 0 {
		foreground = int((r.Attr >> 16) & 255)
	}
	if r.Attr&0x0200 == 0 {
		background = int((r.Attr >> 40) & 255)
	}
	if r.Attr&0x4000 != 0 {
		foreground, background = background, foreground
	}
	out["foregroundPaletteIndex"] = foreground
	out["backgroundPaletteIndex"] = background
	out["foregroundDim"] = r.Attr&0x1000 != 0 && r.Attr&0x4000 == 0
	out["backgroundDim"] = r.Attr&0x1000 != 0 && r.Attr&0x4000 != 0
	return out
}

func (m MenuModel) ToMap() M {
	out := M{
		"id":       m.ID,
		"kind":     "menu",
		"role":     m.Role,
		"title":    m.Title,
		"active":   m.Active,
		"selected": m.Selected,
		"items":    menuItemsToMaps(m.Items),
	}
	if m.StackOrder > 0 {
		out["stackOrder"] = m.StackOrder
	}
	if m.OwnerID != "" {
		out["ownerId"] = m.OwnerID
	}
	if m.Presentation != "" {
		out["presentation"] = m.Presentation
	}
	if m.ParentID != "" {
		out["parentId"] = m.ParentID
		out["anchorIndex"] = m.AnchorIndex
	}
	for k, v := range m.Legacy {
		if _, exists := out[k]; !exists {
			out[k] = v
		}
	}
	return out
}

func (i MenuItemModel) ToMap() M {
	out := M{
		"index":     i.Index,
		"text":      i.Text,
		"rawText":   i.RawText,
		"hotkey":    i.Hotkey,
		"shortcut":  i.Shortcut,
		"command":   i.Command,
		"separator": i.Separator,
		"disabled":  i.Disabled,
		"checked":   i.Checked,
	}
	if i.Icon != "" {
		out["icon"] = i.Icon
	}
	if i.ID != "" {
		out["id"] = i.ID
	}
	if i.IconColor != "" {
		out["iconColor"] = i.IconColor
	}
	if i.Header {
		out["header"] = true
	}
	if i.HasSubmenu {
		out["hasSubmenu"] = true
	}
	if len(i.Items) > 0 {
		out["items"] = menuItemsToMaps(i.Items)
	}
	for k, v := range i.Legacy {
		if _, exists := out[k]; !exists {
			out[k] = v
		}
	}
	if len(i.Details) > 0 {
		out["details"] = i.Details
	}
	if i.Details["kind"] == "history" {
		// Structured history columns contain the complete label. Native rows
		// do not render the console's truncated/mnemonic copies of that label.
		delete(out, "text")
		delete(out, "rawText")
		for _, key := range []string{"hotkey", "shortcut"} {
			if out[key] == "" {
				delete(out, key)
			}
		}
		for _, key := range []string{"separator", "disabled", "checked"} {
			if out[key] == false {
				delete(out, key)
			}
		}
		if i.Command == 0 {
			delete(out, "command")
		}
	}

	return out
}

func (k KeyBarModel) ToMap() M {
	if k.Popup && (k.Shortcuts != nil || k.H > 1 || k.H == 0 && len(k.Items) == 12) {
		k.Items = k.packedLegacyItems()
	}
	out := M{
		"id":       k.ID,
		"kind":     "keyBar",
		"visible":  k.Visible,
		"modifier": k.Modifier,
		"items":    keyBarItemsToMaps(k.Items),
	}
	if k.Popup {
		out["popup"] = true
		out["x"], out["y"], out["w"], out["h"] = k.X, k.Y+max(0, k.H-1), k.W, 1
	}
	return out
}

func (k KeyBarModel) packedLegacyItems() []KeyBarItemModel {
	items := make([]KeyBarItemModel, 0, len(k.Items)+len(k.Shortcuts))
	for _, slot := range k.Items {
		if slot.Text == "" {
			continue
		}
		slot.Index = len(items)
		if slot.Label == "" {
			slot.Label = slot.Text
		}
		items = append(items, slot)
	}
	for _, action := range k.Shortcuts {
		if action.Label == "" || action.Key == "" {
			continue
		}
		items = append(items, KeyBarItemModel{
			Index: len(items), Key: action.Key, Text: action.Label, Label: action.Label,
			Shortcut: action.Shortcut, Icon: action.Icon, VK: action.VK, Ch: action.Ch, Mods: action.Mods,
		})
	}
	return items
}

func addKeyBarInput(out M, shortcut string, vk, ch, mods int) {
	if shortcut != "" {
		out["shortcut"] = shortcut
	}
	if vk != 0 || ch != 0 {
		out["vk"], out["ch"], out["mods"] = vk, ch, mods
	}
}

func (i KeyBarItemModel) ToMap() M {
	out := M{"index": i.Index, "key": i.Key, "text": i.Text}
	if i.Label != "" {
		out["label"] = i.Label
	}
	if i.Disabled {
		out["disabled"] = true
	}
	if i.ShortcutHint != "" {
		out["shortcutHint"] = i.ShortcutHint
	}
	addKeyBarInput(out, i.Shortcut, i.VK, i.Ch, i.Mods)
	if i.Icon != "" {
		out["icon"] = i.Icon
	}
	if len(i.Alternatives) > 0 {
		alternatives := make([]M, 0, len(i.Alternatives))
		for _, alternative := range i.Alternatives {
			item := M{
				"modifier": alternative.Modifier,
				"text":     alternative.Text,
			}
			if alternative.Icon != "" {
				item["icon"] = alternative.Icon
			}
			if alternative.Disabled {
				item["disabled"] = true
			}
			alternatives = append(alternatives, item)
		}
		out["alternatives"] = alternatives
	}
	return out
}

func (d DialogModel) ToMap() M {
	out := M{
		"id":        d.ID,
		"kind":      d.Kind,
		"title":     d.Title,
		"modal":     d.Modal,
		"busy":      d.Busy,
		"progress":  d.Progress,
		"showClose": d.ShowClose,
		"isWarning": d.IsWarning,
		"bodyIcon":  d.BodyIcon,
		"children":  controlsToMaps(d.Controls),
	}
	if d.StackOrder > 0 {
		out["stackOrder"] = d.StackOrder
	}
	for k, v := range d.Legacy {
		if _, exists := out[k]; !exists {
			out[k] = v
		}
	}
	if d.Layout != "" {
		out["layout"] = d.Layout
	}
	if d.SettingsGlobal {
		out["settingsGlobal"] = true
	}
	if len(d.KeyHints) > 0 {
		hints := make([]M, 0, len(d.KeyHints))
		for _, hint := range d.KeyHints {
			hints = append(hints, M{
				"key": hint.Key, "text": hint.Text, "action": hint.Action,
				"icon": hint.Icon, "disabled": hint.Disabled,
			})
		}
		out["keyHints"] = hints
	}
	if d.PaneSplit != nil {
		out["paneSplit"] = M{
			"x": d.PaneSplit.X, "leftTitle": d.PaneSplit.LeftTitle,
			"rightTitle": d.PaneSplit.RightTitle, "active": d.PaneSplit.Active,
		}
	}
	return out
}

func (c ControlModel) ToMap() M {
	out := M{
		"horizontalAlignment": c.HorizontalAlignment,
		"id":                  c.ID,
		"kind":                c.Kind,
		"visible":             c.Visible,
		"focused":             c.Focused,
		"canUndo":             c.CanUndo,
		"canRedo":             c.CanRedo,
		"disabled":            c.Disabled,
		"text":                c.Text,
		"title":               c.Title,
		"hotkey":              c.Hotkey,
		"state":               c.State,
		"threeState":          c.ThreeState,
		"wrapText":            c.WrapText,
		"scrollable":          c.Scrollable,
		"scrollTop":           c.ScrollTop,
		"contentHeight":       c.ContentHeight,
		"bordered":            c.Bordered,
		"dimmed":              c.Dimmed,
		"explainTarget":       c.ExplainTarget,
		"disabledItems":       c.DisabledItems,
		"default":             c.Default,
		"password":            c.Password,
		"cursor":              c.Cursor,
		"left":                c.Left,
	}
	if c.FileGroupsOverview {
		out["fileGroupsOverview"] = true
	}
	if c.FullPage {
		out["fullPage"] = true
	}
	if c.FileGroupSample {
		out["fileGroupSample"] = true
		out["previewName"] = c.PreviewName
		out["previewDirectory"] = c.PreviewDirectory
		if c.PreviewHidden {
			out["previewHidden"] = true
		}
	}
	if c.FileGroupSample || c.LayoutRole == "overview-table" {
		out["previewCatalog"] = c.PreviewCatalog
	}
	if c.PreviewStyle != nil {
		out["previewStyle"] = c.PreviewStyle.ToMap()
	}
	if c.ColorMatrixCell {
		out["colorMatrixCell"] = true
	}
	if c.ColorPreview != nil {
		out["colorPreview"] = map[string]any{
			"foreground": c.ColorPreview.Foreground, "background": c.ColorPreview.Background,
		}
	}
	if c.HeaderControl != nil {
		out["headerControl"] = c.HeaderControl.ToMap()
	}
	if len(c.Selected) > 0 {
		out["selected"] = c.Selected
	}
	if c.FillWidth {
		out["fillWidth"] = true
	}
	if c.LayoutRole != "" {
		out["layoutRole"] = c.LayoutRole
	}
	if c.HelpTiming != "" {
		out["helpTiming"] = c.HelpTiming
	}
	if len(c.Items) > 0 {
		out["items"] = c.Items
	}
	if len(c.ItemIcons) > 0 {
		out["itemIcons"] = c.ItemIcons
	}
	if len(c.ItemStates) > 0 {
		states := make([]M, 0, len(c.ItemStates))
		for _, state := range c.ItemStates {
			states = append(states, M{"checkable": state.Checkable, "checked": state.Checked, "dimmed": state.Dimmed})
		}
		out["itemStates"] = states
	}
	if len(c.Rows) > 0 {
		out["rows"] = c.Rows
	}
	if len(c.Children) > 0 {
		out["children"] = controlsToMaps(c.Children)
	}
	for k, v := range c.Legacy {
		if _, exists := out[k]; !exists {
			out[k] = v
		}
	}
	return out
}

func panelsToMaps(items []PanelModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func panelGroupsToMaps(items []PanelGroupModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, M{
			"key":        item.Key,
			"title":      item.Title,
			"startIndex": item.StartIndex,
			"count":      item.Count,
		})
	}
	return out
}

func infoPanelsToMaps(items []InfoPanelModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func quickViewsToMaps(items []QuickViewModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func entriesToMaps(items []FileEntryModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func minimalEntriesToMaps(items []FileEntryModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.MinimalToMap())
	}
	return out
}

func rowsToMaps(items []TextRowModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func runsToMaps(items []RunModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func menusToMaps(items []MenuModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func menuItemsToMaps(items []MenuItemModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func keyBarItemsToMaps(items []KeyBarItemModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func dialogsToMaps(items []DialogModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}

func controlsToMaps(items []ControlModel) []M {
	out := make([]M, 0, len(items))
	for _, item := range items {
		out = append(out, item.ToMap())
	}
	return out
}
