# 磁导率 (μ'/μ'') 测量功能设计

日期: 2026-08-30
状态: v1 设计（待用户 review）

## 1. 目标

在 NanoVNA-H 固件中新增**环形磁芯复数磁导率**测量功能。用户在磁芯上绕 N 匝线圈，通过 S11 单端口反射测量，交互式选择最优匝数，得到 μ'(f) 和 μ''(f) 在业余无线电频段的值。

## 2. 范围

### v1 做
- **磁芯形状**：仅环形（toroid，矩形截面）
- **测量方式**：S11 单端口反射（Port 1）
- **几何参数**：手动输入 ID/OD/H (mm) **或** 从内置型号库选择（数据源 toroids.info）
- **匝数**：交互式，固件根据实测 L 反推 μ̂ 并提示最优 N，用户确认后测量
- **导线电阻**：用户用万用表测直流电阻后手动输入 (Ω)
- **显示**：文本面板（复用 Measure 文本区），固定显示 6 个业余无线电频率点
- **参考阻抗**：使用当前 `PORT_Z`（默认 50Ω，用户可在 Config 中改）

### v2 延后
- 棒型/方型/E 型磁芯（退磁因子）
- 空气基准法（免几何输入，自动标定 Aₑ/lₑ）
- 多匝数数据自动拼接成连续 μ 曲线
- CSV/文件导出
- S21 双端口传输法
- μ'/μ'' 曲线绘图

## 3. 物理模型

### 3.1 等效电路

环形磁芯 + N 匝单层线圈，在自谐振频率（SRF）以下等效为串联 RL：

```
Z(f) = R_wire + R_core(f) + j·ω·L(f)
```

忽略并联寄生电容（SRF 以上数据标记无效）。

### 3.2 几何计算（矩形截面环型）

```
Aₑ = (OD − ID)/2 × H × 10⁻⁶     [m²]    (输入 mm)
lₑ = π × (ID + OD)/2 × 10⁻³      [m]     (输入 mm)
```

验证（toroids.info 实测数据）：T37-0 (ID=5.21, OD=9.53, H=3.25mm)
→ Aₑ = 7.02mm², lₑ = 23.16mm
toroids.info 给出 AL = 0.49µH/N²，反推 μᵢ = AL·lₑ/(μ₀·Aₑ) ≈ 1286（与材料标称一致）。

### 3.3 S11 → 磁导率

```
Γ = S11 (已校准复数)
Z = PORT_Z × (1 + Γ) / (1 − Γ)        ← 复用现有 resistance()/reactance()
L(f)      = Im(Z) / ω
R_core(f) = Re(Z) − R_wire             (钳位 ≥ 0)

μ'(f)  = L(f) × lₑ / (μ₀ × N² × Aₑ)
μ''(f) = R_core(f) × lₑ / (ω × μ₀ × N² × Aₑ)
tan δ  = μ'' / μ'
Q      = μ' / μ''
```

其中 μ₀ = 4π × 10⁻⁷ H/m，ω = 2πf。

**设计理由（为什么需要匝数推荐）**：
S11 测量在 |Z| ≈ PORT_Z 附近精度最高。线圈阻抗 Z ≈ jωL 随频率线性增长，
一个固定 N 无法让全频段 |Z| 都落在 10–500Ω 窗口内。因此固件根据实测 L
推荐每个子频段的最优 N，用户换抽头/重绕后分段测量。

### 3.4 有效性判据

| 条件 | 处理 |
|------|------|
| Im(Z) ≤ 0（容性） | 该频点无效（已过 SRF） |
| \|Z\| < 0.4·Z₀ 或 \|Z\| > 4·Z₀ | 标记"低置信"，数值后加"*" |
| S11 ≈ +1（开路，\|1−Γ\|→0） | 该点跳过，显示 "--" |
| R_core < 0 | μ'' 钳位为 0，提示 "Rw too large" |
| OD ≤ ID 或 H ≤ 0 | 输入拒绝 |
| N < 1 或 N > 99 | 输入拒绝 |

> 注：纯电抗负载的 |Γ| 恒 ≈ 1（与 X 值无关），不能用 |Γ| 判断置信度。
> 判据改用 |Z| 相对 Z₀ 的距离 —— 与"S11 在 50Ω 附近精度最高"一致。

### 3.5 自谐振频率 (SRF) 检测

扫描 Im(Z) 从正变负的过零点（线性插值），该频率以上数据标记无效。

## 4. 交互流程

### 4.1 入口

Measure 菜单新增 `MU\n (S11)` 条目（位于 RESONANCE 之后），选中后进入 `menu_measure_mu` 子菜单。

### 4.2 参数设置（MU 子菜单项）

