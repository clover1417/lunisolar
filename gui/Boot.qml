import QtQuick
import QtQuick.Window
import QtQuick.Controls

ApplicationWindow {
    id: host
    required property bool deferTools
    visible: true
    minimumWidth: 480
    minimumHeight: 360
    width: cfg.fit ? Math.max(minimumWidth, Number(cfg.fit.split("x")[0])) : Math.min(Screen.width * 0.83, 1180)
    height: cfg.fit ? Math.max(minimumHeight, Number(cfg.fit.split("x")[1])) : Math.min(Screen.height * 0.85, 780)
    title: (asset.name ? asset.name + "  ·  " : "") + "Lunar"
    color: view.item && view.item.imageReady && view.item.editing ? theme.canvas : studio.viewerPreferences.background || theme.canvas
    font.family: "Adwaita Sans"
    font.pixelSize: 14
    readonly property var theme: studio.theme
    palette.text: theme.bright
    palette.windowText: theme.bright
    palette.placeholderText: theme.soft
    palette.base: theme.raised
    palette.buttonText: theme.bright
    palette.button: theme.raised
    palette.window: theme.panel
    palette.highlight: theme.accent
    palette.highlightedText: theme.canvas
    palette.shadow: "black"
    palette.light: "white"
    palette.toolTipBase: theme.raised
    palette.toolTipText: theme.bright

    Shortcut {
        sequence: "Ctrl+Q"
        context: Qt.ApplicationShortcut
        onActivated: host.close()
    }
    readonly property var cfg: studio.config
    readonly property var asset: studio.info
    readonly property alias photo: picture
    readonly property var player: mediaPane.item
    readonly property var transport: view.item ? view.item.transport : null
    property string startupError: ""
    function playbackReport() {
        return view.item ? view.item.playbackReport() : "";
    }
    onClosing: function(event) {
        if (view.item)
            view.item.handleClosing(event);
    }
    Component.onCompleted: if (cfg.fullscreen)
        showFullScreen()
    Connections {
        target: studio
        function onError(message) {
            if (!view.item)
                host.startupError = message;
        }
    }

    // Keep the same texture when the interactive canvas takes over.
    Image {
        id: picture
        parent: view.item ? view.item.photoParent : host.contentItem
        anchors.fill: parent
        fillMode: view.item ? Image.Stretch : Image.PreserveAspectFit
        visible: !view.item || !!view.item.shownTones.neutral
        source: host.asset.loaded && !host.asset.video && !(view.item && view.item.motionReady) ? "image://media/photo" + studio.raster : ""
        cache: false
        readonly property real scaleOnScreen: view.item ? view.item.pixelScale : Math.min(width / (host.asset.width || 1), height / (host.asset.height || 1)) * Screen.devicePixelRatio
        smooth: scaleOnScreen < 3
        mipmap: scaleOnScreen < 0.4
    }

    Loader {
        id: mediaPane
        parent: view.item ? view.item.videoParent : host.contentItem
        anchors.fill: parent
        z: -1
        opacity: host.asset.audio && host.player && !host.player.vw ? 0 : 1
        active: host.asset.video && host.asset.loaded
        source: "MediaPane.qml"
        onLoaded: item.start(host.asset.file, false)
        onStatusChanged: if (status === Loader.Error)
            studio.playbackFailed("Playback module unavailable")
    }

    Loader {
        id: view
        anchors.fill: parent
        focus: true
        asynchronous: host.deferTools && !host.cfg.edit && !host.cfg.compare
        source: "Main.qml"
        onLoaded: {
            host.deferTools = false;
            if (host.startupError)
                item.errorText = host.startupError;
        }
        onStatusChanged: if (status === Loader.Error)
            Qt.exit(1)
    }
}
