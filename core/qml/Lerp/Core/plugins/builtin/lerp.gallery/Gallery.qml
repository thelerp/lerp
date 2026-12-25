import QtQuick
import UI

Item {
    id: root
    property var ctx: null
    implicitWidth: 860
    implicitHeight: 620

    property bool toggleOn: true
    property bool toggleOff: false
    property real sliderValue: 61
    property int segment: 1
    property int dropdownIndex: 0
    property string fieldText: ""
    property string accentChoice: String(Theme.accent)
    property int popupIndex: 0
    property int themeTile: 1

    readonly property var swatchColors: [
        String(Theme.accent),
        String(Theme.colors.ok),
        String(Theme.colors.warn),
        String(Theme.colors.danger),
        String(Theme.colors.ctrlSel)
    ]

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius.lg
        color: Theme.colors.bg
        border.width: 1
        border.color: Theme.colors.cardBorder
        clip: true
    }

    Item {
        id: header
        anchors {
            top: parent.top
            left: parent.left
            right: parent.right
            margins: Theme.space.xl
        }
        height: 34

        Label {
            text: "UI Gallery"
            header: true
            secondary: false
            topPadding: 0
            width: parent.width - 210
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: Theme.type.large
        }
        Row {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Tag { text: "panel"; tone: Theme.accent }
            Tag { text: Theme.dark ? "Dark" : "Light"; tone: Theme.colors.text2 }
            Tag { text: "UI"; tone: Theme.colors.ok }
        }
    }

    Flickable {
        id: contentFlick
        anchors {
            top: header.bottom
            topMargin: Theme.space.md
            left: parent.left
            right: parent.right
            bottom: parent.bottom
            leftMargin: Theme.space.xl
            rightMargin: Theme.space.xl
            bottomMargin: Theme.space.lg
        }
        clip: true
        contentWidth: width
        contentHeight: body.implicitHeight + 4
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height

        Column {
            id: body
            width: contentFlick.width - 18
            spacing: Theme.space.lg

            Label { text: "Text and labels"; header: true }
            Card {
                width: body.width
                padding: 14
                spacing: 10
                Label { text: "Label, primary"; secondary: false }
                Label { text: "Label, secondary: used for hints and descriptions under a control." }
                Row {
                    spacing: 8
                    Tag { text: "Accent"; tone: Theme.accent }
                    Tag { text: "OK"; tone: Theme.colors.ok }
                    Tag { text: "Warning"; tone: Theme.colors.warn }
                    Tag { text: "Danger"; tone: Theme.colors.danger }
                    Tag { text: "Neutral"; tone: Theme.colors.text2 }
                }
            }

            Label { text: "Buttons"; header: true }
            Card {
                width: body.width
                Field {
                    width: parent.width
                    title: "Button kinds"
                    subtitle: "Primary, secondary, ghost and destructive"
                    Row {
                        spacing: 8
                        Button { text: "Primary"; kind: "primary" }
                        Button { text: "Secondary" }
                        Button { text: "Ghost"; kind: "ghost" }
                        Button { text: "Delete"; kind: "destructive" }
                    }
                }
                Field {
                    width: parent.width
                    title: "Button sizes"
                    subtitle: "Small, regular and large"
                    Row {
                        spacing: 8
                        Button { text: "Small"; size: "small" }
                        Button { text: "Regular" }
                        Button { text: "Large"; size: "large"; kind: "primary" }
                    }
                }
                Field {
                    width: parent.width
                    title: "Icon button"
                    subtitle: "Square icon control with a tooltip name"
                    IconButton {
                        icon: Qt.resolvedUrl("../../../assets/apps-dock.svg")
                        iconSize: 19
                        tip: "Applications"
                    }
                }
            }

            Label { text: "Selection"; header: true }
            Card {
                width: body.width
                Field {
                    width: parent.width
                    title: "Toggle"
                    subtitle: "On and off states; the glass knob is shared with the shell"
                    Row {
                        spacing: 8
                        Toggle { checked: root.toggleOn; onToggled: v => root.toggleOn = v }
                        Tag { text: "On"; tone: Theme.colors.ok; y: 1 }
                        Item { width: 10; height: 1 }
                        Toggle { checked: root.toggleOff; onToggled: v => root.toggleOff = v }
                        Tag { text: "Off"; tone: Theme.colors.text2; y: 1 }
                    }
                }
                Field {
                    width: parent.width
                    title: "Slider"
                    subtitle: "Range labels and a reset affordance"
                    Slider {
                        width: 330
                        from: 32; to: 96; stepSize: 1
                        value: root.sliderValue
                        leftLabel: "Small"; rightLabel: "Large"
                        resetValue: 61
                        onMoved: v => root.sliderValue = Math.round(v)
                    }
                }
                Field {
                    width: parent.width
                    title: "Segmented"
                    subtitle: "A capsule control with keyboard arrow navigation"
                    Segmented {
                        model: ["Day", "Week", "Month"]
                        currentIndex: root.segment
                        onActivated: i => root.segment = i
                    }
                }
                Field {
                    width: parent.width
                    title: "Dropdown"
                    subtitle: "The one primitive that uses Controls internally"
                    Dropdown {
                        width: 190
                        options: ["Automatic", "Light", "Dark"]
                        currentIndex: root.dropdownIndex
                        onActivated: i => root.dropdownIndex = i
                    }
                }
                Field {
                    width: parent.width
                    title: "Pop-up button"
                    subtitle: "SPopUp: the current value opens a menu on the button"
                    SPopUp {
                        width: 210
                        model: ["Comfortable", "Compact", "Large"]
                        current: root.popupIndex
                        onPicked: i => root.popupIndex = i
                        activeFocusOnTab: true
                        Accessible.role: Accessible.ComboBox
                        Accessible.name: "Gallery density"
                        Accessible.onPressAction: openMenu()
                        Keys.onReturnPressed: openMenu()
                    }
                }
            }

            Label { text: "Text and colour"; header: true }
            Card {
                width: body.width
                Field {
                    width: parent.width
                    title: "Text field"
                    subtitle: "Themed single-line input with a placeholder"
                    TextField {
                        width: 220
                        text: root.fieldText
                        placeholder: "Type here"
                        onEditingFinished: root.fieldText = text
                    }
                }
                Field {
                    width: parent.width
                    title: "Colour field"
                    subtitle: "Hex value with a live swatch; invalid values are rejected"
                    ColorField {
                        width: 170
                        value: String(Theme.accent)
                        onEditingFinished: v => root.accentChoice = v
                    }
                }
                Field {
                    width: parent.width
                    title: "Colour swatches, ring"
                    subtitle: "The settings accent style"
                    ColorSwatches {
                        colors: root.swatchColors
                        current: root.accentChoice
                        style: "ring"
                        onPicked: c => root.accentChoice = c
                    }
                }
                Field {
                    width: parent.width
                    title: "Colour swatches, border"
                    subtitle: "The dock tint style, with a border for the selection"
                    ColorSwatches {
                        colors: root.swatchColors
                        current: root.accentChoice
                        style: "border"
                        onPicked: c => root.accentChoice = c
                    }
                }
            }

            Label { text: "Surfaces"; header: true }
            Card {
                width: body.width
                padding: 14
                spacing: 10
                Label { text: "Card, Field and Divider"; secondary: false }
                Label { text: "Cards group rows; Fields align a title with its control; a Divider separates free-form content." }
                Divider { }
                Field {
                    width: parent.width
                    showDivider: false
                    title: "Field row"
                    subtitle: "Control sits in the default-property slot on the right"
                    Tag { text: "control"; tone: Theme.accent }
                }
            }

            Label { text: "Visuals"; header: true }
            Card {
                width: body.width
                Field {
                    width: parent.width
                    title: "Glyph"
                    subtitle: "Sidebar glyphs for the settings navigation"
                    Row {
                        spacing: 8
                        Glyph { kind: "appearance"; fam: Theme.fontFamily }
                        Glyph { kind: "behavior"; fam: Theme.fontFamily }
                        Glyph { kind: "widgets"; fam: Theme.fontFamily }
                        Glyph { kind: "wallpaper"; fam: Theme.fontFamily }
                    }
                }
                Field {
                    width: parent.width
                    title: "Theme tiles"
                    subtitle: "Appearance previews with a selection ring"
                    Row {
                        spacing: 14
                        ThemeTile {
                            label: "Light"; dark: false
                            selected: root.themeTile === 0
                            activeFocusOnTab: true
                            Accessible.role: Accessible.RadioButton
                            Accessible.name: "Light appearance preview"
                            Accessible.checked: selected
                            Accessible.onPressAction: clicked()
                            Keys.onReturnPressed: clicked()
                            Keys.onSpacePressed: clicked()
                            onClicked: root.themeTile = 0
                        }
                        ThemeTile {
                            label: "Dark"; dark: true
                            selected: root.themeTile === 1
                            activeFocusOnTab: true
                            Accessible.role: Accessible.RadioButton
                            Accessible.name: "Dark appearance preview"
                            Accessible.checked: selected
                            Accessible.onPressAction: clicked()
                            Keys.onReturnPressed: clicked()
                            Keys.onSpacePressed: clicked()
                            onClicked: root.themeTile = 1
                        }
                        ThemeTile {
                            label: "Auto"; split: true
                            selected: root.themeTile === 2
                            activeFocusOnTab: true
                            Accessible.role: Accessible.RadioButton
                            Accessible.name: "Automatic appearance preview"
                            Accessible.checked: selected
                            Accessible.onPressAction: clicked()
                            Keys.onReturnPressed: clicked()
                            Keys.onSpacePressed: clicked()
                            onClicked: root.themeTile = 2
                        }
                    }
                }
                Field {
                    width: parent.width
                    title: "Avatar and Spinner"
                    subtitle: "A fallback avatar and an indeterminate progress indicator"
                    Row {
                        spacing: 14
                        Avatar { size: 40; fallback: "LR" }
                        Spinner { size: 20; visible: true; running: false }
                    }
                }
            }

            Item { width: 1; height: 2 }
        }
    }

    LiquidScrollBar {
        flick: contentFlick
        anchors {
            right: contentFlick.right
            top: contentFlick.top
            bottom: contentFlick.bottom
        }
        dark: Theme.dark
        alwaysVisible: true
        compact: false
        z: 20
    }
}
