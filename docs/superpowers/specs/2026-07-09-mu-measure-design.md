# 磁导率 (μ'/μ'') 测量功能设计

## 概述

在 NanoVNA-H 固件中新增环形磁芯复数磁导率测量功能。用户在磁芯上绕 N 匝线圈，通过 S11 单端口反射测量，交互式选择最优匝数，最终得到 μ'(f) 和 μ''(f) 在业余无线电频段的值。

## 范围

### v1 做
- **磁芯形状**：仅环形（toroid）
- **测量方式**：S11 单端口反射（Port 1）
- **几何参数**：内置 toroids.info 型号库（~50 条）+ 手动输入 ID/OD/H (mm)
- **匝数**：交互式，固件根据实测 L 反推 μ̂ 并提示最优 N，用户确认/调整后测量
- **导线电阻**：用户用万用表测直流电阻后手动输入
- **显示**：文本面板（复用 Measure 文本区），固定显示 6 个业余无线电频率点的值
- **频率点**：1.8 / 7 / 14 / 28 / 50 / 144 MHz

### v2 延后
- 棒型/方型/E 型磁芯（退磁因子）
- 空气基准法（免几何输入，自动标定 Aₑ/lₑ）
- 多匝数数据自动拼接成连续 μ 曲线
- CSV/文件导出
- S21 双端口传输法
- μ'/μ'' 曲线绘图

## 物理模型

### 等效电路

环形磁芯 + N 匝单层线圈，在自谐振频率以下等效为串联 RL：

```
Z(f) = R_wire + R_core(f) + j·ω·L(f)
```

忽略并联寄生电容（SRF 以上数据标记无效）。

### 几何计算

```
Aₑ = π/4 × (OD² − ID²) × 10⁻⁶    [m²]   (输入 mm)
lₑ = π × (ID + OD) / 2 × 10⁻³     [m]    (输入 mm)
```

### S11 → 磁导率

```
Γ = S11 (复数, 已校准)
Z = Z₀ × (1 + Γ) / (1 − Γ),   Z₀ = 50 Ω
L(f)      = Im(Z) / ω
R_core(f) = Re(Z) − R_wire     (钳位 ≥ 0)

μ'(f)  = L(f) × lₑ / (μ₀ × N² × Aₑ)
μ''(f) = R_core(f) × lₑ / (ω × μ₀ × N² × Aₑ)
tan δ  = μ'' / μ'
Q      = μ' / μ''
```

其中 μ₀ = 4π × 10⁻⁷ H/m。

### 有效性判据

| 条件 | 处理 |
|------|------|
| Im(Z) ≤ 0 | 该频点标记无效（已过 SRF，容性区） |
| \|Γ\| > 0.95 | 标记"低置信"，数值仅供参考 |
| R_core < 0 | μ'' 钳位为 0，提示 "R_wire too large" |
| OD ≤ ID 或 H ≤ 0 | 输入拒绝 |
| N < 1 或 N > 99 | 输入拒绝 |

### 自谐振频率 (SRF)

扫描 Im(Z) 从正变负的过零点，该频率以上数据标记无效。

## 交互流程

### 入口

Measure 菜单新增 `MU (S11)` 条目，位于 RESONANCE 之后。

### 参数设置子菜单

```
MU Settings
┌─────────────────────────────────────────┐
│ Core:  [Catalog ▼] / [Manual]          │
│                                         │
│  Catalog 模式:                          │
│   Part#:  T37-43    [▼ 选择]           │
│   → ID=14.3  OD=22.2  H=8.4 mm        │
│   → Aₑ=95.5mm²  lₑ=42.8mm  μᵢ≈1250   │
│                                         │
│  Manual 模式:                           │
│   ID (mm):  [14.3]                     │
│   OD (mm):  [22.2]                     │
│   H  (mm):  [ 8.4]                     │
│   → Aₑ=95.5mm²  lₑ=42.8mm             │
│                                         │
│ N turns:    [  5  ]                     │
│ R_wire(Ω):  [0.30 ]                    │
│ F range:   100k - 30M                  │
└─────────────────────────────────────────┘
  [Start]  [Defaults]
```

