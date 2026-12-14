// Hardware media keys. Picks one MPRIS player (the first playing one, else the
// first entry) and forwards a single capability-checked transport call. Playback
// state and rendering belong to the lerp.media plugin; this service owns no UI,
// settings or processes.
pragma Singleton
import Quickshell
import Quickshell.Services.Mpris

Scope {
    id: root

    // A plain array copy of the registry. The entries are the live player
    // objects, in registry order, and callers cannot change the registry list.
    readonly property var players: {
        var registry = (Mpris.players && Mpris.players.values) || []
        var snapshot = []
        for (var i = 0; i < registry.length; i++) snapshot.push(registry[i])
        return snapshot
    }

    readonly property var player: {
        var present = root.players.filter(function (entry) { return !!entry })
        return present.find(function (entry) { return entry.isPlaying }) || present[0] || null
    }

    function invoke(capability, method) {
        var selected = root.player
        if (!selected) return
        try {
            if (selected[capability]) selected[method]()
        } catch (error) {
            // A failing player must not break the shortcut path.
        }
    }

    function playPause() { root.invoke("canTogglePlaying", "togglePlaying") }
    function pause() { root.invoke("canPause", "pause") }
    function next() { root.invoke("canGoNext", "next") }
    function previous() { root.invoke("canGoPrevious", "previous") }
}
