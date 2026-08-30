// mu_math.h — 环形磁芯磁导率计算（纯数学，可主机编译）
#ifndef MU_MATH_H
#define MU_MATH_H

#include <math.h>
#include <stdint.h>

#ifndef MU_PI
#define MU_PI 3.14159265358979323846f
#endif
#define MU_MU0 (4.0f * MU_PI * 1e-7f) // H/m

// 业余无线电固定显示频率 (Hz)
#define MU_HAM_BANDS 6
static const float mu_ham_freqs[MU_HAM_BANDS] = {
  1.8e6f, 7.0e6f, 14.0e6f, 28.0e6f, 50.0e6f, 144.0e6f
};
static const char *mu_ham_names[MU_HAM_BANDS] = {
  "1.8M", "7.0M", "14M", "28M", "50M", "144M"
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
// gamma: 复数 S11 (已校准), z0: 参考阻抗
static inline void mu_s11_to_z(float g_re, float g_im, float z0,
                                float *z_re, float *z_im) {
  // Z = Z0*(1+G)/(1-G), 复数除法
  float num_re = 1.0f + g_re;
  float num_im = g_im;
  float den_re = 1.0f - g_re;
  float den_im = -g_im;
  float den_mag2 = den_re * den_re + den_im * den_im;
  if (den_mag2 < 1e-12f) { // |Γ|→1 (开路)
    *z_re = 1e9f;
    *z_im = 1e9f;
    return;
  }
  *z_re = z0 * (num_re * den_re + num_im * den_im) / den_mag2;
  *z_im = z0 * (num_im * den_re - num_re * den_im) / den_mag2;
}

// --- 从 Z 提取 μ' 和 μ'' ---
// 串联 RL 模型: Z = (R_wire+R_core) + jωL
// μ'  = L·l_e/(μ₀·N²·A_e),  μ'' = R_core·l_e/(ω·μ₀·N²·A_e)
// 输出负值表示容性区（无效）
static inline void mu_from_z(float f, float z_re, float z_im,
                              float r_wire, int n,
                              float ae_m2, float le_m,
                              float *mu_p, float *mu_dp) {
  float w = 2.0f * MU_PI * f;
  float l_val = z_im / w;        // 电感 (H)
  float r_core = z_re - r_wire;  // 磁芯损耗电阻
  if (l_val <= 0.0f) {           // 容性区 (超过 SRF)
    *mu_p = -1.0f;
    *mu_dp = -1.0f;
    return;
  }
  if (r_core < 0.0f) r_core = 0.0f; // R_wire 偏大时钳位
  float n2 = (float)(n * n);
  float denom = MU_MU0 * n2 * ae_m2;
  *mu_p  = l_val * le_m / denom;
  *mu_dp = r_core * le_m / (w * denom);
}

// --- SRF 检测：找 Im(Z) 从正变负的过零点 ---
// 返回 SRF (Hz)，未找到返回 0
static inline float mu_detect_srf(const float z_re[], const float z_im[],
                                   const float freqs[], int n_pts) {
  (void)z_re;
  for (int i = 0; i < n_pts - 1; i++) {
    if (z_im[i] > 0.0f && z_im[i + 1] < 0.0f) {
      float t = z_im[i] / (z_im[i] - z_im[i + 1]);
      return freqs[i] + t * (freqs[i + 1] - freqs[i]);
    }
  }
  return 0.0f;
}

// --- 推荐匝数 ---
// 目标：在 f_target 处 |Z| ≈ z_target（传 PORT_Z，默认 50Ω —— S11 在 Z0 附近精度最高）
// mu_est: 估计的 μ'（实测优先，其次型号库 μᵢ）；mu_est<=0 表示无估计 → 返回 0
static inline int mu_suggest_turns(float f_target, float mu_est,
                                    float ae_m2, float le_m,
                                    float z_target) {
  if (mu_est <= 0.0f || ae_m2 <= 0.0f || le_m <= 0.0f || z_target <= 0.0f)
    return 0;
  float n2 = z_target * le_m / (2.0f * MU_PI * f_target * MU_MU0 * mu_est * ae_m2);
  if (n2 <= 0.0f) return 0;
  int n = (int)(sqrtf(n2) + 0.5f); // round
  if (n < 1) n = 1;
  if (n > 99) n = 99;
  return n;
}

#endif // MU_MATH_H
