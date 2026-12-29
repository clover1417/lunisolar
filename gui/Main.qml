import QtQuick
import QtQuick.Window
import Lunar.Ink 1.0
import QtQuick.Controls
import QtQuick.Layouts

LunarWindow {
    id: win
    readonly property alias photoParent: photoHolder
    readonly property var photo: host.photo
    readonly property var cfg: studio.config
    readonly property var asset: studio.info
    readonly property bool full: host.visibility === Window.FullScreen
    onFullChanged: idle.wake()
    readonly property bool ready: asset.loaded
    readonly property bool imageReady: ready && !asset.video
    readonly property bool wide: width >= 700
    readonly property bool cropping: crop.visible && crop.changed
    readonly property bool hasSelection: vectors.count > 0
    function removeMark() {
        vectors.remove();
    }
    function duplicateMark() {
        vectors.duplicate();
    }
    function arrange(front) {
        if (front)
            vectors.toFront();
        else
            vectors.toBack();
    }
    property var toning: null
    property bool showOriginal: false
    readonly property var tones: toning || studio.grade
    readonly property bool adjusted: Object.keys(tones).some(key => key !== "filter" && key !== "intensity" && tones[key] !== 0)
    readonly property var shownTones: studio.uniforms(showOriginal ? {} : tones)
    function previewTone(name, value) {
        toning = Object.assign({}, tones, {
            [name]: value
        });
    }
    function settleTone() {
        const wanted = toning;
        if (wanted)
            studio.setGrade(wanted);
        toning = null;
    }
    function resetTones() {
        studio.setGrade({
            filter: tones.filter,
            intensity: tones.intensity
        });
    }
    function chooseTool(t) {
        if (cropping && t !== "crop")
            crop.apply();
        if (t === "picker" && tool !== "picker")
            samplerTool = tool;
        vectors.finish();
        if (reader.active && t !== "ocr")
            reader.leave();
        canvasKeys.forceActiveFocus();
        if (t === "crop" && tool !== "crop")
            resetView();
        tool = t;
    }
    onPanelChanged: if (panel) {
        chrome = true;
        if (playbackPopup)
            playbackPopup.close();
    } else {
        canvasKeys.forceActiveFocus();
        idle.restart();
    }
    readonly property bool pickingText: reader.active
    readonly property var player: host.player
    readonly property alias videoParent: stage
    readonly property alias transport: controls
    function playbackReport() {
        if (!player)
            return "";
        return JSON.stringify({
            seconds: at(player.position),
            fps: at(player.fps),
            volume: at(player.volume),
            length: at(player.duration),
            speed: player.speed,
            reverse: player.reversed,
            hwdec: player.decoder,
            gpu: player.renderer,
            decoder_drops: player.decoderDropped,
            renderer_drops: player.dropped
        });
    }
    readonly property var otherPlayer: comparison.item
    readonly property real fitRatio: imageReady ? Math.min(stage.width / asset.width, stage.height / asset.height) : 1
    readonly property real shownScale: fitRatio * (reader.visible ? zoom : visualZoom)
    readonly property real pixelScale: shownScale * vectors.density
    function onPixel(position, start) {
        return Math.round((position + start) * vectors.density) / vectors.density - start;
    }
    function actualSize() {
        zoomCenter(1 / pixelScale);
    }
    readonly property bool glide: motion && !reader.visible && !interaction.pressed && !vectors.busy && imageReady
    property real visualZoom: zoom
    property real visualX: panX
    property real visualY: panY
    component ViewMotion: NumberAnimation {
        duration: win.glide ? win.dismissTime : 0
        easing.type: Easing.OutCubic
    }
    Behavior on visualZoom { ViewMotion {} }
    Behavior on visualX { ViewMotion {} }
    Behavior on visualY { ViewMotion {} }
    property real zoom: 1
    property real panX: 0
    property real panY: 0
    property real divider: 0.5
    property bool chrome: true
    function toggleControls() {
        if (playbackPopup)
            playbackPopup.close();
        chrome = !chrome || hiddenControls;
        if (!chrome)
            notice.stop();
        canvasKeys.forceActiveFocus();
        idle.wake();
    }
    property Item pointedTool
    property var playbackPopup: null
    property bool editing: cfg.edit === true
    property alias tool: vectors.tool
    property string samplerTool: "pen"
    readonly property var brush: vectors.look
    readonly property color ink: brush.ink || "white"
    readonly property int strokeSize: brush.size || 1
    function setInk(c) {
        vectors.setInk(c);
        vectors.settle();
    }
    function setPigment(c) {
        setInk(Qt.rgba(c.r, c.g, c.b, ink.a));
    }
    function setStrokeSize(n) {
        vectors.setSize(n);
    }
    property bool comparePicking: false
    property string errorText: ""
    property string panel: ""
    property string resultText: ""
    property real trimIn: 0
    property real trimOut: 0
    readonly property bool hasCut: !!player && (trimIn > 0 || (trimOut > 0 && trimOut < player.duration))
    property var pending
    property var configured: cfg.modules || ({})
    property string updating: ""
    property bool turnOn: false
    function updateModule(key, on) {
        if (studio.busy)
            return;
        updating = key;
        turnOn = on;
        studio.request("modules", [on ? "enable" : "disable", key]);
    }
    property bool skipClose: false
    readonly property bool typingValue: !!activeFocusItem && activeFocusItem instanceof TextInput
    property bool spaceHeld: false
    property string colorText: ""
    property int direction: 1
    property bool loopingSlides: false
    property bool showMotion: asset.animation && !editing
    readonly property bool motionReady: showMotion && animation.status === Image.Ready
    readonly property var extensionNames: cfg.extensions || []
    readonly property bool canCapture: studio.hasSolar && enabledFeature("capture")
    readonly property bool canRecord: studio.hasSolar && enabledFeature("record")
    function enabledFeature(key) {
        return !cfg.modules || cfg.modules[key] !== false;
    }
    function chooseSize() {
        dialogs().resize.open();
    }
    function chooseFolder() {
        dialogs().directory.open();
    }
    function filePicker(comp) {
        comparePicking = comp;
        dialogs().fileOpen.open();
    }
    property bool restedBefore: false
    function toast(s) {
        message.text = s;
        notice.restart();
    }
    function confirm(fn) {
        if (studio.dirty) {
            pending = fn;
            dialogs().confirmLoss.open();
        } else
            fn();
    }
    function browse(n) {
        if (asset.count < 2)
            return;
        direction = n;
        confirm(function () {
            studio.next(n);
        });
    }
    function toggleFull() {
        if (full)
            host.showNormal();
        else
            host.showFullScreen();
    }
    function resetView() {
        zoom = 1;
        panX = 0;
        panY = 0;
    }
    function zoomAt(x, y, factor) {
        if (!imageReady)
            return;
        let old = zoom;
        zoom = Math.max(0.1, Math.min(Math.max(32, 5 / fitRatio), old * factor));
        panX = x - stage.width / 2 - (x - stage.width / 2 - panX) * zoom / old;
        panY = y - stage.height / 2 - (y - stage.height / 2 - panY) * zoom / old;
        clampPan();
    }
    function clampPan() {
        const cx = Math.max(0, ((asset.width || 1) * fitRatio * zoom - stage.width) / 2);
        const cy = Math.max(0, ((asset.height || 1) * fitRatio * zoom - stage.height) / 2);
        panX = Math.max(-cx, Math.min(panX, cx));
        panY = Math.max(-cy, Math.min(panY, cy));
    }
    function panBy(x, y) {
        panX += x;
        panY += y;
        clampPan();
    }
    function zoomCenter(f) {
        zoomAt(stage.width / 2, stage.height / 2, f);
    }
    function openEdit() {
        if (!ready || !enabledFeature("annotation"))
            return;
        if (cropping)
            crop.apply();
        vectors.finish();
        if (studio.comparing)
            studio.compare("");
        editing = !editing;
        chrome = true;
        panel = "";
        resetView();
        loopingSlides = false;
        tool = "pen";
        if (player && editing) {
            canvasKeys.forceActiveFocus();
            if (trimOut <= trimIn)
                trimOut = player.duration;
            both("pause", "yes");
        }
    }
    function both(k, v) {
        if (player)
            player.setValue(k, v);
        if (otherPlayer)
            otherPlayer.setValue(k, v);
    }
    function movePlayhead(a) {
        if (player && editing && controls.item)
            controls.item.endPreview();
        if (player)
            player.command(a);
        if (otherPlayer)
            otherPlayer.command(a);
    }
    function playPause() {
        if (!player)
            return;
        if (editing && controls.item) {
            if (player.paused || player.ended) {
                controls.item.preview();
                return;
            }
            controls.item.endPreview();
        }
        if (player.ended) {
            seek(player.reversed ? player.duration : 0, true);
            both("pause", "no");
        } else
            both("pause", player.paused ? "no" : "yes");
    }
    function addVolume(step) {
        if (player.muted)
            player.setValue("mute", "no");
        player.command(["add", "volume", String(step)]);
        showVolume();
    }
    function showVolume() {
        toast("Volume " + Math.round(player.volume) + "%");
    }
    function seek(s, exact) {
        if (player)
            player.seek(s, exact);
        if (otherPlayer)
            otherPlayer.seek(s, exact);
    }
    function at(t) {
        return Math.round(t * 1000) / 1000;
    }
    function trimTime(t) {
        const ms = Math.max(0, Math.round(t * 1000));
        return fmt(ms / 1000) + "." + String(ms % 1000).padStart(3, "0");
    }
    function fmt(t) {
        let n = Math.max(0, Math.floor(t || 0));
        let sec = String(n % 60).padStart(2, "0");
        return (n >= 3600 ? Math.floor(n / 3600) + ":" : "") + String(Math.floor(n / 60) % 60).padStart(2, "0") + ":" + sec;
    }
    function togglePanel(p) {
        panel = panel === p ? "" : p;
        chrome = true;
    }
    function showResult(title, value) {
        resultText = value;
        panel = title;
        chrome = true;
    }
    readonly property string searchFailure: studio.searchError
    onSearchFailureChanged: {
        if (searchFailure) {
            toast(searchFailure);
            if (message.Accessible.announce)
                message.Accessible.announce(searchFailure);
        }
    }
    readonly property bool canSearch: enabledFeature("visual_search") && (!cfg.search_provider || extensionNames.indexOf(cfg.search_provider) >= 0)
    function settleEdits() {
        vectors.finish();
        if (crop.visible)
            crop.apply();
    }
    function copyPixels() {
        if (!ready || asset.audio || vectors.busy)
            return;
        settleEdits();
        if (player)
            frame("copy");
        else if (editing && vectors.copy())
            toast("Image and selected marks copied");
        else
            studio.copy();
    }
    function handleFrame(path, frameTask) {
        if (frameTask === "edit")
            studio.editFrame(path);
        else if (frameTask === "copy")
            studio.copy(path);
        else if (frameTask === "lens")
            studio.lens(path);
        else if (frameTask === "text")
            reader.start(path);
    }
    function frame(action) {
        if (!player || studio.busy)
            return;
        player.capture(studio.frameFile(), action);
    }
    function visualSearch() {
        if (!ready || asset.audio || !canSearch || vectors.busy || studio.searching || studio.busy || reader.active)
            return;
        settleEdits();
        if (player) {
            both("pause", "yes");
            frame("lens");
        } else
            studio.lens("");
    }
    function single(t) {
        if (!imageReady)
            return;
        const frame = cropping ? crop.after(t) : undefined, tilt = t === "flip" || t === "flop" ? -crop.tilt : crop.tilt;
        if (!studio.change(t))
            return;
        resetView();
        if (frame) {
            crop.area = frame;
            crop.tilt = tilt;
        }
    }
    function resizeTo(width, height) {
        const before = shownScale;
        if (!studio.change("resize", [Qt.point(width, height)]))
            return;
        resetView();
        if (before < fitRatio)
            zoom = Math.max(.1, before / fitRatio);
        toast("Resized to " + width + " × " + height);
    }
    function save() {
        if (!ready)
            return;
        if (asset.video && !enabledFeature("export"))
            return;
        settleEdits();
        dialogs().fileSave.open();
    }
    function submit(file) {
        if (!asset.video) {
            return studio.save(file);
        }
        if ((editing || trimOut > 0) && at(trimOut) <= at(trimIn)) {
            toast("End must follow start");
            return false;
        }
        let args = [studio.local(file)];
        if (trimIn > 0)
            args.push("--start", String(at(trimIn)));
        if (trimOut > 0 && (!player || trimOut < player.duration))
            args.push("--end", String(at(trimOut)));
        if (player && player.speed !== 1)
            args.push("--speed", String(player.speed));
        if (player && player.reversed)
            args.push("--reverse");
        const audioOnly = /\.(m4a|flac|wav|mp3|opus|ogg|aac)$/i.test(args[0]);
        if (player && player.muted && !asset.audio && !audioOnly)
            args.push("--mute");
        studio.request("export", args);
        return true;
    }
    function textScan() {
        if (!ready || asset.audio || !enabledFeature("text"))
            return;
        if (studio.searchError)
            studio.clearSearchError();
        if (playbackPopup)
            playbackPopup.close();
        panel = "";
        chrome = true;
        if (reader.active)
            reader.leave();
        else if (player) {
            both("pause", "yes");
            frame("text");
        } else {
            settleEdits();
            reader.start("");
        }
    }
    function dismissUi() {
        if (studio.searchError) {
            studio.clearSearchError();
            return;
        }
        if (playbackPopup) {
            playbackPopup.close();
            return;
        }
        if (labelInput.visible) {
            vectors.finish();
            return;
        }
        if (panel) {
            panel = "";
            return;
        }
        if (reader.active) {
            reader.leave();
            return;
        }
        if (!chrome) {
            toggleControls();
            return;
        }
        if (vectors.busy) {
            vectors.cancel();
            return;
        }
        if (cropping) {
            crop.reset();
            return;
        }
        if (toning) {
            toning = null;
            return;
        }
        if (tool === "picker") {
            chooseTool(samplerTool);
            return;
        }
        if (hasSelection) {
            vectors.deselect();
            return;
        }
        if (editing && imageReady && tool !== "select") {
            chooseTool("select");
            return;
        }
        if (studio.comparing) {
            studio.compare("");
            return;
        }
        if (editing) {
            editing = false;
            return;
        }
        if (full) {
            host.showNormal();
            return;
        }
        if (loopingSlides) {
            loopingSlides = false;
            return;
        }
        if (zoom !== 1) {
            resetView();
            return;
        }
        if (studio.busy)
            studio.cancel();
    }
    function handleClosing(event) {
        if (studio.dirty && !skipClose) {
            event.accepted = false;
            confirm(function () {
                skipClose = true;
                host.close();
            });
        }
    }
    property bool hasShownImage: false
    Component.onCompleted: {
        hasShownImage = imageReady;
        if (audioWave)
            waveformDelay.restart();
        idle.restart();
    }
    Connections {
        target: studio
        function onToast(s) {
            toast(s);
        }
        function onError(s) {
            errorText = s;
            toast(s);
        }
        function onReady() {
            errorText = "";
            idle.restart();
            if (hasShownImage && motion && imageReady && !studio.canUndo)
                arrive.restart();
            hasShownImage = true;
        }
        function onMediaChanged() {
            if (playbackPopup)
                playbackPopup.close();
            errorText = "";
            reader.leave();
            studio.words.forget();
            if (studio.searchError)
                studio.clearSearchError();
            hiddenControls = false;
            chrome = true;
            idle.restart();
            panel = "";
            resetView();
            divider = 0.5;
            trimIn = 0;
            trimOut = 0;
        }
        function onCompleted(task, result) {
            if (task === "modules") {
                let next = Object.assign({}, configured);
                next[updating] = turnOn;
                configured = next;
                toast("Saved for the next launch");
                return;
            }
            if (task === "export") {
                toast("Export complete");
                return;
            }
            if (task === "info") {
                showResult("File information", result);
                return;
            }
            if (result.trim())
                showResult(task.replace(/^ext:/, ""), result);
            else
                toast(task.replace(/^ext:/, "") + " completed");
        }
    }
    Timer {
        interval: 500
        running: !!otherPlayer && !!player
        repeat: true
        onTriggered: {
            if (player.paused !== otherPlayer.paused)
                otherPlayer.setValue("pause", player.paused ? "yes" : "no");
            if (Math.abs(player.position - otherPlayer.position) > 0.12 && player.position < otherPlayer.duration)
                otherPlayer.seek(player.position, true);
        }
    }
    Timer {
        interval: (prefs.slideshow_seconds || 4) * 1000
        running: loopingSlides && !reader.active
        repeat: true
        onTriggered: browse(1)
    }
    Loader {
        id: dialogLoader
        active: false
        source: "DialogHub.qml"
        anchors.fill: parent
    }
    function dialogs() {
        dialogLoader.active = true;
        return dialogLoader.item;
    }
    Shortcut {
        sequence: "Ctrl+,"
        enabled: !reader.active
        onActivated: studio.openSettings()
    }
    Shortcut {
        sequence: "Ctrl+Shift+,"
        enabled: !reader.active
        onActivated: togglePanel("Modules")
    }
    Shortcut {
        sequence: "Ctrl+O"
        onActivated: filePicker(false)
    }
    Shortcut {
        sequence: "Ctrl+Shift+O"
        onActivated: dialogs().directory.open()
        enabled: !(cfg.bindings && cfg.bindings["Ctrl+Shift+O"])
    }
    Shortcut {
        sequence: "Ctrl+V"
        enabled: !reader.active && !labelInput.visible && !win.typingValue && panel === ""
        onActivated: {
            if (editing && imageReady && vectors.paste(interaction.containsMouse ? Qt.point(interaction.mouseX, interaction.mouseY) : Qt.point(-1e6, -1e6)))
                return;
            confirm(function () {
                studio.paste();
            });
        }
    }
    Shortcut {
        sequence: "Ctrl+C"
        enabled: !labelInput.visible && !win.typingValue && panel === "" && ready && !asset.audio && !(dialogLoader.item && dialogLoader.item.modalActive)
        onActivated: reader.active ? reader.copy() : copyPixels()
    }
    Shortcut {
        sequence: "Ctrl+S"
        enabled: !reader.active && !labelInput.visible && ready && !(dialogLoader.item && dialogLoader.item.modalActive)
        onActivated: save()
    }
    Shortcut {
        sequence: "Ctrl+E"
        enabled: !reader.active && !labelInput.visible && !(dialogLoader.item && dialogLoader.item.modalActive)
        onActivated: openEdit()
    }
    Shortcut {
        sequence: "Ctrl+Z"
        enabled: !reader.active && imageReady && !labelInput.visible && !win.typingValue
        onActivated: studio.undo()
    }
    Shortcut {
        sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]
        enabled: !reader.active && imageReady && !labelInput.visible && !win.typingValue
        onActivated: studio.redo()
    }
    Shortcut {
        sequence: "F11"
        onActivated: toggleFull()
    }
    Shortcut {
        sequence: "H"
        autoRepeat: false
        enabled: win.ready && !win.asset.audio && !win.editing && !reader.active && !win.panel &&
                 !(dialogLoader.item && dialogLoader.item.modalActive)
        onActivated: win.toggleControls()
    }
    Shortcut {
        sequence: "Escape"
        enabled: !dialogLoader.item || !dialogLoader.item.modalActive
        onActivated: dismissUi()
    }
    Shortcut {
        sequence: "Ctrl+T"
        enabled: !labelInput.visible && !(dialogLoader.item && dialogLoader.item.modalActive)
        onActivated: textScan()
    }
    Instantiator {
        model: cfg.bindings && enabledFeature("extensions") ? Object.keys(cfg.bindings) : []
        delegate: Shortcut {
            required property string modelData
            sequence: modelData
            enabled: win.ready && !win.pickingText
            onActivated: studio.request("ext:" + cfg.bindings[modelData])
        }
    }
    Item {
        id: canvasKeys
        anchors.fill: parent
        focus: true
        function steer(e) {
            if (vectors.busy && (e.key === Qt.Key_Shift || e.key === Qt.Key_Alt))
                vectors.drag(Qt.point(interaction.mouseX, interaction.mouseY), e.modifiers);
        }
        Keys.onPressed: function (e) {
            if (player && [Qt.Key_Shift, Qt.Key_Control, Qt.Key_Alt, Qt.Key_AltGr, Qt.Key_Meta, Qt.Key_Super_L, Qt.Key_Super_R, Qt.Key_CapsLock, Qt.Key_Print].indexOf(e.key) < 0)
                idle.wake();
            if (player && canvasKeys.activeFocus && controls.shown &&
                    (e.key === Qt.Key_Tab || e.key === Qt.Key_Backtab)) {
                const forward = e.key === Qt.Key_Tab && !(e.modifiers & Qt.ShiftModifier);
                const target = canvasKeys.nextItemInFocusChain(forward);
                if (target && target !== canvasKeys) {
                    target.forceActiveFocus(forward ? Qt.TabFocusReason : Qt.BacktabFocusReason);
                    e.accepted = true;
                    return;
                }
            }
            if (reader.active && reader.key(e)) {
                e.accepted = true;
                return;
            }
            steer(e);
            if (!reader.active && editing && imageReady) {
                if (crop.visible ? crop.key(e.key, e.modifiers) : vectors.key(e.key, e.modifiers)) {
                    e.accepted = true;
                    return;
                }
                if (e.key === Qt.Key_X && e.modifiers === Qt.ControlModifier && vectors.copy()) {
                    vectors.remove();
                    e.accepted = true;
                    return;
                }
            }
            if (e.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))
                return;
            if (!reader.active && editing && player && controls.item && (e.key === Qt.Key_I || e.key === Qt.Key_O)) {
                controls.item.mark(e.key === Qt.Key_I);
                e.accepted = true;
                return;
            }
            switch (e.key) {
            case Qt.Key_Return:
            case Qt.Key_Enter:
                if (crop.visible)
                    crop.apply();
                break;
            case Qt.Key_BracketLeft:
            case Qt.Key_BracketRight:
                if (editing && imageReady)
                    setStrokeSize(strokeSize + (e.key === Qt.Key_BracketLeft ? -1 : 1));
                break;
            case Qt.Key_K:
                if (editing && imageReady && brush.inked && (brush.tool === tool || hasSelection))
                    editor.item.pickColor();
                break;
            case Qt.Key_S:
                if (editing && imageReady)
                    chooseTool(vectors.latest("shapes"));
                break;
            case Qt.Key_G:
                if (editing && imageReady)
                    textScan();
                break;
            case Qt.Key_X:
            case Qt.Key_L:
            case Qt.Key_O:
            case Qt.Key_T:
            case Qt.Key_P:
            case Qt.Key_H:
            case Qt.Key_E:
            case Qt.Key_D:
            case Qt.Key_A:
            case Qt.Key_C:
            case Qt.Key_V:
                if (editing && imageReady)
                    chooseTool(({
                            88: "pixelate",
                            76: "line",
                            79: "ellipse",
                            84: "text",
                            80: "pen",
                            72: "highlight",
                            69: "eraser",
                            68: "redact",
                            65: "arrow",
                            67: "crop",
                            86: "select"
                        })[e.key]);
                break;
            case Qt.Key_Left:
            case Qt.Key_Right:
                const n = e.key === Qt.Key_Left ? -1 : 1;
                if (player && !e.modifiers)
                    movePlayhead(["seek", String(n * 5), editing ? "relative+exact" : "relative"]);
                else if (!editing)
                    browse(n);
                break;
            case Qt.Key_Up:
            case Qt.Key_Down:
                if (player)
                    addVolume(e.key === Qt.Key_Up ? 5 : -5);
                else if (!editing)
                    browse(e.key === Qt.Key_Up ? -1 : 1);
                break;
            case Qt.Key_Space:
                if (!e.isAutoRepeat) {
                    if (player)
                        playPause();
                    else if (editing)
                        spaceHeld = true;
                    else
                        toggleControls();
                }
                break;
            case Qt.Key_PageDown:
                browse(1);
                break;
            case Qt.Key_PageUp:
                browse(-1);
                break;
            case Qt.Key_Period:
                movePlayhead(["frame-step"]);
                break;
            case Qt.Key_Comma:
                movePlayhead(["frame-back-step"]);
                break;
            case Qt.Key_Plus:
            case Qt.Key_Equal:
                zoomCenter(1.2);
                break;
            case Qt.Key_Minus:
                zoomCenter(1 / 1.2);
                break;
            case Qt.Key_0:
                resetView();
                break;
            case Qt.Key_1:
                actualSize();
                break;
            case Qt.Key_R:
                if (editing && imageReady)
                    chooseTool("rect");
                else
                    single("rotate");
                break;
            case Qt.Key_F:
                if (editing && imageReady)
                    chooseTool("filters");
                else
                    toggleFull();
                break;
            case Qt.Key_J:
                if (editing && imageReady)
                    chooseTool("adjust");
                break;
            case Qt.Key_M:
                if (player)
                    player.command(["cycle", "mute"]);
                break;
            case Qt.Key_I:
                if (editing && imageReady && enabledFeature("color") && brush.inked && (hasSelection || brush.tool === tool))
                    editor.item.sample();
                else if (ready && enabledFeature("metadata"))
                    studio.request("info", ["--json"]);
                break;
            case Qt.Key_U:
                if (editing && imageReady)
                    chooseTool("blur");
                break;
            case Qt.Key_B:
                togglePanel("Files");
                break;
            default:
                return;
            }
            e.accepted = true;
        }
        Keys.onReleased: function (e) {
            steer(e);
            if (e.key === Qt.Key_Space && !e.isAutoRepeat)
                spaceHeld = false;
        }
        DropArea {
            anchors.fill: parent
            onDropped: function (drop) {
                if (drop.hasUrls) {
                    const paths = drop.urls.map(u => studio.local(u));
                    confirm(function () {
                        studio.open(paths);
                    });
                    drop.acceptProposedAction();
                }
            }
        }
    }
    Item {
        id: stage
        anchors.fill: parent
        clip: !editing
        readonly property real inset: win.imageReady && win.editing ? (win.compact ? 10 : 16) : 0
        anchors.leftMargin: inset + (editor.item ? editor.item.dockWidth : 0)
        property real editorTop: inset + (editor.item ? editor.item.headerHeight : 0)
        anchors.topMargin: reader.active && !editor.item ? reader.barHeight : editorTop
        anchors.bottomMargin: asset.audio && ready ? controls.height : inset
        anchors.rightMargin: (side.opened && wide ? side.width : 0) + inset
        component DockMotion: NumberAnimation {
            duration: win.editing ? 0 : win.revealTime
            easing.type: Easing.OutCubic
        }
        Behavior on anchors.leftMargin { DockMotion {} }
        Behavior on editorTop { DockMotion {} }
        Behavior on anchors.rightMargin { DockMotion {} }
        Behavior on anchors.bottomMargin { DockMotion {} }
        onWidthChanged: clampPan()
        onHeightChanged: clampPan()
        Connections {
            target: player
            ignoreUnknownSignals: true
            function onDurationChanged() {
                if (audioWave)
                    waveformDelay.restart();
                if (editing && player && !trimOut)
                    trimOut = player.duration;
            }
            function onPositionChanged() {
                if (studio.searchError)
                    studio.clearSearchError();
            }
            function onVolumeChanged() {
                if (notice.running && message.text.startsWith("Volume "))
                    showVolume();
            }
            function onPausedChanged() {
                hiddenControls = false;
                idle.restart();
            }
            function onStarted() {
                if (audioWave)
                    waveformDelay.restart();
                idle.restart();
                if (editing && player) {
                    both("pause", "yes");
                    trimOut = player.duration;
                }
            }
            function onFrameGrabbed(file, task) {
                handleFrame(file, task);
            }
        }
        Loader {
            active: !!(asset.audio && player && !player.vw)
            anchors.fill: parent
            source: "Album.qml"
        }
        Image {
            visible: imageReady && !editing && !studio.comparing && !showMotion && zoom === 1
            anchors.fill: parent
            source: visible ? "image://media/ambient" + studio.raster : ""
            cache: false
            opacity: .14
        }
        Item {
            id: port
            anchors.fill: parent
            clip: editing
            Item {
                id: surface
                width: (asset.width || 1) * shownScale
                height: (asset.height || 1) * shownScale
                x: onPixel((stage.width - width) / 2 + (reader.visible ? panX : visualX), stage.x)
                y: onPixel((stage.height - height) / 2 + (reader.visible ? panY : visualY), stage.y)
                visible: imageReady
                clip: crop.tilt !== 0
                Item {
                    id: photoHolder
                    anchors.fill: parent
                    rotation: crop.tilt
                    scale: vectors.growth
                    Photo {
                        anchors.fill: parent
                        visible: !photo.visible && !showMotion
                        source: photo
                        tones: shownTones
                        extent: Qt.size(asset.width || 1, asset.height || 1)
                    }
                }
                AnimatedImage {
                    id: animation
                    anchors.fill: parent
                    source: imageReady && showMotion ? asset.url : ""
                    asynchronous: true
                    cache: false
                    playing: visible
                }
                ParallelAnimation {
                    id: arrive
                    NumberAnimation {
                        target: surface
                        property: "opacity"
                        from: 0.76
                        to: 1
                        duration: 110
                        easing.type: Easing.OutQuad
                    }
                    NumberAnimation {
                        target: surface
                        property: "scale"
                        from: 0.99
                        to: 1
                        duration: 145
                        easing.type: Easing.OutCubic
                    }
                }
            }
        }
        Ink {
            id: vectors
            anchors.fill: parent
            anchors.margins: -stage.inset
            visible: imageReady && !showMotion && (studio.canUndo || editing)
            editing: win.editing
            origin: Qt.point(surface.x + stage.inset, surface.y + stage.inset)
            port: Qt.rect(stage.inset, stage.inset, stage.width, stage.height)
            ratio: shownScale
            tilt: crop.tilt
            Component.onCompleted: bind(studio)
        }
        Item {
            id: secondLayer
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            visible: studio.comparing && !reader.active
            width: parent.width * (1 - divider)
            clip: true
            Rectangle {
                color: win.color
                anchors.fill: parent
            }
            Image {
                source: imageReady && studio.comparing ? "image://media/other" + studio.revision : ""
                x: surface.x - secondLayer.x
                y: surface.y
                width: surface.width
                height: surface.height
                fillMode: Image.PreserveAspectFit
                cache: false
            }
            Loader {
                id: comparison
                active: !!win.player && studio.comparing
                source: "MediaPane.qml"
                anchors.right: parent.right
                width: stage.width
                height: stage.height
                onLoaded: item.start(studio.other, true)
            }
        }
        MouseArea {
            id: interaction
            enabled: !reader.active
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
            anchors.margins: -stage.inset
            property point previous
            property bool dragPan: false
            cursorShape: brushCursor.visible ? Qt.BlankCursor : !ready ? Qt.ArrowCursor : editing && imageReady && !spaceHeld && !dragPan && tool !== "adjust" && tool !== "filters" ? tool === "ocr" || tool === "picker" ? Qt.CrossCursor : vectors.cursor : imageReady && (zoom > 1 || dragPan) ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor
            function pixel(m) {
                return {
                    x: Math.max(0, Math.min(asset.width, (m.x + x - surface.x) / shownScale)),
                    y: Math.max(0, Math.min(asset.height, (m.y + y - surface.y) / shownScale))
                };
            }
            onWheel: function (w) {
                if (imageReady)
                    zoomAt(w.x + x, w.y + y, Math.pow(1.16, w.angleDelta.y / 120));
                else if (player)
                    addVolume(w.angleDelta.y / 24);
            }
            onPressed: function (m) {
                previous = Qt.point(m.x, m.y);
                dragPan = false;
                if (m.button === Qt.RightButton) {
                    showMenu(interaction.mapToItem(win.contentItem, m.x, m.y));
                    return;
                }
                if (!imageReady)
                    return;
                if (!editing || spaceHeld || m.button === Qt.MiddleButton || tool === "adjust" || tool === "filters") {
                    dragPan = true;
                    return;
                }
                const at = Qt.point(m.x + x, m.y + y);
                const over = at.x >= surface.x && at.y >= surface.y && at.x < surface.x + surface.width && at.y < surface.y + surface.height;
                const p = pixel(m);
                if (tool === "picker") {
                    const c = over ? studio.sample(Math.floor(p.x), Math.floor(p.y)) : "";
                    if (c) {
                        studio.copyText(c);
                        if (editor.item && editor.item.samplingFill) {
                            vectors.setFill(Qt.color(c));
                            editor.item.samplingFill = false;
                        } else
                            setPigment(Qt.color(c));
                        studio.keepColor(Qt.color(c));
                        chooseTool(samplerTool);
                        toast(c + " copied");
                    }
                } else if (over || tool === "select" || labelInput.visible)
                    vectors.press(Qt.point(m.x, m.y), m.modifiers, false);
                if (!labelInput.visible)
                    canvasKeys.forceActiveFocus();
            }
            onPositionChanged: function (m) {
                if (!imageReady)
                    return;
                if (dragPan && pressed) {
                    panBy(m.x - previous.x, m.y - previous.y);
                    previous = Qt.point(m.x, m.y);
                } else if (vectors.busy)
                    vectors.drag(Qt.point(m.x, m.y), m.modifiers);
                else if (editing && tool === "picker") {
                    const p = pixel(m);
                    colorText = studio.sample(Math.floor(p.x), Math.floor(p.y));
                } else if (editing)
                    vectors.hover(Qt.point(m.x, m.y));
            }
            onReleased: function (m) {
                dragPan = false;
                if (m.button === Qt.LeftButton)
                    vectors.release(Qt.point(m.x, m.y), m.modifiers);
            }
            onCanceled: {
                dragPan = false;
                vectors.cancel();
            }
            onExited: vectors.leave()
            onClicked: function (m) {
                if (player && m.button === Qt.LeftButton) {
                    restedBefore = player.paused && !player.ended;
                    if (chrome)
                        playPause();
                    else
                        toggleControls();
                } else if (!chrome && m.button === Qt.LeftButton) {
                    toggleControls();
                } else if (imageReady && !editing && m.button === Qt.LeftButton && zoom <= 1) {
                    hiddenControls = !hiddenControls;
                    idle.restart();
                }
            }
            onDoubleClicked: function (m) {
                if (m.button !== Qt.LeftButton)
                    return;
                if (editing) {
                    if (tool === "select" && !spaceHeld)
                        vectors.press(Qt.point(m.x, m.y), m.modifiers, true);
                    return;
                }
                if (imageReady) {
                    if (zoom === 1)
                        zoomAt(m.x, m.y, Math.abs(fitRatio - 1) < 0.05 ? 2 : 1 / fitRatio);
                    else
                        resetView();
                } else if (player) {
                    // The first click of the two has already switched between play and pause.
                    both("pause", restedBefore ? "yes" : "no");
                    toggleFull();
                }
            }
        }
        Repeater {
            model: win.imageReady && win.asset.count > 1 && !win.editing && !studio.comparing && win.zoom <= 1 ? 2 : 0
            Tool {
                required property int index
                anchors.verticalCenter: parent.verticalCenter
                x: index === 0 ? 5 : stage.width - width - 5
                width: 54
                height: 84
                opacity: controls.opacity * (hovered ? 1 : cursor.hovered && Math.abs(cursor.point.position.y - stage.height / 2) < stage.height * .35 && (cursor.point.position.x < 92 || cursor.point.position.x > win.width - 92) ? .76 : 0)
                Behavior on opacity {
                    NumberAnimation {
                        duration: win.dismissTime
                    }
                }
                enabled: controls.shown && opacity > .1
                glyph: index === 0 ? "prev" : "next"
                size: 30
                hint: index === 0 ? "Previous file   Page Up" : "Next file   Page Down"
                onClicked: win.browse(index === 0 ? -1 : 1)
                background: Icon {
                    glyph: parent.glyph
                    ink: win.canvasShade(.74)
                    weight: 4
                    anchors.centerIn: parent
                    width: 30
                    height: 30
                }
            }
        }
        Rectangle {
            id: brushCursor
            visible: win.imageReady && win.editing && !reader.active && !win.panel && !interaction.dragPan && ["pen", "highlight", "eraser", "blur", "pixelate", "redact"].includes(win.tool) && !win.spaceHeld && interaction.containsMouse
            x: interaction.x + interaction.mouseX - width / 2
            y: interaction.y + interaction.mouseY - height / 2
            width: Math.max(5, win.strokeSize + 2)
            height: width
            radius: width / 2
            color: "transparent"
            border.color: win.translucent(win.canvasColor, .8)
            Rectangle {
                anchors.centerIn: parent
                visible: brushCursor.width >= 16 && !interaction.pressed
                width: 4
                height: width
                radius: 2
                color: "white"
                border.color: win.canvasColor
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                color: "transparent"
                radius: width / 2
                border.color: "white"
            }
        }
        Item {
            id: labelInput
            readonly property var entry: vectors.entry
            visible: entry.text !== undefined
            x: (entry.x || 0) - stage.inset
            y: (entry.y || 0) - stage.inset
            onVisibleChanged: {
                if (visible) {
                    label.text = entry.text;
                    label.cursorPosition = label.length;
                    label.forceActiveFocus();
                } else {
                    label.clear();
                    canvasKeys.forceActiveFocus();
                }
            }
            transform: [
                Scale {
                    xScale: labelInput.entry.scale || 1
                    yScale: xScale
                },
                Rotation {
                    angle: labelInput.entry.angle || 0
                }
            ]
            TextEdit {
                id: label
                readonly property real hair: 1 / (labelInput.entry.scale || 1)
                Accessible.name: "Add text"
                width: labelInput.entry.wrap || Math.max(implicitWidth, hint.visible ? hint.implicitWidth : 0, 24 * hair)
                font.family: "Adwaita Sans"
                font.weight: Font.Bold
                font.pixelSize: 100
                font.letterSpacing: 0
                renderType: Text.QtRendering
                wrapMode: labelInput.entry.wrap ? TextEdit.Wrap : TextEdit.NoWrap
                color: labelInput.entry.ink || "white"
                selectionColor: win.accentColor
                selectedTextColor: win.canvasColor
                selectByMouse: true
                textFormat: TextEdit.PlainText
                onTextChanged: if (labelInput.visible)
                    vectors.type(text)
                Keys.onPressed: e => {
                    if ((e.key === Qt.Key_Return || e.key === Qt.Key_Enter) && e.modifiers & Qt.ControlModifier) {
                        vectors.finish();
                        e.accepted = true;
                    }
                }
                cursorDelegate: Rectangle {
                    width: 2 * label.hair
                    color: win.accentColor
                    visible: label.cursorVisible
                    SequentialAnimation on opacity {
                        loops: Animation.Infinite
                        running: label.cursorVisible
                        PropertyAction {
                            value: 1
                        }
                        PauseAnimation {
                            duration: 600
                        }
                        PropertyAction {
                            value: 0
                        }
                        PauseAnimation {
                            duration: 400
                        }
                    }
                }
                Text {
                    id: hint
                    visible: !label.length && !label.preeditText
                    font: label.font
                    color: label.color
                    opacity: .5
                    text: "Add text"
                }
                Rectangle {
                    anchors.top: parent.bottom
                    width: parent.width
                    height: label.hair
                    color: win.accentColor
                }
            }
        }
        Crop {
            id: crop
            anchors.fill: parent
            anchors.margins: -stage.inset
            visible: win.imageReady && win.editing && win.tool === "crop"
            port: vectors.port
            sx: vectors.origin.x
            sy: vectors.origin.y
            ratio: shownScale
        }
        TextPicker {
            id: reader
            anchors.fill: parent
            corner: Qt.point(surface.x, surface.y)
            scaling: shownScale
            onActiveChanged: if (active) arrive.complete()
        }
        Rectangle {
            visible: colorText.length > 0 && interaction.containsMouse && editing && tool === "picker"
            x: Math.min(parent.width - width, interaction.x + interaction.mouseX + 18)
            y: Math.max(0, interaction.y + interaction.mouseY - 44)
            width: 110
            height: 34
            color: win.raised
            Rectangle {
                width: 18
                height: 18
                x: 8
                y: 8
                color: colorText || "black"
                border.color: win.bright
            }
            LabelText {
                x: 33
                text: colorText
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        Rectangle {
            visible: studio.comparing && !reader.active
            x: stage.width * divider - 1
            y: 0
            width: 2
            height: stage.height
            color: win.translucent(win.bright, .8)
            Rectangle {
                anchors.centerIn: parent
                radius: 13
                width: 26
                height: 46
                color: win.bright
                Icon {
                    anchors.centerIn: parent
                    glyph: "compare"
                    ink: win.canvasColor
                    width: 16
                }
            }
            MouseArea {
                anchors.centerIn: parent
                width: 28
                height: parent.height
                cursorShape: Qt.SplitHCursor
                onPositionChanged: function (m) {
                    if (pressed)
                        divider = Math.max(.02, Math.min(.98, mapToItem(stage, m.x, m.y).x / stage.width));
                }
            }
        }
        Rectangle {
            visible: studio.comparing && !reader.active
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 14
            height: 32
            width: Math.min(parent.width - 28, secondName.implicitWidth + 24)
            color: win.raised
            LabelText {
                id: secondName
                width: parent.width - 24
                elide: Text.ElideMiddle
                anchors.centerIn: parent
                text: asset.comparison
            }
        }
        Column {
            anchors.centerIn: parent
            visible: !ready && (!asset.file || errorText.length > 0)
            spacing: 20
            Image {
                source: parent.visible ? "image://media/icon" : ""
                sourceSize.width: 83
                sourceSize.height: 83
                anchors.horizontalCenter: parent.horizontalCenter
                visible: stage.height > 220
            }
            LabelText {
                anchors.horizontalCenter: parent.horizontalCenter
                text: errorText ? "Could not open file" : "Lunar"
                font.pixelSize: 39
                font.letterSpacing: -1.8
                font.weight: Font.DemiBold
            }
            LabelText {
                anchors.horizontalCenter: parent.horizontalCenter
                text: errorText || "Drop media here or paste an image"
                color: soft
                wrapMode: Text.Wrap
                width: Math.min(350, stage.width - 20)
                horizontalAlignment: Text.AlignHCenter
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 10
                Tool {
                    glyph: "folder"
                    text: "Open media"
                    accent: true
                    onClicked: filePicker(false)
                }
                Tool {
                    visible: win.canCapture
                    glyph: "capture"
                    text: "Capture area"
                    onClicked: studio.newWindow(["capture", "--region", "--edit"])
                }
                Tool {
                    visible: win.canRecord
                    glyph: "screen"
                    text: "Record"
                    onClicked: win.togglePanel("Record")
                }
                Tool {
                    glyph: "more"
                    hint: "More actions"
                    onClicked: win.showMenu()
                }
            }
        }
        BusyIndicator {
            anchors.centerIn: parent
            visible: running
            running: !!(asset.file && !ready && !errorText) || !!(player && player.buffering)
            implicitWidth: 46
            implicitHeight: 46
            contentItem: Item {
                id: loaderSpinner
                RotationAnimator on rotation {
                    running: win.motion && loaderSpinner.visible
                    from: 0
                    to: 360
                    duration: 920
                    loops: Animation.Infinite
                }
                Repeater {
                    model: 12
                    Item {
                        required property int index
                        anchors.fill: parent
                        rotation: index * 30
                        Rectangle {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 3
                            height: 9
                            radius: 2
                            color: win.accentColor
                            opacity: (index + 1) / 12
                        }
                    }
                }
            }
        }
    }

    Timer {
        id: waveformDelay
        interval: 130
        onTriggered: if (audioWave)
            studio.waveform(player.duration)
    }
    readonly property bool audioWave: !!(asset.audio && player && !player.vw && !editing)
    readonly property bool quickActions: panel === "Actions" || panel === "Record"
    property point actionOrigin: Qt.point(-1, -1)
    function showMenu(at) {
        actionOrigin = at || Qt.point(-1, -1);
        togglePanel("Actions");
    }
    component Flyout: Loader {
        id: flyout
        required property bool opened
        property string page: ""
        active: opened || opacity > 0
        enabled: opened
        visible: active
        opacity: opened ? 1 : 0
        onOpenedChanged: if (opened)
            page = win.panel
        Component.onCompleted: if (opened)
            page = win.panel
        Connections {
            target: win
            function onPanelChanged() {
                if (flyout.opened && win.panel)
                    flyout.page = win.panel;
            }
        }
        transform: Translate {
            x: 28 * (1 - flyout.opacity)
        }
        Behavior on opacity {
            NumberAnimation {
                duration: flyout.opened ? win.revealTime : win.dismissTime
                easing.type: Easing.OutCubic
            }
        }
    }
    Flyout {
        id: actions
        z: 5
        anchors.fill: parent
        opened: win.quickActions
        source: "ActionMenu.qml"
    }
    // Keep the viewer tools between photos while the next decode is pending.
    readonly property bool pendingPhoto: hasShownImage && !ready && !asset.video && !!asset.file && !errorText && !editing
    Loader {
        id: controls
        Keys.forwardTo: [canvasKeys]
        active: (ready || win.pendingPhoto) && !editor.active
        visible: ready
        source: asset.video ? "PlaybackControls.qml" : "BrushBar.qml"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: audioWave ? Math.min(245, win.height * .36) : asset.video ? 98 : editing ? stage.inset : 90
        readonly property bool shown: !reader.active && (chrome || editing) && !hiddenControls && !win.panel
        enabled: shown
        opacity: shown ? 1 : 0
        transform: Translate {
            y: (1 - controls.opacity) * win.lift
        }
        Behavior on opacity {
            NumberAnimation {
                duration: controls.shown ? win.revealTime : win.dismissTime
                easing.type: controls.shown ? Easing.OutCubic : Easing.InOutQuad
            }
        }
    }
    MediaShade {
        visible: win.ready && !win.asset.audio && !studio.comparing && (!win.editing || !!win.player)
        opacity: controls.opacity
        height: win.toolTarget + win.shadeReach
    }
    Loader {
        id: playbackOptions
        anchors.top: parent.top
        anchors.left: parent.left
        active: !!win.player || (win.imageReady || win.pendingPhoto) && !editor.active && !studio.comparing
        visible: win.ready
        enabled: controls.shown && !win.editing
        property real presence: win.editing ? 0 : 1
        Behavior on presence { Fade {} }
        opacity: controls.opacity * presence
        source: "PlaybackOptions.qml"
        Keys.forwardTo: [canvasKeys]
    }
    Loader {
        id: quickActionsRow
        anchors.right: parent.right
        anchors.top: parent.top
        active: (win.ready || win.pendingPhoto) && !win.asset.audio && !studio.comparing && !editor.active
        visible: win.ready
        opacity: controls.opacity
        enabled: controls.shown
        sourceComponent: Item {
            readonly property real taken: quickRow.width + quickRow.anchors.rightMargin
            width: quickRow.width + 145
            height: 116
            Row {
                id: quickRow
                anchors.right: parent.right
                anchors.rightMargin: win.compact ? 10 : 16
                y: win.imageReady && win.editing ? (stage.inset - height) / 2 : win.topInset
                readonly property bool tight: !!win.player && win.width < 930
                spacing: tight ? 0 : 6
                Tool {
                    implicitWidth: quickRow.tight ? 33 : 42
                    visible: !!win.player && win.asset.count > 1
                    opacity: playbackOptions.presence
                    enabled: !win.editing
                    glyph: "grid"
                    hint: "Browse files   B"
                    onClicked: win.togglePanel("Files")
                }
                Tool {
                    visible: !!win.player && win.enabledFeature("annotation")
                    opacity: playbackOptions.presence
                    enabled: !win.editing
                    implicitWidth: quickRow.tight ? 33 : 42
                    glyph: "capture"
                    hint: "Edit current frame"
                    onClicked: win.frame("edit")
                }
                Item {
                    visible: !!win.player
                    width: quickRow.tight || win.compact ? 4 : 16
                    height: 1
                }
                PixelActions {
                    compact: win.compact || quickRow.tight
                    labels: !quickRow.tight || win.width >= 710
                }
            }
        }
    }
    Loader {
        id: editor
        active: win.imageReady && win.editing
        anchors.fill: parent
        source: "Editor.qml"
        enabled: !reader.active
        opacity: reader.active ? .42 : 1
        Behavior on opacity {
            NumberAnimation {
                duration: win.responseTime
                easing.type: Easing.OutCubic
            }
        }
        Keys.forwardTo: [canvasKeys]
    }
    property bool hiddenControls: false
    HoverHandler {
        id: cursor
        onPointChanged: if (hovered) {
            if (idle.tabbing && Math.hypot(point.position.x - idle.tabOrigin.x, point.position.y - idle.tabOrigin.y) >= 3)
                canvasKeys.forceActiveFocus(Qt.MouseFocusReason);
            idle.moved(point.position)
        }
    }
    Quiet {
        id: idle
        z: 9
        anchors.fill: parent
        hidePointer: !!win.player || win.full
        readonly property bool overBar: win.imageReady && cursor.hovered && (cursor.point.position.y <= 60 || cursor.point.position.y >= win.height - controls.height || cursor.point.position.x <= 60 || cursor.point.position.x >= win.width - 60)
        readonly property bool tabbing: !!win.player && !reader.active && !win.panel && !win.playbackPopup &&
                !(dialogLoader.item && dialogLoader.item.modalActive) &&
                !!win.activeFocusControl && win.activeFocusControl.visualFocus
        property point tabOrigin
        onTabbingChanged: if (tabbing) {
            tabOrigin = cursor.point.position;
            wake();
        }
        busy: reader.active || studio.searching || !!studio.searchError || !win.imageReady && !win.player || win.editing || win.asset.audio || win.panel !== "" || !!win.playbackPopup || overBar || tabbing || !!dialogLoader.item && dialogLoader.item.modalActive
    }
    onEditingChanged: {
        hiddenControls = false;
        idle.restart();
        vectors.finish();
        vectors.deselect();
    }
    Flyout {
        id: side
        opened: panel.length > 0 && !win.quickActions
        width: Math.min(430, Math.max(322, win.width * .335), win.width * 0.62)
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        source: "Sidebar.qml"
    }
    Rectangle {
        anchors.bottom: parent.bottom
        color: win.raised
        readonly property bool shown: notice.running || studio.busy && !studio.searching
        readonly property real inset: win.player ? 10 : 24
        anchors.bottomMargin: inset + (controls.height + 8 - inset) * controls.opacity - (1 - opacity) * win.lift
        anchors.horizontalCenter: parent.horizontalCenter
        enabled: shown
        visible: opacity > 0
        opacity: shown ? 1 : 0
        Behavior on opacity { Fade {} }
        z: 8
        width: Math.min(parent.width - 25, msg.implicitWidth + 36)
        height: msg.implicitHeight + 16
        Row {
            id: msg
            anchors.centerIn: parent
            spacing: 8
            LabelText {
                id: message
                visible: !studio.busy
                elide: Text.ElideRight
                width: Math.min(implicitWidth, win.width - 60)
            }
            LabelText {
                visible: studio.busy
                text: "Processing"
                anchors.verticalCenter: parent.verticalCenter
            }
            Tool {
                visible: studio.busy
                text: "Cancel"
                onClicked: studio.cancel()
            }
        }
        Timer {
            id: notice
            interval: 3200
        }
    }
}