```
MU (S11)            ← 模式开关
CORE PRESET         ← 型号库（~50条），选中后自动填 ID/OD/H/μᵢ
ID (mm)             ← 手动输入
OD (mm)             ← 手动输入
H  (mm)             ← 手动输入
N TURNS             ← 1..99
R_WIRE (Ω)          ← 万用表测得
[显示: Aₑ=xx.xmm²  lₑ=xx.xmm  (自动计算)]
```

- Catalog / Manual 可混用：先选型号，再微调尺寸
- 参数存入 `properties_t`（随现有 config 持久化到 flash）
- 频率范围复用现有 f_start/f_stop 设置

### 4.3 业余频段快捷按钮

| 按钮 | 频率 |
|------|------|
| 160m | 1.8 MHz |
| 40m  | 7.0 MHz |
| 20m  | 14.0 MHz |
| 10m  | 28.0 MHz |
| 6m   | 50.0 MHz |
| 2m   | 144 MHz |

点击后设置 marker 到该频率，文本面板突出显示该点数据。

### 4.4 匝数推荐（核心交互）

**流程**：
1. 用户设 N（默认 5）、频段
2. 执行 sweep（正常 S11 扫描）
3. 固件在 f_center = √(f_start × f_stop) 处取 L → 反推 μ̂
4. 对每个业余频段 f_i 计算最优匝数：
   ```
   N_opt(i) = round(√( PORT_Z × lₑ / (2π × f_i × μ₀ × μ̂ × Aₑ) ))
   ```
   （目标：|Z| ≈ PORT_Z 即 50Ω）
5. 显示建议 + 当前 N 在各频段的 |Z| 估计

**显示示例**：
```
N=5  |Z|@7M=318Ω  @28M=1.27kΩ
Sug: 7M→3T(114Ω) 28M→2T(80Ω)
```

**μ̂ 来源优先级**：
1. 最近一次 sweep 的实测值（各有效频段 μ' 的几何平均，最准）
2. 型号库 μᵢ（选中预设后自动可用，用于首次预估）
3. 均无 → 不显示 N-sug 行

**宽频段**：f_stop/f_start > 5 时提示分段，列出各段建议 N。

### 4.5 测量执行

1. 固件检查 `cal_status`，未校准 → 提示 "Please calibrate first"
2. 用户接好 N 匝线圈到 Port 1
3. 标准 S11 sweep（复用现有流程）
4. `prepare_mu()` 被 `MEASURE_UPD_SWEEP` 触发 → 逐点计算
5. `draw_mu()` 刷新文本面板

### 4.6 结果显示

主图区：正常显示 S11 曲线（不变）。

Measure 文本面板（`cell_printf`，约 7 行）：
```
MU N=1 Rw=0.15Ω T37-0
Ae=7.0 le=23.2 SRF=85.3M
─────────────────────────
@1.8M μ'=1298 μ''=0.9
@7.0M μ'=1246 μ''=1.8
@14M  μ'=1175 μ''=3.5
@28M  μ'=1010 μ''=8.2
@50M  μ'= 745 μ''=20.1
@144M μ'=  --        (out)
─────────────────────────
N-sug: 7M→2T 14M→2T
```

- 数值后 `*` = 低置信（|Z| 超出 [0.4, 4]×Z₀ 窗口），`x` = 已过 SRF

- 频率超出 sweep 范围 → "out"

## 5. 内置型号库

### 数据来源

toroids.info（2026-08 已逐条核实）。μᵢ 由页面 AL 值按 μᵢ = AL·lₑ/(μ₀·N²·Aₑ) 反推。
T130 及以上系列页面格式不同，v1 不收录（用户手输）。

### 数据结构

```c
typedef struct {
    const char *name;       // "T37-0"
    uint16_t id_mm_x10;     // 内径 ×10 (0.1mm 精度)
    uint16_t od_mm_x10;     // 外径 ×10
    uint16_t h_mm_x10;      // 高度 ×10
    uint16_t mu_i;          // 初始磁导率 (≤65535)
} core_preset_t;
```

### 收录清单（33 条，OD/ID/H 单位 0.1mm）

按尺寸拆成 3 个子菜单（UI 菜单无滚动，MENU_BUTTON_MAX=16）：

**CORES <T50（12）**：T25-2(9679)、T30-2(9723)/6(8140)/10(5653)/17(3618)、
T37-0(1286)/1(20997)/2(10499)/6(7874)/10(6562)/17(3937)、T44-2(10180)

**CORES T50–T80（15）**：T50-1(21118)/2(10348)/3(36957)/6(8447)/10(6547)/17(3801)、
T68-1(19768)/2(9798)/6(8079)/7(8938)/10(5501)、T80-2(9345)/6(7646)/10(5437)/17(3738)

**CORES >T80（6）**：T94-2(10415)/6(8679)/10(7191)、T106-2(10151)/6(8723)/17(3835)

### 交互