- **Catalog 模式**：从内置型号表选择，自动填入 ID/OD/H 和 μᵢ
- **Manual 模式**：手动输入 ID/OD/H，μᵢ 由用户估计或快扫反推

### 匝数推荐（核心交互）

**问题**：μ 未知，无法预先计算最优 N。

**解决**：迭代法
1. 用户输入初始 N（默认 5 匝）
2. 固件在 f_center 做单点测量 → 得到 L_measured
3. 反推 μ̂ = L × lₑ / (μ₀ × N² × Aₑ)
4. 计算使 |Z| ≈ 100Ω 的最优匝数：
   `N_opt = round(√(100 × lₑ / (2π × f_center × μ₀ × μ̂ × Aₑ)))`
5. 显示建议：
   ```
   Current: N=5, |Z|@7MHz=318Ω
   Suggest: N=3 for 7MHz band (|Z|≈114Ω)
   Suggest: N=2 for 28MHz band (|Z|≈89Ω)
   ```
6. 用户调整 N（换抽头或重绕），确认后正式测量

**宽频段处理**：如果 f_stop/f_start > 5:1，提示用户分段测量，给出每段建议 N。

### μ 估计来源优先级

1. 内置型号库中的 μᵢ（Catalog 模式自动获得）
2. 用户手动输入的粗略估计（Manual 模式）
3. 快扫单点实测反推（最准，用于确认/修正）

### 测量执行

1. 用户确认 N 和频段
2. 固件提示：确认已完成 S11 校准（open/short/load）
3. 执行标准 S11 sweep
4. 逐点计算 Z → L, R_core → μ', μ''
5. 检测 SRF，标记无效区
6. 显示结果

### 结果显示（文本面板）

主图区：正常显示 S11 曲线（LogMag 等现有格式）

Measure 文本面板：
```
MU   N=5  Rw=0.30Ω  T37-43
Ae=95.5mm²  le=42.8mm  SRF=18.2MHz
──────────────────────────────────
 @1.8M  μ'=1250  μ''=8.2   Q=152
 @7.0M  μ'=1185  μ''=12.1  Q=98
 @14M   μ'= 980  μ''=18.5  Q=53
 @28M   μ'= 620  μ''=35.2  Q=18
 @50M   μ'= 210  μ''=78.3  Q=3
 @144M  μ'=  45  μ''=12.4  Q=4
──────────────────────────────────
N-sug: 7M→5T✓ 14M→3T 28M→2T 50M→1T
```

- 频率在 sweep 范围内 → 显示插值结果
- 超出范围 → 显示 "—"
- 超过 SRF → 显示 "x"（无效）

### 多段测量

用户可换抽头/重绕后修改 N 值再次测量，结果面板更新为当前 N 的数据。固件只记录"当前 N"，不关心物理换线方式。v1 不做多段自动拼接。

### 校准要求

复用现有 1-port S11 校准（Open/Short/Load）。测量前固件检查 `cal_status`，未校准则提示。

## 内置型号库

### 数据来源

toroids.info，选取业余无线电常用型号约 50 条。

### 数据结构

```c
typedef struct {
    const char *name;       // "T37-43"
    uint16_t id_mm_x10;     // 内径 ×10 (0.1mm 精度)
    uint16_t od_mm_x10;     // 外径 ×10
    uint16_t h_mm_x10;      // 高度 ×10
    uint16_t mu_i;           // 初始磁导率（整数近似）
} core_preset_t;

// 约 50 条，每条 ~20 字节 → ~1KB flash
static const core_preset_t core_presets[] = {
    {"T37-43",  143, 222, 84, 1250},
    {"T37-61",  143, 222, 84, 100},
    {"T50-43",  185, 305, 127, 1250},
    // ... 约 50 条
};
```

### 初始收录范围

- TDK: T37-43/61/82, T50-43/61/82, T100-43/61, T160-43
- Ferroxcube: ETD37/29/32, ETD49/39/42, ETD59/47/50
- Fair-Rite: 对应 43/61/77 系列
- 材料覆盖: μᵢ = 100 ~ 650000（Sendust → NiZn → Ferrite → MuMetal）

