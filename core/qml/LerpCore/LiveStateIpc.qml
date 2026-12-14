import QtQuick
import Quickshell
import Quickshell.Io

// Read-only JSON snapshots and fire-and-forget actions for LerpSettings.
Item {
    id: root
    visible: false
    implicitWidth: 0
    implicitHeight: 0
    property var bar: null
    property var dock: null

    IpcHandler {
        target: "live"
        function wifi(): string {
            return JSON.stringify({
                on: NetworkService.wifiOn,
                ssid: NetworkService.wifiSsid,
                scanning: NetworkService.scanning,
                nets: NetworkService.wifiNets || []
            });
        }
        function wifiScan(): void { NetworkService.scanWifi(); }
        function wifiToggle(): void { NetworkService.toggleWifi(); }
        function wifiConnect(ssid: string, password: string): void {
            NetworkService.connectWifi(ssid, password);
        }
        function wifiJoin(ssid: string): void { MenuService.wifiJoin(ssid); }

        function bluetooth(): string {
            return JSON.stringify({
                on: BluetoothService.on,
                scanning: BluetoothService.scanning,
                busy: BluetoothService.busy,
                action: BluetoothService.busyAction,
                error: BluetoothService.error,
                devices: BluetoothService.devices || []
            });
        }
        function btToggle(): void { BluetoothService.toggle(); }
        function btScan(): void { BluetoothService.scan(); }
        function btRefresh(): void { BluetoothService.refresh(); }
        function btConnect(mac: string, connected: string): void {
            BluetoothService.connectDevice(mac, connected === "true");
        }
        function btForget(mac: string): void { BluetoothService.forget(mac); }

        function brightness(): string {
            return JSON.stringify({
                known: BrightnessService.brightKnown,
                mode: BrightnessService.brightMode,
                value: BrightnessService.brightness
            });
        }
        function brightnessSet(value: real): void {
            if (BrightnessService.brightKnown && BrightnessService.brightMode !== "none" && isFinite(value))
                BrightnessService.setBrightness(value);
        }
        function notificationsClear(): void { NotificationService.clearAnimated(); }

        // Expose only layout fields so private monitor metadata never crosses IPC.
        function displays(): string {
            var list = (DisplayService.monList || []).map(function(m) {
                m = m || {};
                return {
                    name: m.name || "",
                    description: m.description || "",
                    width: m.width || 0,
                    height: m.height || 0,
                    refreshRate: m.refreshRate || 0,
                    scale: m.scale || 1,
                    x: m.x || 0,
                    y: m.y || 0,
                    availableModes: m.availableModes || [],
                    transform: m.transform || 0,
                    disabled: m.disabled === true
                };
            });
            return JSON.stringify({
                monList: list,
                monitorPrimary: DisplayService.monitorPrimary || "",
                pendingOut: DisplayService.pendingOut || "",
                pendingScale: DisplayService.pendingOut !== "" ? (DisplayService.pendingScale || 0) : 0,
                revertLeft: DisplayService.revertLeft || 0
            });
        }
        function displayTryMode(out: string, mode: string): void { DisplayService.tryMode(out, mode); }
        function displayTryPosition(out: string, pos: string): void { DisplayService.tryPosition(out, pos); }
        function displayTryScale(out: string, scale: real): void { DisplayService.tryScale(out, scale); }
        function displaySetScale(out: string, scale: real): void { DisplayService.setScale(out, scale); }
        function displayKeep(): void { DisplayService.keepMode(); }
        function displayRevert(): void { DisplayService.revertMode(); }
        function displaySetPrimary(name: string): void { DisplayService.setPrimary(name); }
        function displayRefresh(): void { DisplayService.refresh(); }
    }
}
