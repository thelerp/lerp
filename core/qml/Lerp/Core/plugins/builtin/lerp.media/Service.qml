import QtQuick
import Lerp.Core

QtObject {
    id: service

    property var ctx: null

    readonly property bool running: true
    readonly property var players: MediaKeys.players
    readonly property var player: MediaKeys.player

    function playPause() { MediaKeys.playPause(); }
    function next() { MediaKeys.next(); }
    function previous() { MediaKeys.previous(); }

    function logMessage(message) {
        if (!service.ctx || typeof service.ctx.log !== "function")
            return;
        service.ctx.log(message);
    }

    function start(payload) {
        logMessage(payload ? "media service started: " + String(payload) : "media service started");
    }

    function stop() {
        logMessage("media service stopped");
    }

    function textOf(object, key) {
        try {
            const value = object[key];
            return value === null || value === undefined ? "" : String(value);
        } catch (error) {
            return "";
        }
    }

    function status() {
        const target = service.player;
        return JSON.stringify({
            players: service.players.length,
            playing: !!target && target.isPlaying === true,
            title: target ? textOf(target, "trackTitle") : "",
            artist: target ? textOf(target, "trackArtist") : ""
        });
    }
}
