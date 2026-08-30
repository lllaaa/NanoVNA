# μ′/μ″ 磁导率测量功能设计

## 概述

在 NanoVNA-H 固件中新增磁导率测量功能。用户将线圈绕在环形磁芯上，通过 S11 单端口反射测量，交互式地选择最优匝数，最终得到 μ′(f) 和 μ″(f)。

## 约束与范围

### v1 范围
- **磁芯形状**：仅环形（toroid）
- **测量端口**：S11 单端口
- **几何参数**：用户手动输入 ID/OD/H，或从内置型号库选择
- **显示**：文本面板（复用现有 Measure 文本区）
- **频段重点**：业余无线电常用频段（1.8/3.5/7/10.1/14/18.1/21/24.9/28/50/144 MHz）

### v2 延后
- 空气基准法（免几何输入，自动标定 Aₑ/lₑ）
- 棒型/方型/E 型磁芯（退磁因子）
- μ′/μ″ 曲线绘图（当前仅文本数值）
- 多匝数数据自动拼接成一条完整曲线
- CSV/文件导出
- S21 双端口传输法

## 物理模型

### 等效电路

环形磁芯 + N 匝单層线圈，低频下等效为串联 RL：

```
Z_total(f) = R_wire + jωL
```

（忽略并联寄生电容；在自谐振频率以上数据无效，需标记）

### 计算公式

```
几何参数（用户输入 mm，固件换算 SI）：
  Aₑ = π/4 × (OD² − ID²) × 1e-6     [m²]
  lₑ = π × (ID + OD) / 2 × 1e-3     [m]

S11 → 阻抗：
  Z = Z₀ × (1 + Γ) / (1 − Γ)，  Z₀ = 50Ω

提取 L 和 R_core：
  L(f)      = Im(Z) / ω
  R_core(f) = Re(Z) − R_wire

磁导率：
  μ′(f)  = L(f) × lₑ / (μ₀ · N² · Aₑ)
  μ″(f)  = R_core(f) × lₑ / (ω · μ₀ · N² · Aₑ)
  tan δ  = μ″ / μ′
  Q      = μ′ / μ″
```

其中 μ₀ = 4π × 10⁻⁷ H/m（固件常数）。

### 有效性判据

| 条件 | 处理 |
|------|------|
| Im(Z) ≤ 0 | 已过 SRF，该点标记无效（容性区） |
| \|Γ\| > 0.95 | 标记"低置信"，结果仅供参考 |
| R_core < 0 | μ″ 钳位为 0，提示 R_wire 可能偏大 |
| N < 1 或 ID ≥ OD | 输入拒绝 |

## 交互流程

### 入口

Measure 菜单新增一项 `MU (S11)`，位于 RESONANCE 之后。

### 参数设置子菜单

```
MU Settings
┌─────────────────────────────────────┐
│ Core:   [Catalog ▼] / [Manual]     │
│                                     │
│  (Catalog 模式)                     │
│   Part#:  T37-43  [▼]              │
│   → Aₑ=95.5mm²  lₑ=42.8mm  μᵢ≈1250│
│                                     │
│  (Manual 模式)                      │
│   ID (mm):  [14.1 ]                │
│   OD (mm):  [22.2 ]                │
│   H  (mm):  [ 8.4 ]                │
│   → Aₑ=73.1mm²  lₑ=57.2mm         │
│                                     │
│ N (turns):    [  5 ]               │
│ R_wire (Ω):   [0.30]               │
│ Freq range:  100k - 30M  [1001pt] │
└─────────────────────────────────────┘
```

- **Catalog 模式**：从内置 toroids.info 子集选择型号，自动填入 Aₑ/lₑ/μᵢ
- **Manual 模式**：输入 ID/OD/H (mm)，固件计算 Aₑ/lₑ
- N：初始匝数，可后续修改（换抽头/重绕后改 N 再测）
- R_wire：万用表测得的线圈直流电阻
- 频率范围：复用现有 sweep 设置，或一键选择业余频段

