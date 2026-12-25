pragma ComponentBehavior: Bound

import QtQml
import Quickshell.Services.Notifications

import "PendingStore.js" as PendingStore

QtObject {
    id: root

    property bool enabled: false
    property bool receiverReady: false
    property var receiverOwner: null
    property var pending: []
    readonly property int maxPending: 64
    property int receivedCount: 0
    property var ctx: null
    property bool draining: false

    readonly property bool running: enabled && _server !== null
    readonly property int pendingCount: {
        void _queueVersion;
        return PendingStore.size();
    }
    readonly property string state: !enabled ? "disabled"
        : _loadError ? "error"
        : running ? "running"
        : "starting"

    signal received(var notification)

    property int _queueVersion: 0
    property bool _stopped: false
    property bool _unloading: false
    property bool _loadError: false
    property var _server: null
    // Live objects belong to the server and do not survive its destruction.
    property var _live: ({})

    property Component _serverComponent: Component {
        NotificationServer {
            keepOnReload: false
            bodySupported: true
            bodyMarkupSupported: false
            imageSupported: true
            actionsSupported: true
            persistenceSupported: true

            onNotification: function(notification) {
                root.deliver(notification);
            }
        }
    }

    onEnabledChanged: {
        if (enabled) {
            _stopped = false;
            _unloading = false;
            _openServer();
        } else {
            var isUserDisable = !_unloading;
            _closeServer();
            if (isUserDisable)
                clearPending();
        }
    }

    function urgencyLevel(urgency) {
        if (urgency === NotificationUrgency.Critical)
            return 2;
        if (urgency === NotificationUrgency.Low)
            return 0;
        if (urgency === NotificationUrgency.Normal)
            return 1;
        return urgency;
    }

    function notifActions(actions) {
        var result = [];
        if (!actions)
            return result;
        for (var i = 0; i < actions.length; i++) {
            var action = actions[i];
            if (!action)
                continue;
            result.push({
                identifier: String(action.identifier || ""),
                label: String(action.text || "")
            });
        }
        return result;
    }

    function notifRecord(notification) {
        return PendingStore.makeRecord({
            app: notification.appName,
            summary: notification.summary,
            body: notification.body,
            urgency: urgencyLevel(notification.urgency),
            image: notification.image,
            appIcon: notification.appIcon,
            expireTimeout: notification.expireTimeout,
            time: Date.now(),
            actions: notifActions(notification.actions)
        });
    }

    function pruneLive(records) {
        var keep = {};
        for (var i = 0; i < records.length; i++) {
            if (records[i])
                keep[records[i].qid] = true;
        }
        for (var qid in _live) {
            if (!keep[qid])
                delete _live[qid];
        }
    }

    function deliver(notification) {
        if (_stopped || !notification)
            return;
        receivedCount += 1;
        if (receiverReady) {
            _emit(notification);
            return;
        }
        var record = notifRecord(notification);
        var queue = PendingStore.enqueue(record, maxPending);
        _live[record.qid] = notification;
        pruneLive(queue);
        _refresh(queue);
    }

    function _emit(notification) {
        try {
            received(notification);
        } catch (e) {
            _log("receiver failed: " + e);
        }
    }

    function drain() {
        if (_stopped || !receiverReady || PendingStore.size() === 0)
            return;
        var batch = PendingStore.takeAll();
        pending = [];
        _queueVersion += 1;
        draining = true;
        try {
            for (var i = 0; i < batch.length; i++) {
                var live = _live[batch[i].qid];
                delete _live[batch[i].qid];
                _emit(live !== undefined ? live : batch[i]);
            }
        } catch (e) {
            _log("replay failed: " + e);
        }
        draining = false;
        _refresh();
    }

    function setReceiverReady(ready, owner) {
        if (ready) {
            receiverOwner = owner === undefined ? null : owner;
            receiverReady = true;
            drain();
            return;
        }
        if (!PendingStore.ownerMayClear(receiverOwner, owner))
            return;
        receiverReady = false;
        receiverOwner = null;
    }

    function releaseReceiver(owner) {
        setReceiverReady(false, owner);
    }

    function claimReceiver(owner) {
        setReceiverReady(true, owner);
    }

    function clearPending() {
        var removed = PendingStore.clear();
        _live = ({});
        _refresh();
        return removed;
    }

    function start(payload) {
        _stopped = false;
        _unloading = false;
        _live = ({});
        _refresh();
        _log(payload ? "start " + payload : "start");
        if (receiverReady)
            drain();
    }

    function stop() {
        _log("stop");
        _stopped = true;
        _unloading = true;
        draining = false;
        receiverReady = false;
        receiverOwner = null;
        enabled = false;
        _live = ({});
        _refresh();
    }

    function status() {
        return JSON.stringify({
            state: state,
            running: running,
            enabled: enabled,
            receiverReady: receiverReady,
            received: receivedCount,
            pending: PendingStore.size(),
            dropped: PendingStore.dropped()
        });
    }

    function _openServer() {
        if (_server !== null)
            return;
        _loadError = false;
        try {
            _server = _serverComponent.createObject(root);
        } catch (e) {
            _server = null;
            _log("server failed: " + e);
        }
        if (!_server)
            _loadError = true;
    }

    function _closeServer() {
        if (_server !== null) {
            _server.destroy();
            _server = null;
        }
    }

    function _refresh(records) {
        pending = records || PendingStore.snapshot();
        _queueVersion += 1;
    }

    function _log(message) {
        try {
            if (ctx && typeof ctx.log === "function")
                ctx.log(message);
        } catch (e) {
            // A destroyed logging context must not abort shutdown.
        }
    }
}
