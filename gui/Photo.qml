import QtQuick

ShaderEffect {
    required property Item source
    required property var tones
    property size extent: Qt.size(width, height)
    readonly property vector4d light: tones.light
    readonly property vector4d tone: tones.tone
    readonly property vector4d finish: tones.finish
    readonly property matrix4x4 film: tones.film
    fragmentShader: "qrc:/photo.frag.qsb"
}
