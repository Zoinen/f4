pragma ComponentBehavior: Bound

import QtQuick
import F4QtHost 1.0
import QtQuick.Controls

QtObject {
    id: utilities

    required property ApplicationWindow hostWindow
    required property var iconProvider

    function cleanText(value) {
        return value === undefined || value === null ? "" : String(value)
    }

    function snapPx(value) {
        const dpr = hostWindow.dpr
        return hostWindow.pixelGrid ? hostWindow.pixelGrid.snap(Number(value || 0))
                                   : Math.round(Number(value || 0) * dpr) / dpr
    }

    // The attached adapter returns cached fitting from the shared dirty grid.
    function dialogPixelOffsetX(item, target) {
        return item && target ? item.ScenePixelAlignment.offset.x : 0
    }

    function dialogPixelOffsetY(item, target) {
        return item && target ? item.ScenePixelAlignment.offset.y : 0
    }

    function iconPixelOffsetX(item) {
        return item ? item.ScenePixelAlignment.offset.x : 0
    }

    function iconPixelOffsetY(item) {
        return item ? item.ScenePixelAlignment.offset.y : 0
    }

    function pxX(value) {
        return snapPx((value || 0) * hostWindow.cw)
    }

    function pxY(value) {
        return snapPx((value || 0) * hostWindow.ch)
    }

    function pxW(value) {
        return Math.max(1, snapPx((value || 0) * hostWindow.cw))
    }

    function pxH(value) {
        return Math.max(1, snapPx((value || 0) * hostWindow.ch))
    }

    function nativePanelSplitPosition() {
        const minimum = Math.min(hostWindow.panelMinimumWidth,
                                 Math.max(0, hostWindow.width / 2))
        return snapPx(Math.max(minimum,
                    Math.min(hostWindow.width - minimum,
                             hostWindow.width * hostWindow.panelSplitRatio)))
    }

    readonly property var shell: hostWindow.shellFrame()
    readonly property int wideSide: shell.wide === true ? Number(shell.widePanel || 0) : -1
    readonly property bool leftSideVisible: wideSide >= 0 ? wideSide === 0 : shell.showLeftPanel !== false
    readonly property bool rightSideVisible: wideSide >= 0 ? wideSide === 1 : shell.showRightPanel !== false
    readonly property int leftBottomInsetRows: Number((shell.panelLayout || {}).leftBottomInsetRows || 0)
    readonly property int rightBottomInsetRows: Number((shell.panelLayout || {}).rightBottomInsetRows || 0)

    function widePanelSide() { return wideSide }

    function panelSideVisible(side) {
        return Number(side) === 0 ? leftSideVisible : rightSideVisible
    }

    function nativePanelX(side) {
        if (widePanelSide() >= 0)
            return 0
        return Number(side) === 0 ? 0 : nativePanelSplitPosition()
    }

    function panelBottomInset(side) {
        const rows = Number(side) === 0 ? leftBottomInsetRows : rightBottomInsetRows
        return snapPx(Math.max(0, rows) * hostWindow.ch)
    }

    function nativePanelHeight(side, topInset) {
        return snapPx(Math.max(1, hostWindow.height - topInset
                      - hostWindow.commandLineHeightForReveal(hostWindow.panelCommandLineReveal)
                      - hostWindow.keyBarHeight() - panelBottomInset(side)))
    }

    function nativePanelWidth(side) {
        if (widePanelSide() >= 0)
            return hostWindow.width
        const split = nativePanelSplitPosition()
        return Number(side) === 0 ? split : hostWindow.width - split
    }

    function repeaterMaxImplicitWidth(repeater) {
        let maxWidth = 0
        for (let index = 0; index < repeater.count; ++index) {
            const item = repeater.itemAt(index)
            if (item)
                maxWidth = Math.max(maxWidth, item.implicitWidth)
        }
        return maxWidth
    }

    function resolvedIconSource(name, logicalSize) {
        const generation = iconProvider.revision
        return iconProvider.iconSource(name, logicalSize,
                                       hostWindow.iconDevicePixelRatio)
    }

    function fileIconSource(localPath, fileName, directory, logicalSize,
                            version) {
        const generation = iconProvider.revision
        const size = Number(logicalSize) > 0 ? Number(logicalSize) : 16
        const iconVersion = Number(version) > 0 ? Number(version) : 0
        return iconProvider.fileIconSource(
                    cleanText(localPath), cleanText(fileName),
                    directory === true, size,
                    hostWindow.iconDevicePixelRatio, iconVersion)
    }

    function lucideIconSource(name, size, tint, strokeWidth = 0) {
        const value = cleanText(name)
        if (value === "")
            return ""
        const logicalSize = Number(size) > 0 ? Number(size) : 16
        const color = tint === undefined || tint === null
                ? hostWindow.chromeText : tint
        if (typeof iconProvider.rasterizedLucideSource === "function") {
            if (strokeWidth > 0)
                return iconProvider.rasterizedLucideSource(
                            value, logicalSize, hostWindow.iconDevicePixelRatio, color, strokeWidth)
            return iconProvider.rasterizedLucideSource(
                        value, logicalSize,
                        hostWindow.iconDevicePixelRatio, color)
        }
        return typeof iconProvider.iconSource === "function"
                ? iconProvider.iconSource(value, logicalSize,
                                          hostWindow.iconDevicePixelRatio) : ""
    }

    function semanticMenuIconSource(name, size, tint) {
        const value = cleanText(name)
        if (value === "")
            return ""
        if (value.startsWith("shell-rgba:") || iconProvider.system === true) {
            const source = resolvedIconSource(value, size)
            // Bundled platform logos stay in the application even in System mode.
            if (!String(source).startsWith("qrc:"))
                return source
        }
        return lucideIconSource(value, size, tint)
    }

    // The core stores an offset from integer division by two. An odd grid
    // gives its extra cell to the right panel even for a centered split.
    readonly property int splitColumnOffset: {
        const layout = shell.panelLayout || ({})
        const columns = Number(layout.columns || 0)
        const splitColumn = Number(layout.splitColumn || 0)
        return splitColumn > 0 && splitColumn < columns
                ? splitColumn - Math.floor(columns / 2) : 0
    }

    // Intermediate grid sizes can arrive after the native window has finished
    // resizing. Only a change of offset represents a new split request.
    property real semanticPanelSplitRatio: 0.5
    onSplitColumnOffsetChanged: {
        semanticPanelSplitRatio = splitColumnOffset === 0
                ? 0.5 : 0.5 + splitColumnOffset / shell.panelLayout.columns
    }

    function workspaceTabIconName(tab) {
        tab = tab || ({})
        // The semantic surface kind is authoritative.  A tab can receive a
        // header-only update before a full scene, so an older iconName must
        // not make a viewer/editor look like the panels surface again.
        switch (cleanText(tab.surfaceKind)) {
        case "dialog": return "app-window"
        case "operationsQueue": return "list-checks"
        case "editor": return "file-pen-line"
        case "viewer": return "file-text"
        case "imageViewer": return "image"
        case "terminal": return "square-terminal"
        case "panels": return "panels-top-left"
        }
        const configured = cleanText(tab.iconName)
        return configured !== "" ? configured : "panels-top-left"
    }

    function workspaceTabLabel(tab) {
        tab = tab || ({})
        const number = Number(tab.number || 0)
        const title = cleanText(tab.text).trim()
        if (number <= 0)
            return title
        return title === "" ? String(number) : title + " " + String(number)
    }

    function workspaceTabTextColor(active) {
        return active === true ? hostWindow.textColor : hostWindow.mutedText
    }

    function workspaceTabNumberColor() {
        return hostWindow.mutedText
    }

    function workspaceTabShortcut(tab, platformName) {
        tab = tab || ({})
        const number = Number(tab.number || 0)
        if (number < 1 || number > 10 || tab.shortcutAvailable === false)
            return ""
        return cleanText(platformName) === "osx"
                ? "\u2325" + String(number % 10) : "Alt+" + String(number % 10)
    }

    function workspaceTabToolTip(tab, platformName) {
        tab = tab || ({})
        let primary = cleanText(tab.tooltipPrimary).trim()
        const secondary = cleanText(tab.tooltipSecondary).trim()
        if (primary === "")
            primary = cleanText(tab.text).trim()
        if (secondary !== "")
            primary = primary === "" ? secondary : primary + "\n" + secondary
        const shortcut = workspaceTabShortcut(tab, platformName)
        if (primary === "")
            return shortcut
        return shortcut === "" ? primary : primary + "\t" + shortcut
    }

    function workspaceTabFontWeight() {
        return Font.Normal
    }

    function vtuiKeyModifiers(modifiers) {
        let result = 0
        if ((modifiers & Qt.ShiftModifier) !== 0)
            result |= 0x0010
        if ((modifiers & Qt.ControlModifier) !== 0
                || (Qt.platform.os === "osx"
                    && (modifiers & Qt.MetaModifier) !== 0))
            result |= 0x0008
        if ((modifiers & Qt.AltModifier) !== 0)
            result |= 0x0002
        return result
    }

    function keyBarFunctionIndex(item, fallbackIndex) {
        item = item || ({})
        const match = /^F([0-9]+)$/i.exec(cleanText(item.key).trim())
        if (match !== null) {
            const keyNumber = Number(match[1])
            if (keyNumber >= 1 && keyNumber <= 24)
                return keyNumber - 1
        }
        const semanticIndex = Number(item["index"])
        if (!isNaN(semanticIndex) && semanticIndex >= 0)
            return semanticIndex
        return Math.max(0, Number(fallbackIndex || 0))
    }

    function keyBarModifierShortcut(functionKey, modifier) {
        const flags = keyBarModifierFlags(modifier)
        return (flags & 0x0008 ? "Ctrl+" : "")
             + (flags & 0x0002 ? "Alt+" : "")
             + (flags & 0x0010 ? "Shift+" : "")
             + cleanText(functionKey).trim()
    }

    function keyBarModifierFlags(modifier) {
        const normalized = cleanText(modifier).toLowerCase().trim()
        let result = 0
        if (normalized.indexOf("shift") >= 0)
            result |= 0x0010
        if (normalized.indexOf("ctrl") >= 0
                || normalized.indexOf("control") >= 0)
            result |= 0x0008
        if (normalized.indexOf("alt") >= 0)
            result |= 0x0002
        return result
    }

    function preferredWorkspaceTabWidth(titleWidth) {
        const chromeWidth = 46
        return snapPx(Math.min(hostWindow.workspaceTabMaxWidth,
                 Math.max(hostWindow.workspaceTabMinWidth,
                          Number(titleWidth || 0) + chromeWidth)))
    }

    function richTextEscape(value) {
        return cleanText(value).replace(/&/g, "&amp;")
                               .replace(/</g, "&lt;")
                               .replace(/>/g, "&gt;")
                               .replace(/\"/g, "&quot;")
    }

    function mnemonicText(value, hotkey, accentColor) {
        const source = cleanText(value)
        const characters = []
        let mnemonicIndex = -1
        for (let index = 0; index < source.length; ++index) {
            if (source[index] !== "&") {
                characters.push(source[index])
                continue
            }
            if (index + 1 >= source.length) {
                characters.push("&")
                continue
            }
            if (source[index + 1] === "&") {
                characters.push("&")
                ++index
                continue
            }
            mnemonicIndex = characters.length
            characters.push(source[++index])
        }

        if (mnemonicIndex < 0 && cleanText(hotkey) !== "") {
            const wanted = cleanText(hotkey).toLocaleLowerCase()
            for (let index = 0; index < characters.length; ++index) {
                if (characters[index].toLocaleLowerCase() === wanted) {
                    mnemonicIndex = index
                    break
                }
            }
        }

        let result = ""
        for (let index = 0; index < characters.length; ++index) {
            const escaped = richTextEscape(characters[index])
            result += index === mnemonicIndex
                    ? "<font color=\"" + (accentColor === undefined ? hostWindow.dialogAccent : accentColor) + "\">"
                      + escaped + "</font>" : escaped
        }
        return result
    }

    function runsText(runs) {
        if (!runs)
            return ""
        let result = ""
        for (let index = 0; index < runs.length; ++index)
            result += cleanText(runs[index].text)
        return result
    }

    function rowText(row) {
        if (!row)
            return ""
        return row.text !== undefined ? cleanText(row.text)
                                      : runsText(row.runs)
    }
}
