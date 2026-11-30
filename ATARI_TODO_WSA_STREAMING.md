# Stream long installed planar WSAs

The PWS/PWM player currently loads all XOR deltas before playing frame zero.
Measure peak RAM and frame pacing with a bounded read buffer for long,
mostly sequential intro and campaign clips. Preserve the seed, wrap delta,
and bounds validation; keep the existing file format if possible. Test against
slow storage before replacing resident playback. First-frame previews already
avoid loading the animation, and short Mentat loops and reverse radar playback
can stay resident.
