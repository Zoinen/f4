pragma ComponentBehavior: Bound

import QtQuick
import ZoinGallery.PixelGrid 1.0

Item {
    id: root
    objectName: "terminalBoxRun"
    required property string glyphs
    required property color ink
    required property real cellWidth
    required property real dpr
    transform: Translate {
        x: root.PixelGridAlignment.offsetX
        y: root.PixelGridAlignment.offsetY
    }

    // Measure both edges in the original cell grid. Rounding just the size
    // after snapping the origin would lose a pixel at fractional scale.
    readonly property var strokes: {
        const phaseX = -PixelGridAlignment.offsetX * dpr
        const heightPx = Math.round((height - PixelGridAlignment.offsetY) * dpr)
        const cx = column => Math.round(column * cellWidth * dpr + phaseX)
        const light = "─│┌┐└┘├┤┬┴┼"
        const heavy = "━┃┏┓┗┛┣┫┳┻╋"
        const rectangles = []
        for (let i = 0; i < glyphs.length; ++i) {
            let glyph = glyphs[i]
            const heavyIndex = heavy.indexOf(glyph)
            const thickness = Math.max(1, Math.round(dpr)) * (heavyIndex < 0 ? 1 : 2)
            if (heavyIndex >= 0)
                glyph = light[heavyIndex]
            const left = cx(i)
            let right = cx(i + 1)
            const midX = Math.floor((left + right - thickness) / 2)
            const midY = Math.floor((heightPx - thickness) / 2)
            if (glyph === "─") {
                // One rectangle for the entire horizontal side of a panel.
                while (i + 1 < glyphs.length && glyphs[i + 1] === glyphs[i])
                    ++i
                right = cx(i + 1)
            }
            if (glyph !== "│") {
                const x0 = "─┐┘┤┬┴┼".includes(glyph) ? left : midX
                const x1 = "─┌└├┬┴┼".includes(glyph) ? right : midX + thickness
                rectangles.push(Qt.rect(x0 / dpr, midY / dpr, (x1 - x0) / dpr, thickness / dpr))
            }
            if (glyph !== "─") {
                const y0 = "│└┘├┤┴┼".includes(glyph) ? 0 : midY
                const y1 = "│┌┐├┤┬┼".includes(glyph) ? heightPx : midY + thickness
                rectangles.push(Qt.rect(midX / dpr, y0 / dpr, thickness / dpr, (y1 - y0) / dpr))
            }
        }
        return rectangles
    }

    Repeater {
        model: root.strokes.length
        delegate: Rectangle {
            required property int index
            readonly property rect stroke: root.strokes[index] || Qt.rect(0, 0, 0, 0)
            objectName: "terminalBoxStroke"
            x: stroke.x
            y: stroke.y
            width: stroke.width
            height: stroke.height
            color: root.ink
        }
    }
}
