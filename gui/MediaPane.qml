import QtQuick
import Lunar.Video 1.0

Item {
    id: pane
    property string title
    property string sourceFile
    property bool secondary: false
    property bool paused: false
    property bool muted: false
    property bool reversed: false
    property bool looping: false
    property bool ended: false
    property bool buffering: false
    property real duration: 0
    property real position: 0
    property real speed: 1
    property real volume: 80
    property real vw: 0
    property real vh: 0
    property real degrees: 0
    property string subText
    property string videoCodec
    property string audioCodec
    property string decoder
    property string renderer: "cpu"
    property int dropped: 0
    property int decoderDropped: 0
    property real fps: 0
    property real buffered: 0
    property string track: "no"
    property string audioTrack: "no"
    property var tracks: []
    readonly property bool autoSubtitles: !host.asset.audio && (studio.config.options || {})["sub-pos"] === undefined
    readonly property int subPosition: host.transport ? 100 - Math.round(host.transport.opacity * Math.min(36, Math.ceil(100 * host.transport.height / Math.max(1, height)))) : 100
    onSubPositionChanged: if (sourceFile && autoSubtitles)
        setValue("sub-pos", subPosition)
    signal started
    signal frameGrabbed(string path, string task)
    function command(args) {
        player.command(args);
    }
    function setValue(name, value) {
        player.setValue(name, String(value));
    }
    function seek(t, exact) {
        command(["seek", String(Math.max(0, t)), exact ? "absolute+exact" : "absolute+keyframes"]);
    }
    function start(path, other) {
        sourceFile = path;
        secondary = other;
        const options = Object.assign({}, studio.config.options || {});
        if (autoSubtitles)
            options["sub-pos"] = subPosition;
        player.start(path, options, other || studio.smoke);
    }
    function capture(file, task) {
        player.grabFrame(file, task);
    }
    Player {
        id: player
        anchors.fill: parent
        onProperty: function (name, v) {
            switch (name) {
            case "media-title":
                pane.title = v;
                break;
            case "time-pos":
                pane.position = v;
                break;
            case "duration":
                pane.duration = v;
                break;
            case "pause":
                pane.paused = v;
                break;
            case "mute":
                pane.muted = v;
                break;
            case "speed":
                pane.speed = v;
                break;
            case "volume":
                pane.volume = v;
                break;
            case "eof-reached":
                pane.ended = v;
                break;
            case "paused-for-cache":
                pane.buffering = v;
                break;
            case "play-direction":
                pane.reversed = v === "backward";
                break;
            case "loop-file":
                pane.looping = v !== "no" && v !== "0";
                break;
            case "video-params/w":
                pane.vw = v;
                break;
            case "video-params/h":
                pane.vh = v;
                break;
            case "video-params/rotate":
                pane.degrees = v;
                break;
            case "video-codec":
                pane.videoCodec = v;
                break;
            case "audio-codec-name":
                pane.audioCodec = v;
                break;
            case "renderer":
                pane.renderer = v;
                break;
            case "hwdec-current":
                pane.decoder = v;
                break;
            case "frame-drop-count":
                pane.dropped = v;
                break;
            case "decoder-frame-drop-count":
                pane.decoderDropped = v;
                break;
            case "estimated-vf-fps":
                pane.fps = v;
                break;
            case "demuxer-cache-duration":
                pane.buffered = v;
                break;
            case "sub-text":
                pane.subText = v;
                break;
            case "track-list":
                pane.tracks = v;
                break;
            case "aid":
                pane.audioTrack = v;
                break;
            case "sid":
                pane.track = v;
                break;
            }
        }
        onFailure: function (reason) {
            if (pane.secondary)
                studio.fail(reason);
            else if (host.player === pane)
                studio.playbackFailed(reason);
        }
        onWarning: function (reason) {
            studio.toast(reason);
        }
        onPlaying: {
            if (!pane.secondary)
                studio.presented();
            pane.started();
        }
        onSnapshot: function (file, task) {
            pane.frameGrabbed(file, task);
        }
    }
}
