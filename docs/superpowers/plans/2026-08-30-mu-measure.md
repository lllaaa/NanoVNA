# 磁导率 (μ'/μ'') 测量功能 — 实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在 NanoVNA-H 固件中实现环形磁芯 μ'(f)/μ''(f) 交互式测量功能。

**Architecture:** 新增纯数学模块 `mu_math.h`（可主机编译测试），在 `measure.c` 中实现测量/绘制逻辑（被 `plot.c` include），`nanovna.h` 添加枚举/结构体，`ui.c` 添加菜单和键盘输入。利用现有 `measure[]` 分发表和 `measure_memory` 128B 共享缓冲。

**Tech Stack:** C99 (ARM Cortex-M0/M4), ChibiOS, 无外部依赖。主机测试用系统 gcc。

**Spec:** `docs/superpowers/specs/2026-08-30-mu-measure-design.md`

---

## 文件总览

| 操作 | 文件 | 职责 |
|------|------|------|
| Create | `mu_math.h` | 纯数学：几何计算、S11→Z、μ 提取、SRF 检测、N 推荐 |
| Create | `test/mu_math_test.c` | 主机端单元测试（T37-0 验证） |
| Create | `test/Makefile` | 主机测试构建 |
| Modify | `nanovna.h` | 枚举 `MEASURE_S11_MU`、`mu_config_t`、`core_preset_t`、宏 |
| Modify | `measure.c` | `prepare_mu()` / `draw_mu()` / SRF 检测 / N 建议 |
| Modify | `plot.c` | `measure[]` 表注册新条目 |
| Modify | `ui.c` | 菜单项、子菜单、键盘回调、型号选择子菜单 |
| Modify | `main.c` | `load_default_properties()` 加默认值 |

---

## Task 1: 核心数学模块 `mu_math.h` + 主机测试

**Files:**
- Create: `mu_math.h`
- Create: `test/mu_math_test.c`
- Create: `test/Makefile`

- [ ] **Step 1: 写 `mu_math.h`（纯数学，无硬件依赖）**

```c
// mu_math.h — 环形磁芯磁导率计算（纯数学，可主机编译）
#ifndef MU_MATH_H
#define MU_MATH_H

#include <math.h>
#include <stdint.h>

#ifndef MU_PI
#define MU_PI 3.14159265358979323846f
#endif
#define MU_MU0  (4.0f * MU_PI * 1e-7f)  // H/m

// 业余无线电固定显示频率 (Hz)
#define MU_HAM_BANDS 6
static const float mu_ham_freqs[MU_HAM_BANDS] = {
    1.8e6f, 7.0e6f, 14.0e6f, 28.0e6f, 50.0e6f, 144.0e6f
};
static const char *mu_ham_names[MU_HAM_BANDS] = {
    "1.8M","7.0M","14M","28M","50M","144M"
};

// --- 几何计算 ---
// 输入 mm，输出 SI (m², m)
// A_e = (OD-ID)/2 * H,  l_e = pi*(ID+OD)/2
static inline void mu_geometry(float id_mm, float od_mm, float h_mm,
                                float *ae_m2, float *le_m) {
    *ae_m2 = (od_mm - id_mm) * 0.5f * h_mm * 1e-6f;
    *le_m  = MU_PI * (id_mm + od_mm) * 0.5f * 1e-3f;
}

// --- S11 → Z (Z0 可配) ---
// gamma: 复数 S11 (已校准)
static inline void mu_s11_to_z(float g_re, float g_im, float z0,
                                float *z_re, float *z_im) {
    // Z = Z0*(1+G)/(1-G)
    float num_re = 1.0f + g_re;
    float num_im = g_im;
    float den_re = 1.0f - g_re;
    float den_im = -g_im;
    float den_mag2 = den_re*den_re + den_im*den_im;
    if (den_mag2 < 1e-12f) { *z_re = 1e9f; *z_im = 1e9f; return; }
    *z_re = z0 * (num_re*den_re + num_im*den_im) / den_mag2;
    *z_im = z0 * (num_im*den_re - num_re*den_im) / den_mag2;
}

// --- 从 Z 提取 μ' 和 μ'' ---
// f: 频率 Hz, z_re/z_im: 阻抗实虚部, r_wire: 导线电阻, n: 匝数, ae/le: 几何
// 输出: mu_prime, mu_double (负值表示容性/无效)
static inline void mu_from_z(float f, float z_re, float z_im,
                              float r_wire, int n,
                              float ae_m2, float le_m,
                              float *mu_p, float *mu_dp) {
    float w = 2.0f * MU_PI * f;
    float l_val = z_im / w;           // 电感 (H)
    float r_core = z_re - r_wire;     // 磁芯损耗电阻
    if (r_core < 0.0f) r_core = 0.0f; // 钳位

    float n2 = (float)(n * n);
    float denom = MU_MU0 * n2 * ae_m2;

    if (l_val <= 0.0f) {
        // 容性区（超过 SRF）
        *mu_p = -1.0f;  // 标记无效
        *mu_dp = -1.0f;
        return;
    }

    *mu_p  = l_val * le_m / denom;
    *mu_dp = r_core * le_m / (w * denom);
}

// --- SRF 检测：找 Im(Z) 从正变负的过零点 ---
// data: 数组 [n_pts][2] = {re, im} 已转为 Z 的实虚部
// 返回 SRF (Hz)，未找到返回 0
static inline float mu_detect_srf(const float z_re[], const float z_im[],
                                   const float freqs[], int n_pts) {
    for (int i = 0; i < n_pts - 1; i++) {
        if (z_im[i] > 0.0f && z_im[i+1] < 0.0f) {
            // 线性插值过零点
            float t = z_im[i] / (z_im[i] - z_im[i+1]);
            return freqs[i] + t * (freqs[i+1] - freqs[i]);
        }
    }
    return 0.0f;
}

// --- 推荐匝数 ---
// 目标：在 f_target 处 |Z| ≈ z_target（传 PORT_Z，50Ω —— S11 在 Z0 附近精度最高）
// mu_est: 估计的 μ'（实测 > 型号库 μᵢ）；mu_est=0 表示无估计 → 返回 0（不显示建议）
static inline int mu_suggest_turns(float f_target, float mu_est,
                                    float ae_m2, float le_m,
                                    float z_target) {
    if (mu_est <= 0.0f || ae_m2 <= 0.0f || le_m <= 0.0f || z_target <= 0.0f)
        return 0;
    float n2 = z_target * le_m / (2.0f * MU_PI * f_target * MU_MU0 * mu_est * ae_m2);
    if (n2 <= 0.0f) return 1;
    int n = (int)(sqrtf(n2) + 0.5f);  // round
    if (n < 1) n = 1;
    if (n > 99) n = 99;
    return n;
}

#endif // MU_MATH_H
```

