import delay

# Matches music.swing(58) in PyLogo Groove.
delay.swing(58)

# Four delayed hits using 4.1 subdivisions; the dry input is hit one.
delay.ratchet(4.1)
delay.tap_beats(1.0, 7, 0.18, 0.6)

# Three delayed hits with the same spacing, then silence.
delay.ratchet_spacing(4.1)
delay.tap_beats(1.0, -5, 0.12, 0.45)

# An ordinary swung echo.
delay.tap_beats(1.5, 12, 0.08, 0.35)
