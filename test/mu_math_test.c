// Host-side unit tests for mu_math.h
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../mu_math.h"

static int tests_run = 0, tests_pass = 0;

#define CHECK(cond, msg) do { \
    tests_run++; \
    if (!(cond)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); } \
    else { tests_pass++; } \
} while(0)

#define APPROX(a, b, tol) (fabsf((a)-(b)) <= (tol) * ((b) != 0 ? fabsf(b) : 1.0f))

// --- Test 1: T37-0 geometry (toroids.info: OD=9.53, ID=5.21, H=3.25) ---
static void test_geometry(void) {
    float ae, le;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);
    float ae_mm2 = ae * 1e6f;
    float le_mm  = le * 1e3f;
    printf("  T37-0: A_e=%.2f mm^2, l_e=%.2f mm\n", ae_mm2, le_mm);
    CHECK(APPROX(ae_mm2, 7.02f, 0.02f), "T37-0 A_e ~ 7.02 mm^2");
    CHECK(APPROX(le_mm, 23.16f, 0.02f), "T37-0 l_e ~ 23.16 mm");
}

// --- Test 2: S11 -> Z conversion ---
static void test_s11_to_z(void) {
    float zr, zi;
    // Open: S11 = +1 -> Z = inf (clamped)
    mu_s11_to_z(1.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(zr > 1e8f, "Open -> Z ~ inf");

    // Short: S11 = -1 -> Z = 0
    mu_s11_to_z(-1.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(fabsf(zr) < 0.01f && fabsf(zi) < 0.01f, "Short -> Z ~ 0");

    // 50 ohm: S11 = 0 -> Z = 50
    mu_s11_to_z(0.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(APPROX(zr, 50.0f, 0.01f) && APPROX(zi, 0.0f, 0.01f), "Match -> Z=50");

    // 100 ohm: S11 = (100-50)/(100+50) = 1/3
    mu_s11_to_z(1.0f/3.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(APPROX(zr, 100.0f, 0.1f) && APPROX(zi, 0.0f, 0.1f), "100 ohm load");

    // Inductive: Z = 10 + j100 -> Gamma = (Z-50)/(Z+50)
    float nre = 10.0f - 50.0f, nim = 100.0f;
    float dre = 10.0f + 50.0f, dim = 100.0f;
    float d2 = dre*dre + dim*dim;
    float gre = (nre*dre + nim*dim) / d2;
    float gim = (nim*dre - nre*dim) / d2;
    mu_s11_to_z(gre, gim, 50.0f, &zr, &zi);
    CHECK(APPROX(zr, 10.0f, 0.01f) && APPROX(zi, 100.0f, 0.01f), "Inductive round-trip");
}

// --- Test 3: mu' recovery via full chain (T37-0, N=2, 7MHz) ---
// Synthesize ideal S11: L = mu0*mu_i*N^2*Ae/le -> Z = (Rw+Rc) + jwL -> Gamma
// then run the same mu_s11_to_z + mu_from_z chain as firmware; mu' error < 5%
static void test_mu_extraction(void) {
    float ae, le;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);
    int n = 2;
    float mu_i = 1286.0f;  // T37-0 (toroids.info AL=0.49uH/N^2)
    float f = 7.0e6f;
    float w = 2.0f * MU_PI * f;

    float L_expected = MU_MU0 * mu_i * n * n * ae / le;   // ~1.96 uH
    float z_im = w * L_expected;                           // ~86 ohm
    float r_wire = 0.15f;
    float z_re = r_wire + 0.5f;                             // + 0.5 ohm core loss

    // Build Gamma = (Z - Z0)/(Z + Z0)
    float num_re = z_re - 50.0f, num_im = z_im;
    float den_re = z_re + 50.0f, den_im = z_im;
    float den2 = den_re * den_re + den_im * den_im;
    float g_re = (num_re * den_re + num_im * den_im) / den2;
    float g_im = (num_im * den_re - num_re * den_im) / den2;

    // Firmware chain: S11 -> Z -> mu
    float zr, zi;
    mu_s11_to_z(g_re, g_im, 50.0f, &zr, &zi);
    float mu_p, mu_dp;
    mu_from_z(f, zr, zi, r_wire, n, ae, le, &mu_p, &mu_dp);

    printf("  mu'=%.1f (expect ~%.0f), mu''=%.3f, |G|=%.4f\n",
           mu_p, mu_i, mu_dp, sqrtf(g_re*g_re + g_im*g_im));
    CHECK(APPROX(mu_p, mu_i, 0.05f), "mu' recovered within 5% of mu_i");
    CHECK(mu_dp > 0.0f && mu_dp < 10.0f, "mu'' positive and reasonable");
}

// --- Test 4: SRF detection ---
static void test_srf(void) {
    int npts = 5;
    float freqs[] = {1e6f, 5e6f, 9e6f, 11e6f, 20e6f};
    float z_re[]  = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    float z_im[]  = {50.0f, 30.0f, 2.0f, -5.0f, -20.0f};
    float srf = mu_detect_srf(z_re, z_im, freqs, npts);
    printf("  SRF = %.2f MHz (expect ~9.7 MHz)\n", srf / 1e6f);
    CHECK(srf > 8e6f && srf < 12e6f, "SRF detected between 8-12 MHz");

    // No crossing -> 0
    float z_im2[] = {50.0f, 30.0f, 20.0f, 10.0f, 5.0f};
    CHECK(mu_detect_srf(z_re, z_im2, freqs, npts) == 0.0f, "No crossing -> 0");
}

// --- Test 5: N suggestion (target |Z| ~ 50 ohm) ---
static void test_n_suggest(void) {
    float ae, le;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);
    // T37-0, mu_hat = 1286, 7MHz, target 50 ohm
    int n = mu_suggest_turns(7.0e6f, 1286.0f, ae, le, 50.0f);
    printf("  N_suggested @7MHz = %d\n", n);
    CHECK(n == 2, "N suggestion = 2 for T37-0 @7MHz/50ohm");
    // 1.8 MHz -> N = 3
    CHECK(mu_suggest_turns(1.8e6f, 1286.0f, ae, le, 50.0f) == 3,
          "N suggestion = 3 for T37-0 @1.8MHz/50ohm");
    // no estimate -> no suggestion
    CHECK(mu_suggest_turns(7.0e6f, 0.0f, ae, le, 50.0f) == 0,
          "no estimate -> no suggestion");
}

// --- Test 6: Edge cases ---
static void test_edge_cases(void) {
    float ae, le, mu_p, mu_dp;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);

    // Capacitive (negative X) -> invalid
    mu_from_z(7e6f, 1.0f, -10.0f, 0.5f, 5, ae, le, &mu_p, &mu_dp);
    CHECK(mu_p < 0, "Capacitive -> invalid (mu_p < 0)");

    // R_wire too large -> mu'' clamped to 0
    mu_from_z(7e6f, 0.3f, 100.0f, 5.0f, 5, ae, le, &mu_p, &mu_dp);
    CHECK(mu_dp >= 0.0f, "mu'' clamped to >= 0");

    // N clamped to [1,99]
    int n1 = mu_suggest_turns(144e6f, 3000.0f, ae, le, 50.0f);
    CHECK(n1 >= 1 && n1 <= 99, "N clamped to [1,99]");

    // Degenerate geometry
    float ae2, le2;
    mu_geometry(10.0f, 10.0f, 5.0f, &ae2, &le2);
    CHECK(ae2 == 0.0f, "ID == OD -> A_e = 0");
    CHECK(mu_suggest_turns(7e6f, 100.0f, ae2, le2, 50.0f) == 0,
          "A_e = 0 -> no suggestion");
}

int main(void) {
    printf("=== mu_math.h unit tests ===\n");
    test_geometry();
    test_s11_to_z();
    test_mu_extraction();
    test_srf();
    test_n_suggest();
    test_edge_cases();
    printf("\n%d/%d tests passed\n", tests_pass, tests_run);
    return (tests_pass == tests_run) ? 0 : 1;
}