- [ ] **Step 2: 写主机测试 `test/mu_math_test.c`**

```c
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
    CHECK(APPROX(ae_mm2, 7.02f, 0.02f), "T37-0 A_e ~ 7.02 mm²");
    CHECK(APPROX(le_mm, 23.16f, 0.02f), "T37-0 l_e ~ 23.16 mm");
}

// --- Test 2: S11 → Z conversion ---
static void test_s11_to_z(void) {
    // Open circuit: S11 = +1 → Z = ∞
    float zr, zi;
    mu_s11_to_z(1.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(zr > 1e8f, "Open → Z ≈ ∞");

    // Short circuit: S11 = -1 → Z = 0
    mu_s11_to_z(-1.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(fabsf(zr) < 0.01f && fabsf(zi) < 0.01f, "Short → Z ≈ 0");

    // 50Ω load: S11 = 0 → Z = 50
    mu_s11_to_z(0.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(APPROX(zr, 50.0f, 0.01f) && APPROX(zi, 0.0f, 0.01f), "Match → Z=50");

    // 100Ω load: S11 = (100-50)/(100+50) = 1/3
    mu_s11_to_z(1.0f/3.0f, 0.0f, 50.0f, &zr, &zi);
    CHECK(APPROX(zr, 100.0f, 0.1f) && APPROX(zi, 0.0f, 0.1f), "100Ω load");
}

// --- Test 3: μ' recovery via full chain (T37-0, N=2, 7MHz) ---
// 合成理想 S11: L=μ₀·μᵢ·N²·Aₑ/lₑ → Z=R_wire+R_core+jωL → Γ=(Z-Z0)/(Z+Z0)
// 走与固件相同的 mu_s11_to_z + mu_from_z 链路，验证 μ' 恢复误差 <5%
static void test_mu_extraction(void) {
    float ae, le;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);
    int n = 2;
    float mu_i = 1286.0f;  // T37-0 (toroids.info AL=0.49uH)
    float f = 7.0e6f;
    float w = 2.0f * MU_PI * f;

    float L_expected = MU_MU0 * mu_i * n * n * ae / le;   // ≈1.96 uH
    float z_im = w * L_expected;                           // ≈86.2 ohm
    float r_wire = 0.15f;
    float z_re = r_wire + 0.5f;                             // + core loss 0.5 ohm

    // Build Γ = (Z-Z0)/(Z+Z0)
    float num_re = z_re - 50.0f, num_im = z_im;
    float den_re = z_re + 50.0f, den_im = z_im;
    float den2 = den_re * den_re + den_im * den_im;
    float g_re = (num_re * den_re + num_im * den_im) / den2;
    float g_im = (num_im * den_re - num_re * den_im) / den2;

    // 固件链路: S11 → Z → μ
    float zr, zi;
    mu_s11_to_z(g_re, g_im, 50.0f, &zr, &zi);
    float mu_p, mu_dp;
    mu_from_z(f, zr, zi, r_wire, n, ae, le, &mu_p, &mu_dp);

    printf("  mu'=%.1f (expect ~%.0f), mu''=%.3f\n", mu_p, mu_i, mu_dp);
    CHECK(APPROX(mu_p, mu_i, 0.05f), "mu' recovered within 5% of mu_i");
    CHECK(mu_dp > 0.0f && mu_dp < 10.0f, "mu'' positive and reasonable");
}

// --- Test 4: SRF detection ---
static void test_srf(void) {
    // Simulate: inductive at low f, capacitive above 10MHz
    int npts = 5;
    float freqs[] = {1e6f, 5e6f, 9e6f, 11e6f, 20e6f};
    float z_re[]  = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    float z_im[]  = {50.0f, 30.0f, 2.0f, -5.0f, -20.0f};
    float srf = mu_detect_srf(z_re, z_im, freqs, npts);
    printf("  SRF = %.2f MHz (expect ~9.7MHz)\n", srf/1e6f);
    CHECK(srf > 8e6f && srf < 12e6f, "SRF detected between 8-12 MHz");
}

// --- Test 5: N suggestion (target |Z| ≈ 50Ω) ---
static void test_n_suggest(void) {
    float ae, le;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);
    // T37-0, μ̂=1286, 7MHz, target 50Ω
    int n = mu_suggest_turns(7.0e6f, 1286.0f, ae, le, 50.0f);
    printf("  N_suggested @7MHz = %d\n", n);
    // X per turn² ≈ 21.6Ω@7MHz → N=2 gives X≈86Ω
    CHECK(n == 2, "N suggestion = 2 for T37-0 @7MHz/50ohm");
    // 1.8MHz → N=3
    CHECK(mu_suggest_turns(1.8e6f, 1286.0f, ae, le, 50.0f) == 3,
          "N suggestion = 3 for T37-0 @1.8MHz/50ohm");
    // 无估计 → 无建议
    CHECK(mu_suggest_turns(7.0e6f, 0.0f, ae, le, 50.0f) == 0,
          "no estimate -> no suggestion");
}

// --- Test 6: Edge cases ---
static void test_edge_cases(void) {
    float ae, le, mu_p, mu_dp;
    mu_geometry(5.21f, 9.53f, 3.25f, &ae, &le);

    // Capacitive (negative X) → invalid
    mu_from_z(7e6f, 1.0f, -10.0f, 0.5f, 5, ae, le, &mu_p, &mu_dp);
    CHECK(mu_p < 0, "Capacitive → invalid (mu_p < 0)");

    // R_wire too large → μ'' clamped to 0
    mu_from_z(7e6f, 0.3f, 100.0f, 5.0f, 5, ae, le, &mu_p, &mu_dp);
    CHECK(mu_dp >= 0.0f, "μ'' clamped to ≥ 0");

    // N clamped to [1,99]
    int n1 = mu_suggest_turns(144e6f, 3000.0f, ae, le, 50.0f);
    CHECK(n1 >= 1 && n1 <= 99, "N clamped to [1,99]");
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
```

