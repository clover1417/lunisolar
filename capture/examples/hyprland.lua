hl.on("hyprland.start", function()
    hl.exec_cmd("solar --serve --shortcuts manual")
end)

hl.bind("Print", hl.dsp.exec_cmd("solar --press"))
hl.bind("Print", hl.dsp.exec_cmd("solar --release"), { release = true })
hl.bind("CTRL + Print", hl.dsp.exec_cmd("solar --press --edit"))
hl.bind("SHIFT + Print", hl.dsp.exec_cmd("solar --press --window"))

hl.bind("SUPER + SHIFT + R", hl.dsp.exec_cmd("solar record choose"), { description = "Solar record" })
hl.bind("SUPER + ALT + R", hl.dsp.exec_cmd("solar record toggle"), { description = "Solar record now" })
hl.bind("SUPER + ALT + G", hl.dsp.exec_cmd("solar record save"), { description = "Solar replay" })

hl.layer_rule({
    name = "solar-instant-selection",
    match = { namespace = "^solar-selection$" },
    no_anim = true,
})