### 业余频段快捷预设

| 按钮 | 中心频率 | 扫描范围 |
|------|---------|----------|
| 160m | 1.8 MHz | 1.8–2.0 MHz |
| 80m  | 3.5 MHz | 3.2–4.0 MHz |
| 40m  | 7.0 MHz | 7.0–7.3 MHz |
| 30m  | 10.1 MHz | 10.1–10.15 MHz |
| 20m  | 14.0 MHz | 14.0–14.35 MHz |
| 17m  | 18.1 MHz | 18.06–18.16 MHz |
| 15m  | 21.0 MHz | 21.0–21.45 MHz |
| 12m  | 24.9 MHz | 24.89–24.99 MHz |
| 10m  | 28.0 MHz | 28.0–29.7 MHz |
| 6m   | 50.0 MHz | 50–54 MHz |
| 2m   | 144 MHz | 144–148 MHz |

选中后自动设置 f_start/f_stop，用户可微调。

### 匝数推荐逻辑

固件在用户确认参数后、正式 sweep 前，给出匝数建议：

```
输入: f_start, f_stop, Aₑ, lₑ, μ_est (来源见下)
目标: 在 f_center = sqrt(f_start × f_stop) 处 |Z| ≈ 50–200Ω

N_suggested = round( sqrt( Z_target × lₑ / (2π × f_center × μ₀ × μ_est × Aₑ) ) )
  其中 Z_target = 50Ω (理想) 或 100Ω (保守)

约束: 1 ≤ N_suggested ≤ 50
```

**μ_est 来源（优先级）**：
1. 型号库中该材料的 μᵢ
2. 用户手动输入的粗略估计
3. 快扫模式：固件在 f_center 单点测量，从 L 反推 μ_est，再算 N

显示格式：
```
Suggested N for 7–30MHz: 3 turns (est. |Z|@7M=82Ω, @30M=340Ω)
Current N=5: |Z|@30M ≈ 1070Ω — out of range, consider N=3
```

### 测量执行

1. 用户确认 N 和频段
2. 固件提示："请连接 N 匝线圈到 Port 1，确认 1-port 校准已完成"
3. 执行 S11 sweep（复用现有 sweep 流程）
4. 逐点计算 Z → L → R_core → μ′, μ″
5. 检测 SRF（Im(Z) 过零点）
6. 显示结果

### 结果显示（文本面板）

复用现有 Measure 文本区格式：

```
MU-MEASURE  N=5  Rw=0.30Ω
Core: T37-43  Aₑ=95.5mm²  lₑ=42.8mm
─────────────────────────────────
@ 7.000 MHz
  μ′ = 1185.2   μ″ = 8.4
  tanδ = 0.0071  Q = 141
  L = 1.84 mH   R_core = 2.1Ω
─────────────────────────────────
SRF ≈ 18.2 MHz (above: invalid)
N-sug: 7M→5T✓  14M→4T  28M→3T  50M→2T
```

### 多段测量支持

用户可以：
1. 用 N=5 测 1–14 MHz
2. 换到 N=3 抽头，改 N=3，测 14–100 MHz
3. 固件按 N 值分别存储结果，文本区只显示最新一段
4. （v2：自动拼接为完整曲线）

## 内置磁芯型号库

### 数据来源

toroids.info，选取业余无线电常用型号（~30–50 条）。

### 数据结构（ROM 常量表）

```c
typedef struct {
    const char *name;       // "T37-43"
    uint16_t id_mm_x10;     // 内径 ×10 (0.1mm 精度)
    uint16_t od_mm_x10;     // 外径 ×10
    uint16_t h_mm_x10;      // 高度 ×10
    float    ae_mm2;         // 有效截面积 mm²
    float    le_mm;          // 有效磁路长度 mm
    uint16_t mu_i;           // 初始磁导率 (整数近似)
} core_preset_t;
```

