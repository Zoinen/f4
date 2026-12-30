.pragma library

// Some platforms omit KeypadModifier for Clear when Num Lock is off.
function isKeypad5(event) {
    return (event.key === Qt.Key_5 && event.modifiers === Qt.KeypadModifier)
            || (event.key === Qt.Key_Clear && !(event.modifiers & ~Qt.KeypadModifier))
}