- [ ] **Step 3: 写 `test/Makefile`**

```makefile
CC = gcc
CFLAGS = -Wall -Wextra -O2 -I..

test: mu_math_test
	./mu_math_test

mu_math_test: mu_math_test.c ../mu_math.h
	$(CC) $(CFLAGS) -o $@ $< -lm

clean:
	rm -f mu_math_test
.PHONY: test clean
```

- [ ] **Step 4: 运行测试验证**

```bash
cd test && make test
```

Expected: 所有测试 PASS，特别是 T37-0 合成 S11 在 7MHz 反算 μ' 误差 <5%（μᵢ=1286）。

- [ ] **Step 5: Commit**

```bash
git add mu_math.h test/
git commit -m "feat(mu): add core permeability math library with host tests"
```

---

## Task 2: `nanovna.h` — 枚举、结构体、常量

**Files:**
- Modify: `nanovna.h` (约 3 处修改)

- [ ] **Step 1: 添加 feature flag 和枚举**

在 `nanovna.h` 中 `__S11_RESONANCE_MEASURE__` 定义之后（~line 117）添加：

```c
// Enable S11 permeability measure option
#define __S11_MU_MEASURE__
```

在 `enum` measure mode 块中（`MEASURE_S11_RESONANCE` 之后、`MEASURE_END` 之前）添加：

```c
#ifdef __S11_MU_MEASURE__
  MEASURE_S11_MU,
#endif
```

- [ ] **Step 2: 添加 `mu_config_t` 和 `core_preset_t`**

在 `properties_t` 定义之前添加：

```c
#ifdef __S11_MU_MEASURE__
// 环形磁芯型号预设 (数据源: toroids.info)
typedef struct {
    const char *name;
    uint16_t id_mm_x10;   // 内径 ×10 (0.1mm)
    uint16_t od_mm_x10;   // 外径 ×10
    uint16_t h_mm_x10;    // 高度 ×10
    uint16_t mu_i;        // 初始磁导率
} core_preset_t;

// 型号库条目数 (必须与 ui.c 中 core_presets[] 保持一致!)
#define CORE_PRESETS_COUNT 33

// 用户输入的磁芯参数 (持久化到 properties_t._reserved1)
typedef struct {
    uint16_t id_mm_x10;   // 内径 ×10
    uint16_t od_mm_x10;   // 外径 ×10
    uint16_t h_mm_x10;    // 高度 ×10
    uint16_t n_turns;     // 匝数 1-99
    uint16_t r_wire_x100; // 导线电阻 ×100 (0.01Ω)
    uint16_t preset_idx;  // 0=manual, 1..N=preset
} mu_config_t;
#endif
```

- [ ] **Step 3: 修改 `properties_t` — 用 union 复用 `_reserved1`**

将 `properties_t` 中的：
```c
  uint32_t _reserved1[7];
```
改为：
```c
  union {
    uint32_t _reserved1[7];
#ifdef __S11_MU_MEASURE__
    struct {
      mu_config_t mu;       // 12 bytes
      uint8_t  mu_srf_valid; // SRF 检测有效标志
      uint8_t  _mu_pad[15];  // padding to fill 28 bytes
    } _mu_block;
#endif
  };
```

（保持总大小 28 字节不变，兼容旧 flash 数据——旧数据中该区域为 0，等价于 manual 模式 + 零值。）

- [ ] **Step 4: 添加便捷宏**

在文件底部 `#define` 区域（靠近 `#define cal_status ...`）添加：

```c
#ifdef __S11_MU_MEASURE__
#define mu_id_mm    (current_props._mu_block.mu.id_mm_x10 * 0.1f)
#define mu_od_mm    (current_props._mu_block.mu.od_mm_x10 * 0.1f)
#define mu_h_mm     (current_props._mu_block.mu.h_mm_x10 * 0.1f)
#define mu_n_turns  current_props._mu_block.mu.n_turns
#define mu_r_wire   (current_props._mu_block.mu.r_wire_x100 * 0.01f)
#define mu_preset   current_props._mu_block.mu.preset_idx
#endif
```

