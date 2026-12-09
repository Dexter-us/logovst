import delay

# In Tape mode, pitch changes also change the repeat spacing.
for step in range(4):
    delay.tap_beats(0.5 * (step + 1), step * 3, 0.2, 0.65)