- 选中预设 → 自动填 ID/OD/H 并记录 `preset_idx`（用于 μ̂ 回退与显示名）
- 手动改 ID/OD/H → `preset_idx` 清零（manual 模式，显示名 "manual"）
- MAIN MU 菜单提供 `MANUAL (clear)` 清除预设

## 6. 代码架构

### 集成方式

遵循现有 measure 模块模式：`measure.c` 被 `#include` 进 `plot.c`，通过 `measure[]` 分发表注册。

### 文件改动

| 文件 | 改动 |
|------|------|
| `nanovna.h` | `#define __S11_MU_MEASURE__`；enum 加 `MEASURE_S11_MU`；`mu_config_t` 结构体；`properties_t` 加 `_mu` 字段 |
| `measure.c` | `mu_measure_t` 状态结构；`prepare_mu()`；`draw_mu()`；`mu_calculate()`；`mu_detect_srf()`；`mu_suggest_turns()` |
| `plot.c` | `measure[]` 表加一行 `[MEASURE_S11_MU]` |
| `ui.c` | （已列）另含型号常量表 `core_presets[]`（33 条，3 个子菜单） |
| `ui.c` | `menu_measure[]` 加 "MU\n (S11)"；`menu_measure_mu[]` 子菜单（CORE PRESET / ID / OD / H / N / R_WIRE）；`menu_measure_list[]` 注册 |
| `main.c` | 无额外改动（sweep 完成后 plot.c 自动调 `measure_prepare`） |

### 核心数据流

```
sweep 完成 → measure_prepare(MEASURE_UPD_SWEEP)
  → prepare_mu(type, MEASURE_UPD_SWEEP)
    → 对 6 个 ham band 频率点:
        1. measure_get_value(0, f_ham, data)  // 插值取 S11
        2. R = resistance(i, data); X = reactance(i, data)
        3. L = X/ω; R_core = R - r_wire
        4. mu_prime = L*le/(MU0*N*N*ae)
        5. mu_double = R_core*le/(ω*MU0*N*N*ae)
    → 检测 SRF
    → 计算 N 建议
  → invalidate_rect(STR_MEASURE_X, STR_MEASURE_Y, ...)

重绘时:
  cell_draw_measure() → draw_mu(x0, y0) → cell_printf(...)
```

### 关键复用

- `resistance(i, v)` / `reactance(i, v)` — 已在 plot.c 中，S11→R/X 转换
- `measure_get_value(ch, f, data)` — 频率插值
- `measure_search_value()` / `search_peak_value()` — 搜索/峰值
- `cell_printf()` — 文本绘制
- `PORT_Z` — 当前端口参考阻抗（非硬编码 50）

### 配置持久化

`mu_config_t` (~16 bytes) 加入 `properties_t._reserved1` 区域（现有 28 字节 reserved 足够），随 config 存/读 flash。

### 内存估算

| 项 | 大小 |
|----|------|
| `mu_measure_t` (measure_memory 内) | ~48 B |
| `mu_config_t` (properties_t 内) | 16 B |
| `core_presets[]` (ROM) | 33 条 ≈ 0.8 KB |
| 栈临时变量 | ~32 B |

STM32F072 (16KB RAM) / F303 (64KB RAM) 均可容纳。

## 7. 错误处理

| 场景 | 处理 |
|------|------|
| OD ≤ ID 或 H ≤ 0 | 输入拒绝，显示 "OD>ID H>0" |
| N = 0 或 N > 99 | 拒绝 |
| R_wire < 0 | 钳位 0 |
| 未校准 | 面板显示 "CAL FIRST" |
| 全频段 Im(Z) < 0 | "CAPACITIVE - reduce N" |
| SRF 在频段内 | SRF 以上显示 "x" |
| μ 计算溢出/NaN | 显示 "--" |
| S11 ≈ +1（分母 |1−Γ|→0） | 该点显示 "--" |

## 8. 测试策略

1. **公式验证（主机单测）**：T37-0 几何 (9.53/5.21/3.25mm) + 合成理想 S11
   （μᵢ=1286, N=2, 7MHz → X≈86.4Ω, |Γ|≈0.27），反算 μ' 误差 <5%
2. **边界**：N=1, N=99; f=50kHz / f=150MHz; R_wire=0; R_wire 过大
3. **SRF 检测**：构造 Im(Z) 过零数据，验证定位精度
4. **N 推荐**：T37-0/μ̂=1286/7MHz/目标 50Ω → 建议 N=2
5. **UI 边界**：OD≤ID 拒绝、N=0 拒绝、负值拒绝
6. **型号库**：全部 33 条已对照 toroids.info 核实（见第 5 节）
7. **端到端（上板）**：T37-0 绕 2 匝，100kHz–100MHz，7MHz 处 μ'∈[1100,1400]

## 9. 排除项（v1 不做）

- 棒型/方型/E 型磁芯
- 空气基准自动标定
- 多匝数自动拼接
- CSV/文件导出
- S21 传输法
- μ 曲线绘图
