import QtQuick

Rectangle {
    width: parent.width
    gradient: Gradient {
        GradientStop { position: 0; color: win.canvasShade(.86) }
        GradientStop { position: .32; color: win.canvasShade(.72) }
        GradientStop { position: .55; color: win.canvasShade(.47) }
        GradientStop { position: .8; color: win.canvasShade(.11) }
        GradientStop { position: 1; color: win.canvasShade(0) }
    }
}