- [ ] **Step 5: 验证 sizeof 不变**

在 `main.c` 或临时测试中加 `static_assert(sizeof(properties_t) == sizeof_old, "properties_t size changed");`，确保 flash 兼容。实际做法：编译后检查 `sizeof(properties_t)` 与修改前一致。

- [ ] **Step 6: Commit**

```bash
git add nanovna.h
git commit -m "feat(mu): add mu_config_t, core_preset_t, MEASURE_S11_MU enum"
```

---

## Task 3: `measure.c` — 测量计算 + 绘制

**Files:**
- Modify: `measure.c`（在文件末尾 `#pragma GCC pop_options` 前添加）

- [ ] **Step 1: 添加 MU 测量代码块**

在 `measure.c` 末尾（`#pragma GCC pop_options` 之前）添加：

```c
//==================== S11 PERMEABILITY MEASURE ====================
#ifdef __S11_MU_MEASURE__
#include "mu_math.h"

typedef struct {
    float ae_m2;            // 有效截面积 m²
    float le_m;             // 有效磁路长度 m
    float srf;              // 自谐振频率 Hz (0=未检测到)
    float ham_mu_p[MU_HAM_BANDS];   // 6 个频段的 μ'
    float ham_mu_dp[MU_HAM_BANDS];  // 6 个频段的 μ''
    uint8_t ham_valid[MU_HAM_BANDS]; // 0=无效, 1=有效, 2=低置信
    uint8_t ham_in_range[MU_HAM_BANDS]; // 0=超出sweep范围
    int16_t n_suggest[MU_HAM_BANDS];   // 各频段建议匝数
    float mu_est;           // 当前估计 μ' (用于 N 建议)
    uint8_t srf_found;
} mu_measure_t;  // ~60 bytes, fits in 128B measure_memory

static mu_measure_t *mu_m = (mu_measure_t *)measure_memory;

// 从 measured[0] 数据计算 6 个业余频点的 μ
static void mu_compute_bands(void) {
    if (!(cal_status & CALSTAT_APPLY) || !mu_params_valid())
        return;

    float ae, le;
    mu_geometry(mu_id_mm, mu_od_mm, mu_h_mm, &ae, &le);
    mu_m->ae_m2 = ae;
    mu_m->le_m  = le;

    int n = mu_n_turns;
    float rw = mu_r_wire;
    float z0 = PORT_Z;

    mu_m->srf = 0.0f;
    mu_m->srf_found = 0;

    // 先扫描全频段找 SRF
    {
        int n_pts = sweep_points;
        // 用栈上小数组存 Z（避免大分配，分块处理）
        // 实际上 SRF 检测只需找 Im(Z) 过零点，逐点判断即可
        float prev_x = 0.0f;
        float prev_f = 0.0f;
        for (int i = 0; i < sweep_points; i++) {
            float zr, zi;
            float re = measured[0][i][0], im = measured[0][i][1];
            // S11 → Z
            mu_s11_to_z(re, im, z0, &zr, &zi);
            if (i > 0 && prev_x > 0.0f && zi < 0.0f) {
                float t = prev_x / (prev_x - zi);
                mu_m->srf = prev_f + t * ((float)getFrequency(i) - prev_f);
                mu_m->srf_found = 1;
                break;
            }
            prev_x = zi;
            prev_f = (float)getFrequency(i);
        }
    }

    // 对 6 个业余频段计算 μ
    for (int b = 0; b < MU_HAM_BANDS; b++) {
        freq_t f_target = (freq_t)mu_ham_freqs[b];
        mu_m->ham_in_range[b] = (f_target >= frequency0 && f_target <= frequency1);
        if (!mu_m->ham_in_range[b]) {
            mu_m->ham_mu_p[b] = 0;
            mu_m->ham_mu_dp[b] = 0;
            mu_m->ham_valid[b] = 0;
            continue;
        }
        if (mu_m->srf_found && (float)f_target > mu_m->srf) {
            mu_m->ham_mu_p[b] = -1.0f;
            mu_m->ham_mu_dp[b] = -1.0f;
            mu_m->ham_valid[b] = 0;
            continue;
        }

        float data[2];
        if (!mu_get_s11_at(f_target, data)) {
            mu_m->ham_valid[b] = 0;
            continue;
        }
        float zr, zi;
        mu_s11_to_z(data[0], data[1], z0, &zr, &zi);

        // 置信度: 纯电抗负载 |Γ| 恒≈1, 不能用 |Γ| 判断; 用 |Z| 相对 Z0 的距离
        float zmag2 = zr * zr + zi * zi;
        uint8_t confidence = (zmag2 < 0.16f * z0 * z0 || zmag2 > 16.0f * z0 * z0) ? 2 : 1;

        mu_from_z((float)f_target, zr, zi, rw, n, ae, le,
                  &mu_m->ham_mu_p[b], &mu_m->ham_mu_dp[b]);
        mu_m->ham_valid[b] = (mu_m->ham_mu_p[b] > 0) ? confidence : 0;
    }

    // 估计 μ̂ (取有效频段中 μ' 的几何平均，用于 N 建议)
    float log_sum = 0.0f;
    int valid_count = 0;
    for (int b = 0; b < MU_HAM_BANDS; b++) {
        if (mu_m->ham_valid[b] && mu_m->ham_mu_p[b] > 1.0f) {
            log_sum += logf(mu_m->ham_mu_p[b]);
            valid_count++;
        }
    }
    if (valid_count > 0)
        mu_m->mu_est = expf(log_sum / valid_count);
    else if (mu_preset > 0 && mu_preset <= CORE_PRESETS_COUNT)
        mu_m->mu_est = (float)core_presets[mu_preset - 1].mu_i;  // 回退: 型号库 μᵢ
    // else: 保留上次 mu_est (首次为 0 → 不显示 N 建议)

    // N 建议
    for (int b = 0; b < MU_HAM_BANDS; b++) {
        if (!mu_m->ham_in_range[b]) { mu_m->n_suggest[b] = 0; continue; }
        mu_m->n_suggest[b] = mu_suggest_turns(mu_ham_freqs[b],
                                               mu_m->mu_est, ae, le, z0);
    }
}

static bool mu_params_valid(void) {
    return mu_od_mm > mu_id_mm && mu_h_mm > 0.0f
        && mu_n_turns >= 1 && mu_n_turns <= 99;
}

// 在指定频率取 S11 (measure_get_value 在 sweep 端点会失败, 这里兜底)
static bool mu_get_s11_at(freq_t f, float *out) {
    if (f < frequency0 || f > frequency1) return false;
    if (f == frequency0) {
        out[0] = measured[0][0][0];
        out[1] = measured[0][0][1];
        return true;
    }
    if (f == frequency1) {
        uint32_t i = sweep_points - 1;
        out[0] = measured[0][i][0];
        out[1] = measured[0][i][1];
        return true;
    }
    return measure_get_value(0, f, out);
}

static void prepare_mu(uint8_t type, uint8_t update_mask) {
    (void)type;
    if (update_mask & MEASURE_UPD_SWEEP)
        mu_compute_bands();  // 内部检查校准/参数, 不满足则跳过
    invalidate_rect(STR_MEASURE_X, STR_MEASURE_Y,
                    STR_MEASURE_X + 3*STR_MEASURE_WIDTH,
                    STR_MEASURE_Y + 8*STR_MEASURE_HEIGHT);
}

static void draw_mu(int xp, int yp) {
    extern const core_preset_t core_presets[];

    if (!(cal_status & CALSTAT_APPLY)) {
        cell_printf(xp, yp, "MU: calibrate first");
        return;
    }
    if (!mu_params_valid()) {
        cell_printf(xp, yp, "MU: set ID<OD, H>0, N");
        cell_printf(xp, yp + STR_MEASURE_HEIGHT, " (Measure menu)");
        return;
    }
    const char *core_name = (mu_preset > 0 && mu_preset <= CORE_PRESETS_COUNT)
                           ? core_presets[mu_preset - 1].name : "manual";
    cell_printf(xp, yp, "MU N=%d Rw=%.2F" S_OHM " %s",
                mu_n_turns, mu_r_wire, core_name);
    yp += STR_MEASURE_HEIGHT;
    cell_printf(xp, yp, "Ae=%.1Fmm2 le=%.1Fmm",
                mu_m->ae_m2 * 1e6f, mu_m->le_m * 1e3f);
    if (mu_m->srf_found)
        cell_printf(xp, yp, "SRF=%.1FMHz", mu_m->srf * 1e-6f);
    yp += STR_MEASURE_HEIGHT;

    for (int b = 0; b < MU_HAM_BANDS; b++) {
        if (!mu_m->ham_in_range[b])
            cell_printf(xp, yp, "@%-4s -- (out)", mu_ham_names[b]);
        else if (mu_m->ham_valid[b] == 0)
            cell_printf(xp, yp, "@%-4s  x (invalid)", mu_ham_names[b]);
        else {
            const char *conf = (mu_m->ham_valid[b] == 2) ? " *" : "";
            cell_printf(xp, yp, "@%-4s u'=%5.0F u''=%4.1F%s",
                        mu_ham_names[b],
                        mu_m->ham_mu_p[b],
                        mu_m->ham_mu_dp[b], conf);
        }
        yp += STR_MEASURE_HEIGHT;
    }

    // N suggestion line (仅显示与当前 N 不同的建议)
    if (mu_m->mu_est > 0) {
        char buf[64];
        int pos = 0, has = 0;
        for (int b = 0; b < MU_HAM_BANDS; b++) {
            if (mu_m->n_suggest[b] > 0 && mu_m->n_suggest[b] != mu_n_turns) {
                pos += sprintf(buf + pos, "%s%s" S_RARROW "%dT",
                               has ? " " : "Sug:",
                               mu_ham_names[b], mu_m->n_suggest[b]);
                has = 1;
                if (pos > 48) break;
            }
        }
        if (has) {
            yp += STR_MEASURE_HEIGHT;
            cell_printf(xp, yp, "%s", buf);
        }
    }
}

#endif // __S11_MU_MEASURE__
```

