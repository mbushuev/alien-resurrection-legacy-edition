// Linear gravity waves, Y up. Shared by the CPU mesh, lens and GLSL.
// (kx, kz, amplitude, signed angular speed, phase) in MAP units and
// seconds. omega^2 = 96 * length(k), rounded to whole cycles in 4096 s.
#define WATER_MODES(M) \
    M( 0.019, 0.013, 1.86,  1.48642738, 0.00) \
    M(-0.017, 0.029, 1.08, -1.79629150, 1.82) \
    M( 0.041,-0.022, 0.52,  2.11382553, 4.17)
