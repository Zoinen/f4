pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import ZoinGallery.Native 1.0 as ZGN

Item {
    id: root

    required property ApplicationWindow hostWindow
    required property var frame
    required property string fileName
    required property bool showIcon
    required property string prefix
    readonly property int logicalSize: 16
    readonly property real iconSize: hostWindow.snapPx(logicalSize)
    readonly property var style: frame.fileStyle || ({})
    readonly property var resolved: {
        if (!showIcon || !fileName)
            return {}
        const localPath = hostWindow.cleanText(frame.localPath)
        if (typeof qtIcons.resolveFileStyle === "function") {
            // Re-evaluate the catalog choice when the user changes icon sets.
            const revision = qtIcons.revision
            return qtIcons.resolveFileStyle(style, {localPath, name: fileName},
                                            logicalSize, hostWindow.iconDevicePixelRatio, 0, false)
        }
        return {icon: hostWindow.fileIconSource(localPath, fileName, false, logicalSize, 0),
                tintIcon: qtIcons.fileIconsAreFullColor !== true}
    }
    readonly property url iconSource: resolved.icon || ""
    readonly property bool fullColor: {
        const source = iconSource.toString()
        return !hostWindow.galleryThemePalette.entryIconTinted(resolved.tintIcon,
            qtIcons.system || resolver.isSystemFileSource(source),
            resolver.isMonochrome(resolved.iconKey || "", source))
    }
    readonly property color tint: hostWindow.cleanText(frame.iconColor).trim()
                                  || hostWindow.galleryMutedTextColor

    ZGN.GalleryIconResolver { id: resolver }
    // Use the panel's compact artwork, including its aspect-fitted provider
    // canvas. For direct SVGs let the decoder derive height from the viewBox.
    readonly property url artworkSource: hostWindow.galleryThemePalette.entryIconSource(
        hostWindow.iconProvider, resolver, resolved.iconKey || "", iconSource,
        logicalSize, hostWindow.iconDevicePixelRatio, fullColor ? "" : tint, true, false)
    readonly property size rasterSize: Qt.size(logicalSize,
        artworkSource.toString().startsWith("image://") ? logicalSize : 0)

    objectName: prefix + "Icon"
    width: hostWindow.snapPx(18)
    height: width
    visible: iconSource.toString() !== ""

    Image {
        id: artwork
        objectName: root.prefix + "SystemIcon"
        anchors.centerIn: parent
        width: root.iconSize
        height: width
        source: root.fullColor ? root.artworkSource : ""
        sourceSize: root.rasterSize
        fillMode: Image.PreserveAspectFit
        smooth: false
        mipmap: false
        asynchronous: true
        visible: root.fullColor
        transform: Translate {
            x: root.hostWindow.dialogPixelOffsetX(artwork, root.hostWindow.contentItem)
            y: root.hostWindow.dialogPixelOffsetY(artwork, root.hostWindow.contentItem)
        }
    }

    ZGN.GalleryIconImage {
        id: glyph
        objectName: root.prefix + "LucideIcon"
        anchors.centerIn: parent
        width: root.iconSize
        height: width
        visible: !root.fullColor || artwork.status !== Image.Ready
        source: root.fullColor
                ? root.hostWindow.lucideIconSource("file", root.logicalSize, root.tint)
                : root.artworkSource
        sourceSize: root.fullColor ? Qt.size(root.logicalSize, root.logicalSize) : root.rasterSize
        fillMode: Image.PreserveAspectFit
        color: root.tint
        transform: Translate {
            x: root.hostWindow.dialogPixelOffsetX(glyph, root.hostWindow.contentItem)
            y: root.hostWindow.dialogPixelOffsetY(glyph, root.hostWindow.contentItem)
        }
    }
}