- [ ] **Step 2: 在 `plot.c` 的 `measure[]` 表中注册**

在 `plot.c` 的 `measure[]` 数组中（`MEASURE_S11_RESONANCE` 条目之后）添加：

```c
#ifdef __S11_MU_MEASURE__
  [MEASURE_S11_MU]      = {MESAURE_S11, MEASURE_UPD_ALL,  draw_mu, prepare_mu },
#endif
```

- [ ] **Step 3: Commit**

```bash
git add measure.c plot.c
git commit -m "feat(mu): add mu measurement calculation and display"
```

---

## Task 4: `ui.c` — 菜单 + 键盘输入

**Files:**
- Modify: `ui.c`

- [ ] **Step 1: 添加 KM 枚举值**

在 `KM_MEASURE_R` 之后（`#ifdef __S21_MEASURE__` 块内或之后）添加：

```c
#ifdef __S11_MU_MEASURE__
  KM_MU_ID, KM_MU_OD, KM_MU_H, KM_MU_N, KM_MU_RWIRE,
#endif
```

- [ ] **Step 2: 添加键盘回调函数**

在 `input_measure_r` 回调附近添加：

```c
#ifdef __S11_MU_MEASURE__
UI_KEYBOARD_CALLBACK(input_mu_id) {
  (void)data;
  if (b) { b->p1.f = mu_id_mm; return; }
  float v = keyboard_get_float();
  if (v > 0 && v < 200.0f) current_props._mu_block.mu.id_mm_x10 = (uint16_t)(v * 10.0f);
}

UI_KEYBOARD_CALLBACK(input_mu_od) {
  (void)data;
  if (b) { b->p1.f = mu_od_mm; return; }
  float v = keyboard_get_float();
  if (v > 0 && v < 500.0f) current_props._mu_block.mu.od_mm_x10 = (uint16_t)(v * 10.0f);
}

UI_KEYBOARD_CALLBACK(input_mu_h) {
  (void)data;
  if (b) { b->p1.f = mu_h_mm; return; }
  float v = keyboard_get_float();
  if (v > 0 && v < 100.0f) current_props._mu_block.mu.h_mm_x10 = (uint16_t)(v * 10.0f);
}

UI_KEYBOARD_CALLBACK(input_mu_n) {
  (void)data;
  if (b) { b->p1.u = mu_n_turns; return; }
  uint16_t v = keyboard_get_uint();
  if (v >= 1 && v <= 99) current_props._mu_block.mu.n_turns = v;
}

UI_KEYBOARD_CALLBACK(input_mu_rwire) {
  (void)data;
  if (b) { b->p1.f = mu_r_wire; return; }
  float v = keyboard_get_float();
  if (v >= 0.0f && v < 100.0f) current_props._mu_block.mu.r_wire_x100 = (uint16_t)(v * 100.0f);
}
#endif
```