## 代码架构

### 文件改动

| 文件 | 改动 |
|------|------|
| `nanovna.h` | `#define __S11_MU_MEASURE__`；`MEASURE_S11_MU` 枚举；`mu_config_t`；`core_preset_t` + 常量表；`current_props` 加 `_mu` 字段 |
| `measure.c` | `mu_calculate()`、`mu_detect_srf()`、`mu_suggest_turns()`、`mu_display()` (~200行) |
| `ui.c` | Measure 菜单加 `MU (S11)`；参数设置子菜单；型号选择列表 |
| `main.c` | sweep 完成回调中调用 `mu_calculate()`（mode == MEASURE_S11_MU 时） |

### 核心函数

```c
#ifdef __S11_MU_MEASURE__

// S11 复数 → 阻抗 (复用/参考现有 cable measure 中的转换)
static void mu_s11_to_z(float re, float im, float *z_re, float *z_im);

// 主计算：遍历 sweep 数据，计算每个频点的 μ', μ''
void mu_calculate(void);

// 检测自谐振频率
static float mu_detect_srf(void);

// 推荐匝数
static int mu_suggest_turns(float f_center, float mu_est, float ae, float le);

// 显示结果到 Measure 文本区
static void mu_draw_result(uint16_t xp, uint16_t yp);

// 业余频段快捷设置
static void mu_set_ham_band(uint8_t band_idx);

// 型号库查找
static const core_preset_t *mu_find_core(const char *name);

#endif
```

### 配置结构

```c
typedef struct {
    float  id_mm;        // 内径
    float  od_mm;        // 外径
    float  h_mm;         // 高度
    uint16_t n_turns;    // 匝数
    float  r_wire;       // 导线直流电阻 Ω
    uint16_t preset_idx; // 0 = manual, 1..N = preset index
} mu_config_t;
```

加入 `current_props` 结构体，随现有 config 持久化到 flash。

### 内存估算

- `mu_config_t`: ~24 bytes RAM
- 计算临时变量: ~32 bytes
- 型号常量表: ~1KB ROM
- 不存储完整 μ 曲线（逐点计算+显示）
- STM32F072 (16KB RAM) / F303 (64KB RAM) 均可容纳

## 业余无线电频段（固定显示）

| 频段 | 频率 |
|------|------|
| 160m | 1.8 MHz |
| 40m  | 7.0 MHz |
| 20m  | 14.0 MHz |
| 10m  | 28.0 MHz |
| 6m   | 50.0 MHz |
| 2m   | 144 MHz |

## 错误处理

| 场景 | 处理 |
|------|------|
| OD ≤ ID | 拒绝输入，显示 "OD > ID" |
| H ≤ 0 | 拒绝输入 |
| N = 0 或 N > 99 | 拒绝，范围 1-99 |
| R_wire < 0 | 钳位为 0 |
| 未校准 | 提示 "Please calibrate first" |
| 全频段 Im(Z) < 0 | 提示 "Coil capacitive at all freqs, reduce N" |
| SRF 在频段内 | SRF 以上数据标记无效 |
| μ 计算溢出 | 显示 "∞"，提示检查参数 |
| \|Γ\| > 0.99 | 该点不计算，显示 "--" |

## 测试策略

1. **单元测试**：T37-43 (μᵢ≈1250) 绕 10 匝，验证 μ' 计算精度 < 5%
2. **边界测试**：N=1, N=99; f_min/f_max 极限; R_wire=0; R_wire 过大
3. **SRF 检测**：构造已知 SRF 的数据，验证过零检测
4. **UI 测试**：ID≥OD 拒绝、N=0 拒绝、负值拒绝
5. **型号库验证**：抽查 5 个型号 Aₑ/lₑ 与 toroids.info 一致
6. **端到端**：T37-43 绕 5 匝，100kHz-30MHz 扫描，验证 7MHz 处 μ' 在 1200-1300 范围

## 不做的事（v1 排除）

- 棒型/方型/E 型磁芯
- 空气基准自动标定
- 多匝数数据自动拼接
- CSV/文件导出
- S21 传输法
- μ 曲线绘图（v1 仅文本数值）
