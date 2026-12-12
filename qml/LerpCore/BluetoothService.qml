pragma ComponentBehavior: Bound
pragma Singleton

// Bluetooth state and actions for the bar, Control Center and Settings. Quickshell.Bluetooth
// is the only source of truth: no polling, no persistence and no spawned Bluetooth process.
import QtQuick
import Quickshell
import Quickshell.Bluetooth

Scope {
    id: root

    readonly property BluetoothAdapter adapter: Bluetooth.defaultAdapter || null
    readonly property bool present: adapter !== null
    readonly property bool on: adapter !== null && adapter.enabled === true
    readonly property bool scanning: adapter !== null && adapter.discovering === true

    // Bumped when a live object changes in a way no binding read covers.
    property int revision: 0

    property string busy: ""
    property string busyAction: ""
    property string error: ""
    property BluetoothDevice actionDevice: null

    // Rebuilt on every evaluation; holds plain objects, never live devices.
    readonly property var devices: root._projectDevices()

    readonly property int connected: root.devices.filter(d => d.connected).length

    readonly property string connectedName: {
        var names = root.devices.filter(d => d.connected).map(d => d.name);
        if (names.length === 0)
            return "";
        if (names.length === 1)
            return names[0];
        return names.length + " Connected";
    }

    property bool _connectSent: false
    property int _actionToken: 0
    property int _pairWaitToken: -1

    Instantiator {
        model: Bluetooth.devices || []
        delegate: Connections {
            required property var modelData
            target: modelData
            function onConnectedChanged() { root._deviceConnectedChanged(modelData) }
            function onPairedChanged() { root.revision++ }
            function onBondedChanged() { root.revision++ }
            function onNameChanged() { root.revision++ }
            function onDeviceNameChanged() { root.revision++ }
            function onBatteryChanged() { root.revision++ }
            function onBatteryAvailableChanged() { root.revision++ }
            function onTrustedChanged() { root.revision++ }
            function onAddressChanged() { root.revision++ }
        }
    }

    // The action device can leave the collection while its action is in flight.
    Connections {
        target: root.actionDevice
        function onConnectedChanged() { root._deviceConnectedChanged(root.actionDevice) }
        function onPairedChanged() { root.onDeviceChanged(root.actionDevice) }
        function onBondedChanged() { root.onDeviceChanged(root.actionDevice) }
        function onPairingChanged() { root._pairingChanged(root.actionDevice) }
    }

    Timer {
        id: actionWatch
        interval: 35000
        running: root.busy !== "" && root.busyAction !== "forget"
        onTriggered: root._actionExpired()
    }

    Timer {
        id: forgetWatch
        interval: 5000
        onTriggered: root._forgetExpired()
    }

    // Pairing can report its end before or after the paired state, so the
    // paired change gets one event-loop turn before the pairing counts as failed.
    Timer {
        id: pairSettle
        interval: 5
        onTriggered: root._pairSettleExpired()
    }

    function iconFor(name) {
        var text = String(name || "").toLowerCase();
        var rules = [
            ["headphones", ["headphone", "headset", "earbud", "airpod", "buds", "wh-", "wf-"]],
            ["mouse", ["mouse", "trackpad", "magic mouse"]],
            ["keyboard", ["keyboard", "keychron"]],
            ["speaker", ["speaker", "soundbar", "echo", "homepod"]],
            ["gamepad", ["controller", "gamepad", "xbox", "dualshock", "dualsense"]],
            ["phone", ["phone", "iphone", "galaxy", "pixel"]]
        ];
        for (var i = 0; i < rules.length; i++) {
            if (rules[i][1].some(word => text.indexOf(word) >= 0))
                return rules[i][0];
        }
        return "bluetooth";
    }

    function findDevice(mac) {
        var list = root._deviceCollection();
        for (var i = 0; i < list.length; i++) {
            if (list[i] && list[i].address === mac)
                return list[i];
        }
        return null;
    }

    function onDeviceChanged(d) {
        if (!d || root.busy === "" || d !== root.actionDevice) return;
        if (d.connected === true && root.busyAction !== "forget") {
            root._deviceConnectedChanged(d);
            return;
        }
        if (root.busyAction !== "connect" && root.busyAction !== "forget") return;
        if (d.paired === true || d.bonded === true) root._requestConnect(d);
    }

    function clearAction() {
        actionWatch.stop();
        forgetWatch.stop();
        pairSettle.stop();
        root.busy = "";
        root.busyAction = "";
        root._connectSent = false;
        root._actionToken++;
        root._pairWaitToken = -1;
    }

    function scan() {
        if (!root.adapter || root.adapter.enabled !== true) return;
        root.adapter.discovering = true;
    }

    function stopScan() {
        if (root.adapter) root.adapter.discovering = false;
    }

    function refresh() {
        root.revision++;
    }

    function connectDevice(mac, connected) {
        if (root.busy !== "" || !mac) return;
        var d = root.findDevice(mac);
        if (!d) return;

        if (connected) {
            root._startAction(mac, d, "disconnect");
            d.disconnect();
        } else if (d.paired === true || d.bonded === true) {
            root._startAction(mac, d, "connect");
            root._connectSent = true;
            d.trusted = true;
            d.connect();
        } else {
            root._startAction(mac, d, "connect");
            d.pair();
        }
    }

    function forget(mac) {
        if (root.busy !== "" || !mac) return;
        var d = root.findDevice(mac);
        if (!d) return;

        root._startAction(mac, d, "forget");
        d.trusted = false;
        d.forget();
        if (root.busy === mac) forgetWatch.restart();
    }

    function toggle() {
        if (!root.adapter) return;
        var next = !root.on;
        root.error = "";
        if (!next) root.stopScan();
        root.adapter.enabled = next;
    }

    function setPowered(v) {
        if (!root.adapter) return;
        var powered = v === true;
        if (!powered) root.stopScan();
        root.adapter.enabled = powered;
    }

    function _startAction(mac, d, action) {
        root.error = "";
        root.busyAction = action;
        root.busy = mac;
        root.actionDevice = d;
        root._connectSent = false;
        root._actionToken++;
        root._pairWaitToken = -1;
        pairSettle.stop();
    }

    function _deviceCollection() {
        return (Bluetooth.devices && Bluetooth.devices.values) || [];
    }

    function _projectDevices() {
        var tick = root.revision; // reading it makes the binding depend on revision
        var source = root._deviceCollection();
        var staged = [];
        for (var i = 0; i < source.length; i++) {
            var device = source[i];
            if (!device || !device.address) continue;

            var display = String(device.name || device.deviceName || device.address);
            var level = "";
            if (device.batteryAvailable !== false) {
                var charge = Number(device.battery);
                level = String(Math.round((isFinite(charge) ? charge : 0) * 100));
            }

            staged.push({
                entry: {
                    mac: device.address,
                    name: display,
                    connected: device.connected === true,
                    paired: device.paired === true || device.bonded === true,
                    bat: level,
                    icon: root.iconFor(display)
                },
                sourceIndex: i
            });
        }

        staged.sort(function (a, b) {
            if (a.entry.connected !== b.entry.connected)
                return a.entry.connected ? -1 : 1;
            if (a.entry.paired !== b.entry.paired)
                return a.entry.paired ? -1 : 1;
            var byName = a.entry.name.localeCompare(b.entry.name);
            if (byName !== 0) return byName;
            return a.sourceIndex - b.sourceIndex;
        });
        return staged.map(s => s.entry);
    }

    function _deviceConnectedChanged(d) {
        if (!d) return;
        root.revision++;
        if (root.busy === "") return;
        if (root.busyAction === "connect" && d.connected === true) {
            root.clearAction();
            return;
        }
        if (root.busyAction === "disconnect" && d.connected === false)
            root.clearAction();
    }

    function _requestConnect(d) {
        if (!d || root.busy === "" || d !== root.actionDevice) return;
        if (root.busyAction !== "connect" && root.busyAction !== "forget") return;
        if (root._connectSent) return;
        if (d.connected === true) {
            root.clearAction();
            return;
        }
        root._connectSent = true;
        pairSettle.stop();
        d.trusted = true;
        d.connect();
    }

    function _pairingChanged(d) {
        if (!d || root.busy === "" || d !== root.actionDevice) return;
        if (root.busyAction !== "connect") return;
        if (root._connectSent) return;
        if (d.paired === true || d.bonded === true) {
            root._requestConnect(d);
            return;
        }
        if (d.pairing === true) return;
        root._pairWaitToken = root._actionToken;
        pairSettle.restart();
    }

    function _pairSettleExpired() {
        if (root.busy === "" || root.busyAction !== "connect") return;
        if (!root.actionDevice || root._pairWaitToken !== root._actionToken) return;
        if (root._connectSent) return;
        if (root.actionDevice.paired === true || root.actionDevice.bonded === true) return;
        if (root.actionDevice.pairing === true) return;
        root.error = "Could not pair the device.";
        root.clearAction();
    }

    function _actionExpired() {
        if (root.busy === "") return;
        root.error = root.busyAction === "forget"
                   ? "Could not remove the device."
                   : "The Bluetooth operation timed out.";
        root.clearAction();
    }

    function _forgetExpired() {
        if (root.busy !== "" && root.busyAction === "forget") root.clearAction();
    }
}