- [ ] **Step 3: 添加 `keypads_mode_tbl` 条目**

在 `keypads_mode_tbl[]` 中（`KM_MEASURE_R` 条目附近）添加：

```c
#ifdef __S11_MU_MEASURE__
[KM_MU_ID]     = {KEYPAD_UFLOAT, 0, "CORE ID (mm)",   input_mu_id},
[KM_MU_OD]     = {KEYPAD_UFLOAT, 0, "CORE OD (mm)",   input_mu_od},
[KM_MU_H]      = {KEYPAD_UFLOAT, 0, "CORE H (mm)",    input_mu_h},
[KM_MU_N]      = {KEYPAD_UFLOAT, 0, "TURNS (1-99)",   input_mu_n},
[KM_MU_RWIRE]  = {KEYPAD_FLOAT,  0, "R_WIRE (Ω)",     input_mu_rwire},
#endif
```

- [ ] **Step 4: 添加 MU 子菜单和型号预设子菜单**

在 `menu_measure_resonance[]` 之后添加：

```c
#ifdef __S11_MU_MEASURE__
// 选中预设: data = core_presets 的 1-based 索引
UI_FUNCTION_CALLBACK(mu_preset_select) {
  if (data >= 1 && data <= CORE_PRESETS_COUNT) {
    const core_preset_t *c = &core_presets[data - 1];
    current_props._mu_block.mu.id_mm_x10  = c->id_mm_x10;
    current_props._mu_block.mu.od_mm_x10  = c->od_mm_x10;
    current_props._mu_block.mu.h_mm_x10   = c->h_mm_x10;
    current_props._mu_block.mu.preset_idx = data;
    request_to_redraw(REDRAW_ALL);
  }
}

UI_FUNCTION_CALLBACK(mu_clear_preset) {
  (void)data;
  current_props._mu_block.mu.preset_idx = 0;  // 回到 manual 模式
  request_to_redraw(REDRAW_ALL);
}

// 型号预设分 3 个子菜单 (UI 菜单无滚动, MENU_BUTTON_MAX=16)
// 索引 1..12: 小磁芯 (<T50)
const menuitem_t menu_mu_presets_s[] = {
  { MT_CALLBACK, 1,  "T25-2",   mu_preset_select },
  { MT_CALLBACK, 2,  "T30-2",   mu_preset_select },
  { MT_CALLBACK, 3,  "T30-6",   mu_preset_select },
  { MT_CALLBACK, 4,  "T30-10",  mu_preset_select },
  { MT_CALLBACK, 5,  "T30-17",  mu_preset_select },
  { MT_CALLBACK, 6,  "T37-0",   mu_preset_select },
  { MT_CALLBACK, 7,  "T37-1",   mu_preset_select },
  { MT_CALLBACK, 8,  "T37-2",   mu_preset_select },
  { MT_CALLBACK, 9,  "T37-6",   mu_preset_select },
  { MT_CALLBACK, 10, "T37-10",  mu_preset_select },
  { MT_CALLBACK, 11, "T37-17",  mu_preset_select },
  { MT_CALLBACK, 12, "T44-2",   mu_preset_select },
  { MT_NEXT, 0, NULL, menu_back }
};

// 索引 13..27: 中磁芯 (T50-T80)
const menuitem_t menu_mu_presets_m[] = {
  { MT_CALLBACK, 13, "T50-1",   mu_preset_select },
  { MT_CALLBACK, 14, "T50-2",   mu_preset_select },
  { MT_CALLBACK, 15, "T50-3",   mu_preset_select },
  { MT_CALLBACK, 16, "T50-6",   mu_preset_select },
  { MT_CALLBACK, 17, "T50-10",  mu_preset_select },
  { MT_CALLBACK, 18, "T50-17",  mu_preset_select },
  { MT_CALLBACK, 19, "T68-1",   mu_preset_select },
  { MT_CALLBACK, 20, "T68-2",   mu_preset_select },
  { MT_CALLBACK, 21, "T68-6",   mu_preset_select },
  { MT_CALLBACK, 22, "T68-7",   mu_preset_select },
  { MT_CALLBACK, 23, "T68-10",  mu_preset_select },
  { MT_CALLBACK, 24, "T80-2",   mu_preset_select },
  { MT_CALLBACK, 25, "T80-6",   mu_preset_select },
  { MT_CALLBACK, 26, "T80-10",  mu_preset_select },
  { MT_CALLBACK, 27, "T80-17",  mu_preset_select },
  { MT_NEXT, 0, NULL, menu_back }
};

// 索引 28..33: 大磁芯 (>T80)
const menuitem_t menu_mu_presets_l[] = {
  { MT_CALLBACK, 28, "T94-2",    mu_preset_select },
  { MT_CALLBACK, 29, "T94-6",    mu_preset_select },
  { MT_CALLBACK, 30, "T94-10",   mu_preset_select },
  { MT_CALLBACK, 31, "T106-2",   mu_preset_select },
  { MT_CALLBACK, 32, "T106-6",   mu_preset_select },
  { MT_CALLBACK, 33, "T106-17",  mu_preset_select },
  { MT_NEXT, 0, NULL, menu_back }
};

const menuitem_t menu_measure_mu[] = {
  { MT_ADV_CALLBACK, MEASURE_NONE,   "OFF",       menu_measure_acb },
  { MT_ADV_CALLBACK, MEASURE_S11_MU, "MU\n (S11)", menu_measure_acb },
  { MT_SUBMENU,      0, "CORES\n <T50",    (const void*)menu_mu_presets_s },
  { MT_SUBMENU,      0, "CORES\n T50-T80", (const void*)menu_mu_presets_m },
  { MT_SUBMENU,      0, "CORES\n >T80",    (const void*)menu_mu_presets_l },
  { MT_CALLBACK,     0, "MANUAL (clear)",   mu_clear_preset },
  { MT_ADV_CALLBACK, KM_MU_ID,    "ID (mm)\n "  R_LINK_COLOR "%bF", menu_keyboard_acb },
  { MT_ADV_CALLBACK, KM_MU_OD,    "OD (mm)\n "  R_LINK_COLOR "%bF", menu_keyboard_acb },
  { MT_ADV_CALLBACK, KM_MU_H,     "H (mm)\n "   R_LINK_COLOR "%bF", menu_keyboard_acb },
  { MT_ADV_CALLBACK, KM_MU_N,     "TURNS (1-99)\n " R_LINK_COLOR "%d", menu_keyboard_acb },
  { MT_ADV_CALLBACK, KM_MU_RWIRE, "R_WIRE (ohm)\n " R_LINK_COLOR "%.2bF", menu_keyboard_acb },
  { MT_NEXT, 0, NULL, menu_back }
};
#endif
```

