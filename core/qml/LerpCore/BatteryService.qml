pragma Singleton
import QtQuick
import Quickshell.Services.UPower

QtObject {
    id: root

    readonly property var device: UPower.displayDevice
    readonly property bool present: device !== null && device !== undefined && device.isPresent !== false
    readonly property bool hasBattery: device !== null && device !== undefined && Boolean(device.isPresent)
    readonly property real percentage: hasBattery && device.percentage !== undefined ? device.percentage : 0
    readonly property int percent: Math.round(percentage <= 1.0 ? percentage * 100 : percentage)
    readonly property bool charging: hasBattery && (device.state === UPowerDeviceState.Charging
                                                    || device.state === UPowerDeviceState.FullyCharged)
    readonly property int state: device && device.state !== undefined ? device.state : UPowerDeviceState.Unknown
    readonly property real timeToEmpty: device && device.timeToEmpty !== undefined ? device.timeToEmpty : 0
    readonly property real timeToFull: device && device.timeToFull !== undefined ? device.timeToFull : 0
    readonly property real changeRate: device && device.changeRate !== undefined ? device.changeRate : 0
    readonly property real energy: device && device.energy !== undefined ? device.energy : 0
    readonly property real energyCapacity: device && device.energyCapacity !== undefined ? device.energyCapacity : 0
}
