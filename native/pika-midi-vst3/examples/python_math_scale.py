import math
import music

music.tempo(108)
music.channel(1)
music.velocity(88)
music.gate(0.9)

root = 48
half_beat = 1 / 2
octave = int(math.sqrt(12 ** 2))
scale = [0, 2, 4, 5, 7, 9, 11, 12]

# Build a C-major ascent with Python arithmetic, a list, and math.sqrt.
for step in scale:
    pitch = root + step
    if step == 12:
        pitch = root + octave
    velocity = 84 + int(12 * math.sin(pitch * math.pi / 24))
    music.velocity(velocity)
    music.note(pitch, half_beat)
    music.rest(half_beat / 2)

music.chord([root, root + 4, root + 7], 1.0)