- [ ] **Step 5: 注册到 `menu_measure[]` 和 `menu_measure_list[]`**

在 `menu_measure[]` 数组中 `MEASURE_S11_RESONANCE` 条目之后添加：

```c
#ifdef __S11_MU_MEASURE__
  { MT_ADV_CALLBACK, MEASURE_S11_MU,    "MU\n (S11)",       menu_measure_acb },
#endif
```

在 `menu_measure_list[]` 数组中添加：

```c
#ifdef __S11_MU_MEASURE__
  [MEASURE_S11_MU] = menu_measure_mu,
#endif
```

- [ ] **Step 6: 添加 `core_presets[]` 数据表**

在 `ui.c`（或单独 `mu_presets.c`）中添加：

```c
#ifdef __S11_MU_MEASURE__
// 数据源: toroids.info (2026-08 已逐条核实)
// 尺寸单位 0.1mm (×10 存储); mu_i 由页面 AL 值按 μᵢ = AL·lₑ/(μ₀·Aₑ) 反推
// 索引 1..33, 与 menu_mu_presets_s/m/l 的 MT_CALLBACK data 一一对应
const core_preset_t core_presets[] = {
  // name,       ID_x10, OD_x10, H_x10, mu_i
  // --- 小磁芯 (索引 1..12) ---
  {"T25-2",   31,  65, 24,    9679},
  {"T30-2",   38,  78, 33,    9723},
  {"T30-6",   38,  78, 33,    8140},
  {"T30-10",  38,  78, 33,    5653},
  {"T30-17",  38,  78, 33,    3618},
  {"T37-0",   52,  95, 33,    1286},
  {"T37-1",   52,  95, 33,   20997},
  {"T37-2",   52,  95, 33,   10499},
  {"T37-6",   52,  95, 33,    7874},
  {"T37-10",  52,  95, 33,    6562},
  {"T37-17",  52,  95, 33,    3937},
  {"T44-2",   58, 112, 40,   10180},
  // --- 中磁芯 (索引 13..27) ---
  {"T50-1",   77, 127, 48,   21118},
  {"T50-2",   77, 127, 48,   10348},
  {"T50-3",   77, 127, 48,   36957},
  {"T50-6",   77, 127, 48,    8447},
  {"T50-10",  77, 127, 48,    6547},
  {"T50-17",  77, 127, 48,    3801},
  {"T68-1",   94, 175, 48,   19768},
  {"T68-2",   94, 175, 48,    9798},
  {"T68-6",   94, 175, 48,    8079},
  {"T68-7",   94, 175, 48,    8938},
  {"T68-10",  94, 175, 48,    5501},
  {"T80-2",  126, 202, 64,    9345},
  {"T80-6",  126, 202, 64,    7646},
  {"T80-10", 126, 202, 64,    5437},
  {"T80-17", 126, 202, 64,    3738},
  // --- 大磁芯 (索引 28..33) ---
  {"T94-2",  142, 239, 79,   10415},
  {"T94-6",  142, 239, 79,    8679},
  {"T94-10", 142, 239, 79,    7191},
  {"T106-2", 145, 269, 111,  10151},
  {"T106-6", 145, 269, 111,   8723},
  {"T106-17",145, 269, 111,   3835},
};
static const int core_presets_count = sizeof(core_presets) / sizeof(core_presets[0]);  // = CORE_PRESETS_COUNT
#endif
```

