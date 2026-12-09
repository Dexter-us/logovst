import music

# A note-off becomes the tap time. MIDI 60 is unshifted.
music.velocity(96)
music.gate(0.8)
music.swing(58)

# Five generated notes produce five taps.
music.ratchet(4.1)
music.note(60, 1.0)

# A rest leaves a gap before the next note.
music.rest(0.25)
music.note(67, 0.5)

# Each chord pitch creates a simultaneous pitched tap.
music.chord([60, 64, 67], 0.5)
