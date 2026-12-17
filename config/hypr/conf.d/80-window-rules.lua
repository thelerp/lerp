-- Every window opens floating. The window plugin looks up float-by-default
-- by name, so it must stay the first rule.
hl.window_rule({
    name = "float-by-default",
    match = { class = ".*" },
    float = true,
})

-- XWayland drag helpers have no class or title; keep them from taking focus.
hl.window_rule({
    name = "fix-xwayland-drags",
    match = { class = "^$", title = "^$", xwayland = true, float = true, fullscreen = false, pin = false },
    no_focus = true,
})

hl.window_rule({
    name = "move-hyprland-run",
    match = { class = "hyprland-run" },
    move = "20 monitor_h-120",
    float = true,
})

-- Web browsers paint opaque content on ARGB swapchains; force_rgbx lets them
-- occlude windows and live blur underneath instead of forcing full-screen redraws.
hl.window_rule({
    name = "opaque-browsers",
    match = { class = "^(firefox|firefox-esr|zen|zen-browser|chromium|google-chrome|brave-browser|vivaldi-stable)$" },
    force_rgbx = true,
})