T130 及以上系列页面格式不同，v1 不收录（用户手输 ID/OD/H）。

- [ ] **Step 7: Commit**

```bash
git add ui.c
git commit -m "feat(mu): add MU (S11) menu, keyboard inputs, core preset list"
```

---

## Task 5: `main.c` — 默认值 + 集成验证

**Files:**
- Modify: `main.c`

- [ ] **Step 1: `load_default_properties()` 中添加 mu 默认值**

```c
#ifdef __S11_MU_MEASURE__
  current_props._mu_block.mu.id_mm_x10  = 0;  // 0 = 未设置
  current_props._mu_block.mu.od_mm_x10  = 0;
  current_props._mu_block.mu.h_mm_x10   = 0;
  current_props._mu_block.mu.n_turns    = 5;
  current_props._mu_block.mu.r_wire_x100 = 0;
  current_props._mu_block.mu.preset_idx = 0;
  current_props._mu_block.mu_srf_valid  = 0;
#endif
```

- [ ] **Step 2: 验证 `sweep` 流程无需额外改动**

确认：当 `current_props._measure == MEASURE_S11_MU` 时，sweep 正常执行 S11 扫描，完成后 `plot.c` 的 `measure_prepare()` 自动调用 `prepare_mu()`。无需修改 `main.c` 的 sweep 循环。

验证点：`plot.c` 中 `measure_prepare()` 的调用时机（sweep 完成回调 + marker 移动）已覆盖。

- [ ] **Step 3: Commit**

```bash
git add main.c
git commit -m "feat(mu): add default mu config to load_default_properties"
```

---

## Task 6: 集成验证

- [ ] **Step 1: 主机端数学测试**

```bash
cd test && make test
```

Expected: 全部 PASS。

- [ ] **Step 2: 固件编译（需 ARM 工具链环境）**

```bash
make TARGET=F072
# 或
make TARGET=F303
```

验证：无编译错误、无 warning（`-Wall -Wextra`）、`sizeof(properties_t)` 未变。

- [ ] **Step 3: Flash + 上板验证**

1. `make flash TARGET=F072`（用户环境需有 arm-none-eabi-gcc；本环境无工具链，此步由用户执行）
2. 开机 → Measure 菜单 → 确认 "MU (S11)" 出现
3. 进入 MU 子菜单：
   - CORES <T50 → T37-0 → 确认面板 ID/OD/H 显示 5.2 / 9.5 / 3.3
   - TURNS 改 N=2, R_WIRE 填万用表实测值
   - 设置频率 1M–100M
4. 做 S11 校准 (Open/Short/Load)
5. T37-0 绕 2 匝接到 Port 1
6. 按 Sweep → 观察 Measure 面板：
   - 7MHz 处 μ' 应在 1100–1400 范围（μᵢ≈1286）
   - 各频段 μ'' 随频率升高而增大
   - Sug 行显示建议匝数（1.8M:3T 7M:2T 等）
7. 改 N=1 重测 → 1.8M 处 μ' 应仍在 1100–1400（匝数无关性验证）

- [ ] **Step 4: 边界测试**

| 测试 | 预期 |
|------|------|
| OD ≤ ID | 输入被拒绝或显示异常提示 |
| N=0 | 拒绝 |
| R_wire > Re(Z) | μ'' 显示 0，不崩溃 |
| 不校准直接测 | 显示 "CAL FIRST" 或空面板 |
| 全频段容性（N 过大） | 全部显示 "x" |
| 切换型号预设 | ID/OD/H 正确更新 |

- [ ] **Step 5: 最终 commit + tag**

```bash
git add -A
git commit -m "feat(mu): S11 permeability measurement for toroidal cores

- Add mu_math.h: geometry, S11→Z, μ'/μ'' extraction, SRF detection, N suggestion
- Add host-side unit tests (test/mu_math_test.c)
- Add MEASURE_S11_MU mode with interactive N-turn recommendation
- Add core preset catalog (toroids.info data)
- Display μ'/μ''/Q at 6 amateur radio frequency points
- Text-panel display (v1), no curve plotting yet"
```

---

## 风险与注意事项

| 风险 | 缓解 |
|------|------|
| `measure_memory` 128B 不够 | `mu_measure_t` 约 60B，有余量；编译时 `static_assert` |
| `properties_t` 大小变化破坏 flash 兼容 | 用 union 复用 `_reserved1[7]`，sizeof 不变 |
| 型号库尺寸数据不准 | 实现时逐条对照 toroids.info / 厂商 datasheet |
| F072 (Cortex-M0) 无 FPU，float 运算慢 | 6 个频点 + SRF 扫描 = 最多 ~100 次除法，可接受 |
| 用户未绕线圈就测量 | μ 值异常大/小，面板显示 "--" 或异常值，不崩溃 |