单条约 20 字节，50 条 ≈ 1KB flash，完全可行。

### 初始收录（示例）

- TDK: T37-43, T37-61, T50-43, T50-61, T100-43, T160-43
- Ferroxcube: ETD37/29/32, ETD49/39/42, ETD59/47/50
- Fair-Rite: 43/61 系列对应型号
- 常见 μᵢ: 1000, 1250, 2000, 3000, 5000, 8000, 10000, 25000, 650000 (Sendust)

## 代码架构

### 新增/修改文件

| 文件 | 改动 |
|------|------|
| `nanovna.h` | `#define __S11_MU_MEASURE__`；新增 `MEASURE_S11_MU` 枚举；`mu_config_t` 结构体；`core_preset_t` 结构体 + 常量表；config 结构体加 `_mu` 字段 |
| `measure.c` | 新增 `mu_calculate()`、`mu_detect_srf()`、`mu_suggest_turns()`、`mu_display()` |
| `ui.c` | Measure 菜单加 `MU (S11)` 条目；参数设置子菜单（含 catalog 选择 / 手动输入）；业余频段快捷按钮 |
| `main.c` | sweep 完成后判断 measure mode，调用 `mu_calculate()` |

### 核心函数

```c
// measure.c

#ifdef __S11_MU_MEASURE__

// 从 S11 复数算 Z (复用/参考现有 cable measure 中的转换)
static void s11_to_z(float re, float im, float *z_re, float *z_im);

// 主计算：对每个频点算 μ', μ''
void mu_calculate(void);

// 检测自谐振频率（Im(Z) 从正变负的第一个过零点）
static float mu_detect_srf(void);

// 推荐匝数
static int mu_suggest_turns(float f_center, float mu_est);

// 显示结果到 Measure 文本区
static void mu_draw_result(uint16_t xp, uint16_t yp);

// 业余频段快捷设置
static void mu_set_ham_band(uint8_t band_idx);

#endif
```

### 配置持久化

`mu_config_t` 存入现有 config 结构体（flash 保存），重启不丢失。

### 内存估算

- `mu_config_t`: ~24 bytes（RAM）
- 计算用临时变量: ~32 bytes
- 型号常量表: ~1KB ROM
- 不额外分配大数组（逐点计算+显示，不存储整条 μ 曲线）

STM32F072 (16KB RAM) 和 F303 (64KB RAM) 均可容纳。

## 校准依赖

复用现有 1-port S11 校准（Open/Short/Load）。用户需先在 Port 1 完成校准，再连接线圈测量。固件在测量前检查 cal_status，未校准则提示。

## 错误处理与边界

| 场景 | 处理 |
|------|------|
| OD ≤ ID | 输入拒绝，显示 "OD > ID" |
| H ≤ 0 | 输入拒绝 |
| N = 0 或 N > 99 | 输入拒绝 (1–99) |
| R_wire < 0 | 钳位为 0 |
| 未校准就测量 | 提示 "Please calibrate first" |
| 全频段 Im(Z) < 0 | 提示 "Coil is capacitive at all freqs — reduce N or check wiring" |
| SRF 在频段内 | 正常显示，SRF 以上数据标灰/标记无效 |
| 计算溢出 | μ 值限幅显示 "→∞"，提示检查参数 |

## 测试策略

1. **单元测试**：已知磁芯（如 T37-43, μᵢ≈1250）绕 10 匝，验证 μ′ 计算精度 < 5%
2. **边界测试**：N=1, N=99; 极低/极高频率; R_wire=0; R_wire 过大
3. **SRF 检测**：验证在自谐振频率附近正确标记无效数据
4. **UI 测试**：参数输入边界（ID≥OD, N=0, 负值）
5. **型号库验证**：抽查 5 个型号的 Aₑ/lₑ 计算值与 toroids.info 一致
