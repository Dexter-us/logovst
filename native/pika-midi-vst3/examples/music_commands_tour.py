import music

music.tempo(108)
music.channel(1)
music.program_change(38)
music.control_change(1, 64)
music.velocity(96)
music.gate(0.8)
music.swing(58)
music.pitch_bend(8192)

music.note(36, 1.0)
music.steal(0.1)

music.note(43, 0.75)
music.extend(0.25)

music.anticipate(0.125)
music.chord([48, 55, 60], 1.0)
music.rest(0.5)

music.ratchet(4.1)
music.note(36, 1.0)

music.ratchet_spacing(4.1)
music.note(43, 1.0)

music.slide(48, 60, 1.0)
music.wait(15)
