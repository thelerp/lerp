#!/bin/sh
etc=$1
cache=$2
state=$3
wl=$4
xs=$5

read_or_empty() { [ -r "$1" ] && cat "$1" 2>/dev/null || true; }

host=$(cat /etc/hostname 2>/dev/null || uname -n 2>/dev/null || true)
wifi=-1
eth=0
if command -v nmcli >/dev/null 2>&1; then
    sig=""
    while IFS=: read -r _act _val _rest; do
        if [ "$_act" = "yes" ]; then
            sig=$_val
            break
        fi
    done <<EOF
$(nmcli -t -f ACTIVE,SIGNAL dev wifi 2>/dev/null || true)
EOF
    [ -n "$sig" ] && wifi=$sig
    nmcli -t -f TYPE,STATE dev 2>/dev/null | grep -q "^ethernet:connected$" && eth=1
fi

kb=""
kblayouts=""
kbvariants=""
caps="0"
if command -v hyprctl >/dev/null 2>&1 && command -v jq >/dev/null 2>&1; then
    devs=$(hyprctl devices -j 2>/dev/null || true)
    if [ -n "$devs" ]; then
        kb_info=$(printf '%s' "$devs" | jq -r '
            [
                (([.keyboards[]? | select(.main==true) | .active_keymap][0] // [.keyboards[]?.active_keymap][0] // "") | tostring | gsub("[\r\n]"; "")),
                (([.keyboards[]? | select(.main==true) | .layout][0] // [.keyboards[]?.layout][0] // "") | tostring | gsub("[\r\n]"; "")),
                (([.keyboards[]? | select(.main==true) | .variant][0] // [.keyboards[]?.variant][0] // "") | tostring | gsub("[\r\n]"; "")),
                (if ([.keyboards[]? | select(.main==true) | .capsLock][0] // false) then "1" else "0" end)
            ] | join("\n")
        ' 2>/dev/null || true)
        if [ -n "$kb_info" ]; then
            {
                IFS= read -r kb || true
                IFS= read -r kblayouts || true
                IFS= read -r kbvariants || true
                IFS= read -r caps || true
            } <<EOF
$kb_info
EOF
        fi
    fi
fi
if [ -z "$kblayouts" ] && [ -r /etc/X11/xorg.conf.d/00-keyboard.conf ]; then
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            *Option*\"XkbLayout\"*)
                if [ -z "$kblayouts" ]; then
                    val=${line#*\"XkbLayout\"}
                    val=${val#*\"}
                    kblayouts=${val%%\"*}
                fi
                ;;
            *Option*\"XkbVariant\"*)
                if [ -z "$kbvariants" ]; then
                    val=${line#*\"XkbVariant\"}
                    val=${val#*\"}
                    kbvariants=${val%%\"*}
                fi
                ;;
        esac
    done < /etc/X11/xorg.conf.d/00-keyboard.conf
fi
if [ -z "$kblayouts" ] && [ -r /etc/vconsole.conf ]; then
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            XKBLAYOUT=*)
                if [ -z "$kblayouts" ]; then
                    val=${line#XKBLAYOUT=}
                    val=${val#\"}; val=${val%\"}
                    kblayouts=$val
                fi
                ;;
            XKBVARIANT=*)
                if [ -z "$kbvariants" ]; then
                    val=${line#XKBVARIANT=}
                    val=${val#\"}; val=${val%\"}
                    kbvariants=$val
                fi
                ;;
        esac
    done < /etc/vconsole.conf
fi
if [ "$caps" != "1" ]; then
    for led in /sys/class/leds/*capslock/brightness; do
        [ -r "$led" ] || continue
        IFS= read -r val <"$led" 2>/dev/null || val=""
        if [ "$val" = "1" ]; then
            caps="1"
            break
        fi
    done
fi

has_startx=0
command -v startx >/dev/null 2>&1 && has_startx=1
has_orca=0
command -v orca >/dev/null 2>&1 && has_orca=1

exec_ok() {
    f=$1
    te=""
    ex=""
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            TryExec=*)
                [ -z "$te" ] && te=${line#TryExec=}
                ;;
            Exec=*)
                if [ -z "$ex" ]; then
                    val=${line#Exec=}
                    val=${val#"${val%%[! 	]*}"}
                    case "$val" in
                        \"*) val=${val#\"}; val=${val%%\"*} ;;
                        \'*) val=${val#\'}; val=${val%%\'*} ;;
                        *)   val=${val%%[ 	]*} ;;
                    esac
                    ex=$val
                fi
                ;;
        esac
    done < "$f"
    if [ -n "$te" ]; then
        case "$te" in /*) [ -x "$te" ] ;; *) command -v "$te" >/dev/null 2>&1 ;; esac
        return $?
    fi
    [ -n "$ex" ] || return 1
    case "$ex" in /*) [ -x "$ex" ] ;; *) command -v "$ex" >/dev/null 2>&1 ;; esac
}

accounts=$(
    for f in /var/lib/AccountsService/users/*; do
        [ -r "$f" ] || continue
        u=$(basename "$f")
        xsess=""
        while IFS= read -r line || [ -n "$line" ]; do
            case "$line" in
                Session=*)  xsess=${line#Session=}; break ;;
                XSession=*) xsess=${line#XSession=}; break ;;
            esac
        done < "$f"
        [ -n "$xsess" ] && jq -n --arg u "$u" --arg s "$xsess" '{user:$u,session:$s}'
    done | jq -s .
)

profiles=$(
    for d in "$cache"/users/*; do
        [ -d "$d" ] || continue
        u=$(basename "$d")
        p=$(read_or_empty "$d/profile.json")
        wp=""
        for f in "$d"/wallpaper "$d"/wallpaper.*; do
            [ -r "$f" ] && { wp=$f; break; }
        done
        av=""
        for f in "$d"/avatar "$d"/avatar.* "/var/lib/AccountsService/icons/$u"; do
            [ -r "$f" ] && { av=$f; break; }
        done
        jq -n --arg u "$u" --arg p "$p" --arg wp "$wp" --arg av "$av" '{user:$u,profile:$p,wallpaper:$wp,avatar:$av}'
    done | jq -s .
)

sessions=$(
    for pair in "wayland:$wl" "wayland:/usr/local/share/wayland-sessions" "x11:$xs" "x11:/usr/local/share/xsessions"; do
        t=${pair%%:*}
        dir=${pair#*:}
        [ -d "$dir" ] || continue
        if [ "$t" = "x11" ] && [ "$has_startx" -eq 0 ]; then
            continue
        fi
        for f in "$dir"/*.desktop; do
            [ -r "$f" ] || continue
            exec_ok "$f" || continue
            jq -n --arg path "$f" --arg type "$t" --arg text "$(cat "$f" 2>/dev/null || true)" '{path:$path,type:$type,text:$text}'
        done
    done | jq -s .
)

passwd_data=""
if command -v getent >/dev/null 2>&1; then
    if command -v timeout >/dev/null 2>&1; then
        passwd_data=$(timeout 2 getent passwd 2>/dev/null || true)
    else
        passwd_data=$(getent passwd 2>/dev/null || true)
    fi
fi
[ -n "$passwd_data" ] || passwd_data=$(read_or_empty /etc/passwd)

jq -n \
    --arg hostname "$host" \
    --arg wifi "$wifi" \
    --arg eth "$eth" \
    --arg kb "$kb" \
    --arg kblayouts "$kblayouts" \
    --arg kbvariants "$kbvariants" \
    --arg caps "$caps" \
    --arg hasStartx "$has_startx" \
    --arg hasOrca "$has_orca" \
    --arg config "$(read_or_empty "$etc/config.json")" \
    --arg state "$(read_or_empty "$state/state.json")" \
    --arg passwd "$passwd_data" \
    --argjson accounts "${accounts:-[]}" \
    --argjson profiles "${profiles:-[]}" \
    --argjson sessions "${sessions:-[]}" \
    '{hostname:$hostname,wifi:$wifi,eth:$eth,kb:$kb,kblayouts:$kblayouts,kbvariants:$kbvariants,caps:$caps,hasStartx:$hasStartx,hasOrca:$hasOrca,config:$config,state:$state,passwd:$passwd,accounts:$accounts,profiles:$profiles,sessions:$sessions}'
