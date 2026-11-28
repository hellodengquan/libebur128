# 直播响度表的窗口历史：改窗口后读数到底代表哪一段声音

本文基于本仓库 `ebur128/ebur128.c`、`ebur128/ebur128.h` 的源码，并结合对源码编译出的探针程序的实测（48 kHz 单声道、1 kHz 正弦、M 模式，稳态读数约 **-9.024 LUFS**；该数值是实测基准，不是解析推导值）。

结论先行：

1. **`ebur128_loudness_window()` 的 `window` 参数只是"读取多长"，从不破坏数据。** 真正会清空音频历史的是 `ebur128_set_max_window()`。
2. **任何一次"实际生效"的 `ebur128_set_max_window()`（无论变大还是变小）都会重新分配并把环形缓冲清零。** 缓冲区里此前的样本全部丢失，无法通过之后再扩大窗口找回。
3. 因此，改窗口后的"有效历史"只从**最近一次实际生效的窗口重初始化**（或 `ebur128_change_parameters()`、`ebur128_init()`）算起，长度 = 自那时起喂入的帧数，上限 = 当前环形缓冲长度。超出这段的部分在窗口里按**数字静音（精确 0）**计入，会以 `10·log10(H/W)` 的比例把读数拉低。
4. 判别"请求超界"和"合法窗口里的无声读数"只能看**返回值 + 输出值**两头：超界返回 `EBUR128_ERROR_INVALID_MODE`（2）且 `out` **不被写入**；合法但窗口内能量精确为 0 时返回 `EBUR128_SUCCESS`（0）且 `out == -HUGE_VAL`。仅仅一个很负的有限值（如 -51、-2111 LUFS）不是错误，而是窗口里"大部分是静音但并非精确 0"。

---

## 1. 计量源码里的数据结构

### 1.1 环形音频缓冲

`ebur128_state_internal`（`ebur128/ebur128.c:185`）里与窗口相关的字段：

| 字段 | 含义 | 位置 |
| --- | --- | --- |
| `double* audio_data` | K 加权滤波后的样本，**环形缓冲** | `ebur128.c:187` |
| `size_t audio_data_frames` | 缓冲能容纳的帧数 | `ebur128.c:189` |
| `size_t audio_data_frame_index` | 写指针（同时也是"窗口右端"） | `ebur128.c:192` |
| `unsigned long frames_in_100ms` | 100 ms 对应帧数，`(samplerate + 5) / 10` | `ebur128.c:200`, `:713` |
| `unsigned long window` | **当前最大窗口**（ms） | `ebur128.c:230` |
| `unsigned long history` | 积分/统计用的历史长度（**与窗口缓冲无关**） | `ebur128.c:231` |
| `needed_frames` | 距下一个 100 ms 闸门块还差多少帧 | `ebur128.c:196` |

### 1.2 缓冲长度与读取长度的两套取整

```c
/* ebur128.c:111 */
static int calculate_interval_frames(size_t* out, unsigned long samplerate,
                                     unsigned long window,
                                     unsigned long frames_in_100ms) {
  errcode = mul_div_1000(&tmp, samplerate, window);   /* floor(sr*window/1000) */
  ...
  if (tmp % frames_in_100ms)                          /* 向上取整到 100 ms 的整数倍 */
    tmp = (tmp + frames_in_100ms) - (tmp % frames_in_100ms);
  *out = (size_t) tmp;
}
```

- **缓冲长度** `audio_data_frames`：把 `floor(sr * max_window / 1000)` 向上取整到 `frames_in_100ms` 的整数倍。见 `ebur128_create_audio_data()`（`ebur128.c:421`），并逐元素清零（`ebur128.c:442-448`）。因为 `frames_in_100ms = (sr + 5) / 10` 是"四舍五入"而非向上取整，缓冲时长通常略大于 `max_window`（如 48 kHz、max=401 ms 时缓冲为 500 ms），但在极低采样率下也可能略小于标称值（如 16 Hz、max=400 ms 时缓冲仅 6 帧 = 375 ms）。真正需要的不变式只有一条：**缓冲帧数 ≥ `floor(sr * max_window / 1000)` = 在 max 窗口下可读取的最大帧数**，所以 `loudness_window` 的防御检查不会误触发。
- **读取长度** `interval_frames`：`floor(sr * window / 1000)`，**不做 100 ms 取整**（`ebur128.c:1653`）。因此读 401 ms 就是 401 ms 的样本，读数在样本级滑动，不会被量化到 100 ms 边界（实测 5 ms 步进时读数连续变化）。

### 1.3 写入与窗口右端

`ebur128_add_frames_impl()`（`ebur128.c:1348`）：

```c
st->d->audio_data_frame_index += frames_to_feed;
if (st->d->audio_data_frame_index == st->d->audio_data_frames) {
  st->d->audio_data_frame_index = 0;      /* 写满回绕 */
}
```

**窗口的右端是写指针，即"最后喂入的那个样本"，不是墙上时钟。** 若上游停流，游标不动，同一 `window` 的读数会一直不变，窗口不会自己滑入静音。

### 1.4 窗口能量的计算

`ebur128_calc_gating_block()`（`ebur128.c:1144`）：

```c
end_frame = st->d->audio_data_frame_index;          /* 右端 = 写指针 */
start_frame = (frames > end_frame)
                ? audio_data_frames - (frames - end_frame)  /* 回绕 */
                : end_frame - frames;
sum = ebur128_energy_for_interval(st, start_frame, frames);
sum /= (double) frames;                             /* 窗口内的均方能量 */
```

再经 `ebur128_energy_to_loudness()`（`ebur128.c:1048`）：

```c
return 10 * (log(energy) / log(10.0)) - 0.691;
```

要点：

- 这是**窗口内均方能量**，**不做** −70 LUFS 绝对门限、也不做 −10 LU 相对门限。窗口里混入静音会按比例稀释，而不是被"门限掉"。
- 若能量 `<= 0.0`，`ebur128_loudness_window()` 直接返回 `-HUGE_VAL`（`ebur128.c:1663-1666`）。
- 若 `interval_frames == 0`（如 `window == 0`，或采样率低到 `floor(sr*window/1000)==0`），则会执行 `0.0 / 0` 得到 NaN；而 `NaN <= 0.0` 为假，于是返回 `EBUR128_SUCCESS` 和 **NaN**。这是"成功返回但无意义值"的退化情况。

---

## 2. 改窗口 API 的真实语义

### 2.1 `ebur128_set_max_window()`（`ebur128.c:1290`）

```c
if ((st->mode & EBUR128_MODE_S) == EBUR128_MODE_S && window < 3000) {
  window = 3000;                               /* S/LRA 模式下限 3000 ms */
} else if ((st->mode & EBUR128_MODE_M) == EBUR128_MODE_M && window < 400) {
  window = 400;                                /* 其余（M/I 等）下限 400 ms */
}
if (window == st->d->window) {
  return EBUR128_ERROR_NO_CHANGE;              /* 4：不动缓冲 */
}
errcode = ebur128_reinitialize_audio_data(st, window);  /* 0：清空并重建 */
```

`ebur128_reinitialize_audio_data()`（`ebur128.c:489`）的实现顺序很关键：

```c
errcode = ebur128_create_audio_data(&audio_data, ...);      /* 先分配并清零新缓冲 */
errcode = ebur128_create_energy_cache(...);
st->d->window = window;
free(st->d->audio_data);                                    /* 再释放旧缓冲 */
free(st->d->block_energy_cache);
st->d->audio_data = audio_data;                             /* 换上全新零填充缓冲 */
...
st->d->needed_frames = st->d->frames_in_100ms * 4;          /* 重新等 400 ms */
st->d->audio_data_frame_index = 0;                          /* 写指针归零 */
st->d->short_term_frame_counter = 0;                        /* LRA 短时计数清零 */
```

因此：

- 返回 `0`（SUCCESS）⇒ **缓冲已被替换为全零，任何窗口读数立刻为 `-HUGE_VAL`**，直到重新喂入音频。
- 返回 `4`（NO_CHANGE）⇒ 值没有变化（包括"夹紧后恰好等于当前值"），**缓冲保留**。
- 返回 `1`（NOMEM）⇒ 新缓冲分配失败，**旧缓冲和旧 `window` 都被保留**（实测：失败的扩窗之后 `w=400` 仍返回 -9.024，`w=401` 仍报错）。
- 注意下限夹紧会制造陷阱：当前 max=10000 时调用 `set_max_window(100)`，会被夹紧成 400（≠10000）→ **返回 0 并清空**；而当前 max=400 时调用 `set_max_window(300)`，夹紧成 400（==当前）→ 返回 4、缓冲保留。也就是说"要一个更小的值"有时会清空、有时不会，必须看返回值而不是看参数。

S/LRA 模式的最小窗口是 3000 ms，M/I 模式是 400 ms；**无法把最大窗口缩到 400/3000 以下**。

### 2.2 `ebur128_loudness_window()`（`ebur128.c:1636`）

```c
if (window > st->d->window) {
  return EBUR128_ERROR_INVALID_MODE;           /* 超界：不碰 *out */
}
error = mul_div_1000(&tmp, st->samplerate, window);  /* floor，可产生 0 帧 */
interval_frames = (size_t) tmp;
error = ebur128_energy_in_interval(st, interval_frames, &energy);
...
if (energy <= 0.0) { *out = -HUGE_VAL; return EBUR128_SUCCESS; }
*out = ebur128_energy_to_loudness(energy);
```

- 只做"`window > 当前最大值`"这一项业务校验；`window <= max` 但超过"自上次重初始化以来喂入的时长"是**合法的**，不足部分按零样本（静音）参与平均。
- `ebur128_energy_in_interval()`（`ebur128.c:1586`）还有一层防御性检查 `interval_frames > audio_data_frames`。正常路径下不会触发：缓冲按 100 ms 向上取整，总不小于 `floor(sr*max/1000)`，而 `window <= M` 保证读取帧数不超过它。
- 本函数**不会**返回 NOMEM。

### 2.3 不会清空窗口缓冲的相关 API

- `ebur128_set_max_history()`（`ebur128.c:1314`）：只调整 `block_list` / `short_term_block_list` 的保留条数（全局积分与 LRA 用），**完全不碰 `audio_data`**。不要把"history"误当成窗口历史；实测改 history 前后 `loudness_window` 读数不变。
- `ebur128_set_channel()`：只让能量缓存失效，不清缓冲。
- `ebur128_change_parameters()`（`ebur128.c:1210`）：会调用 `ebur128_reinitialize_audio_data(st, st->d->window)`（`ebur128.c:1279`），**即使只改采样率也会清空窗口历史**。

---

## 3. "有效历史"的定义与推导

设：

- `W`：本次 `ebur128_loudness_window()` 的读取窗长（ms）；
- `M`：当前最大窗口（ms）；
- `F`：自**最近一次实际生效的窗口重初始化**（成功且返回值 0 的 `set_max_window`，或 `change_parameters`，或 `init`）以来喂入的帧数；
- `B`：`audio_data_frames`（缓冲帧数，`ceil_100ms(floor(sr*M/1000))`）。

则：

```
read_frames(W) = floor(sr * W / 1000)                  （不取整）
real_frames    = min(F, B)                             （更早的已被环形覆盖）
H_eff          = min(read_frames, real_frames)         （窗口内真正代表节目的帧数）
```

窗口内其余 `read_frames - H_eff` 帧位于缓冲的零填充区，按**精确 0** 计数。若真实部分能量密度为 `E`（即该段单独测量的均方值），则读数近似为：

```
L_read ≈ L_real + 10 * log10(H_eff / read_frames)
```

这条公式解释了所有"读数被拉低"的现象：10 s 窗口里只有 1 s 真实声音，读数恰好比真实低 10 dB；3 s 窗口里只有 1 s，低 4.77 dB；10 s 里 8 s 有声，低 0.97 dB。

**关键认识：改窗口后，`H_eff` 的起点是"重初始化那一刻"，而不是"当前时刻往前推 M"。** 重初始化把更早的节目声音物理删除了，扩大窗口不会恢复它们。

---

## 4. 沿"先有声、后静音"的节目推导

场景：48 kHz 单声道，M 模式（默认最大窗口 400 ms）。0–6.0 s 为 1 kHz 正弦（稳态读数 ≈ -9.024 LUFS），6.0 s 起为数字静音。下表为实测值（时间以节目时钟记）。

### 4.1 第一次改窗口之前（max = 400 ms，缓冲 19200 帧 = 400 ms）

| 节目时刻 | 读取窗长 | 返回 | 读数 | 窗口覆盖的内容 |
| --- | --- | --- | --- | --- |
| 6.000 s | 400 ms | 0 | -9.024 LUFS | 5.600–6.000，全为声音 |
| 6.200 s | 400 ms | 0 | -12.034 LUFS | 5.800–6.200，0.2 s 声音 + 0.2 s 静音（−3.01 dB） |
| 6.400 s | 400 ms | 0 | -51.719 LUFS | 6.000–6.400，输入已为 0，但 K 加权 IIR 还有衰减尾音 |
| 7.400 s | 400 ms | 0 | -2111.744 LUFS | 尾音继续衰减，能量极小但非零 |
| 9.400 s | 400 ms | 0 | **-HUGE_VAL** | 尾音在双精度下溢为精确 0 |

要点：从"有声"切到"静音"后，读数不会立刻变成 `-HUGE_VAL`，而是先经历一段**很大的负有限值**（-51 → -2111），约 2 s 量级后才变成 `-HUGE_VAL`。这不是错误，是滤波器拖尾。

### 4.2 在静音期加长窗口（9.4 s 时 max: 400 → 10000 ms）

`set_max_window(10000)` 返回 0 ⇒ 缓冲被替换为 10 s 的全零缓冲。

| 节目时刻 | 读取窗长 | 返回 | 读数 | `H_eff` |
| --- | --- | --- | --- | --- |
| 9.400 s（刚改完） | 10000 ms | 0 | -HUGE_VAL | 0 |
| 9.400 s | 400 ms | 0 | -HUGE_VAL | 0（**注意：小窗也一起死了**） |
| 10.400 s（再喂 1 s 静音） | 10000 ms | 0 | -HUGE_VAL | 0 |

**原先那 6 s 声音已经不可恢复。** 想用 10 s 窗口回看"刚才那段声音"是做不到的。

### 4.3 改窗口之后重新有声音

10.4 s 起重新送入同样的声音：

| 节目时刻 | 自重置以来有声 | 读取窗长 | 读数 | 预期（公式） |
| --- | --- | --- | --- | --- |
| 11.400 s | 1 s | 10000 ms | -19.024 LUFS | -9.024 + 10·log10(1/10) |
| 15.400 s | 5 s | 10000 ms | -12.035 LUFS | -9.024 + 10·log10(5/10) |
| 15.400 s | 5 s | 3000 ms | -9.024 LUFS | 窗口完全落在真实历史内 |
| 20.400 s | 10 s | 10000 ms | -9.024 LUFS | 窗口被填满，读数恢复稳态 |
| 22.400 s（10 s 声音 + 2 s 静音） | 13 s | 10000 ms | -9.993 LUFS | 10 s 窗里 8 s 声音：-9.024 + 10·log10(8/10) |
| 22.400 s | 13 s | 3000 ms | -13.795 LUFS | 3 s 窗里 1 s 声音：-9.024 + 10·log10(1/3) |

同一个"无声"节目段落，在 10 s 窗口里读到 -9.993，在 3 s 窗口里读到 -13.795——**不是代码不一致，而是两个窗口覆盖的节目内容不同**；一个是"8 s 声音 + 2 s 静音"的平均，另一个是"1 s 声音 + 2 s 静音"的平均。

### 4.4 在声音仍在时加长窗口

若在 5.5 s（声音还在）时把 max 400 → 10000，并在 6.0 s 读：

| 读取窗长 | 读数 | 解释 |
| --- | --- | --- |
| 400 ms | -9.024 LUFS | 0.5 s 真实历史 ≥ 400 ms，窗口全在真实区 |
| 3000 ms | -16.806 LUFS | 0.5 s 声音 + 2.5 s 零填充，-9.024 + 10·log10(0.5/3) |
| 10000 ms | -22.034 LUFS | 0.5 s 声音 + 9.5 s 零填充，-9.024 + 10·log10(0.5/10) |

**小窗立刻可用，大窗要等历史攒够**。这正是直播中"加长观察窗口后新读数代表哪一段"的直接答案：它代表"自改窗口那一刻起、最多 W 长"的那一段，之前的声音一律按静音计入。

---

## 5. 缩短后再扩大：哪些样本仍能计入

### 5.1 机制

- **改读取窗长（`ebur128_loudness_window` 的 `window` 参数）**：永不丢数据。可以在同一份缓冲上随意读 400/3000/10000 ms。
- **改最大窗口（`ebur128_set_max_window`）**：只要返回 0，缓冲整块被换掉。**缩小会丢，之后再扩大还会再丢一次。**

因此"缩小 → 一段时间 → 再扩大"之后，能计入的样本只有：**最后一次成功且实际生效的 `set_max_window` 之后喂入的样本**（上限为新缓冲长度）。缩小期间喂入的样本在下一次扩大时也被清除。

### 5.2 实测（max=10000，8 s 声音，22.4 s 缩到 3000，23.4 s 再扩回 10000）

| 节目时刻 | 操作/读取 | 读数 | 说明 |
| --- | --- | --- | --- |
| 22.400 s | 缩到 3000（返回 0） | — | 10 s 缓冲连同内容被释放 |
| 22.400 s | 读 3000 / 400 | -HUGE_VAL | `H_eff = 0` |
| 23.400 s | 喂入 1 s 声音后读 3000 | -13.796 LUFS | 1 s 声音 + 2 s 零填充 |
| 23.400 s | 扩回 10000（返回 0） | — | **1 s 声音也被清除** |
| 23.400 s | 读 10000 / 3000 | -HUGE_VAL | 再次 `H_eff = 0` |
| 24.400 s | 再喂 1 s 声音后读 10000 | -19.024 LUFS | 只有扩大后的 1 s 计入 |
| 24.400 s | 再喂 1 s 声音后读 3000 | -13.795 LUFS | 同上，1 s + 2 s 零填充 |

结论：

1. 缩小前的声音：丢失。
2. 缩小期间的声音：**只在缩小到扩大之间的读数里存在**；扩大后丢失。
3. 扩大后的读数：只包含扩大之后喂入的样本。
4. 不存在任何"跨窗口变更仍能计入"的样本；**窗口变更不是可逆的视图切换，而是破坏性的状态重置**。

### 5.3 两种"不变更"的例外（缓冲保留）

| 情形 | 返回 | 缓冲 | 说明 |
| --- | --- | --- | --- |
| 请求值与当前 max 相同 | 4 NO_CHANGE | 保留 | 例如当前 400，`set_max_window(400)` |
| 请求值被夹紧后恰好等于当前 max | 4 NO_CHANGE | 保留 | 当前 400，M 模式 `set_max_window(300)` → 夹紧为 400 |
| 分配失败 | 1 NOMEM | 保留 | 旧 max 与旧缓冲都不变 |
| 请求值被夹紧后不等于当前 max | 0 SUCCESS | **清空** | 当前 10000，`set_max_window(100)` → 夹紧为 400，清空 |
| 任何实际变化（增大或减小） | 0 SUCCESS | **清空** | — |

判据永远是**返回值**，不是入参大小。直播控制器若"为了收窄而发一个小值"，很容易在不知不觉中清空缓冲。

---

## 6. 调用结果与电平的判别依据

### 6.1 `ebur128_loudness_window()` 返回值

错误枚举（`ebur128.h:68-74`）：`SUCCESS=0`、`NOMEM=1`、`INVALID_MODE=2`、`INVALID_CHANNEL_INDEX=3`、`NO_CHANGE=4`。

| 返回值 | `out` 状态 | 含义 | 处理 |
| --- | --- | --- | --- |
| `0 SUCCESS` | 已写入 | 窗口合法且完成了计算 | 继续按电平分类 |
| `2 INVALID_MODE` | **未写入**（保持调用前内容） | `window > st->d->window`：**请求超界** | 不要显示；先（谨慎地）扩大最大窗口，或改用 ≤max 的窗长 |
| `1 NOMEM` | 未写入 | 正常路径不会出现 | 视为实现异常 |

判别超界的可靠写法：调用前把 `out` 置为哨兵（如 `NAN`），调用后若返回非 0 则不要使用 `out`：

```c
double out = NAN;
int ret = ebur128_loudness_window(st, w_ms, &out);
if (ret == EBUR128_ERROR_INVALID_MODE) {
    /* 请求超界：w_ms 大于当前最大窗口，out 不可用 */
} else if (ret == EBUR128_SUCCESS) {
    if (isnan(out))            { /* 退化窗口：floor(sr*w/1000)==0，如 w=0 */ }
    else if (out == -HUGE_VAL) { /* 窗口内能量精确为 0：静音或零填充 */ }
    else                        { /* 有效读数（可能很负） */ }
}
```

### 6.2 电平分类

| `out` | 判定 | 是否错误 |
| --- | --- | --- |
| 正常有限值（如 -9、-23） | 窗口内有真实节目能量 | 否 |
| 较大的负有限值（如 -51、-445、-2111） | 窗口内主要是静音，但仍有非零能量（通常是滤波器拖尾或极短信号） | **否**，是有效测量 |
| `-HUGE_VAL` | 窗口内**全部**样本的 K 加权能量精确为 0 | **否**，是"无声读数" |
| `NaN` | `interval_frames == 0`（`window == 0` 或 `sr*window < 1000`） | 输入退化，应拒绝显示 |

`-HUGE_VAL` 有两种来源，仅凭 API 无法区分：

1. 节目真的是数字静音；
2. 窗口完全落在"重初始化后的零填充区"（刚改完窗口、还没喂够音频）。

要区分，必须由调用方自己维护状态：记录最近一次 `set_max_window` 的返回值，以及此后 `add_frames_*` 累计的帧数。`H_eff == 0` 时的 `-HUGE_VAL` 属于"量程尚未热身"，不应报告为"节目静音"；`H_eff > 0` 时的 `-HUGE_VAL` 才是节目静音。

### 6.3 `ebur128_set_max_window()` 返回值

| 返回值 | 含义 | 对窗口历史的影响 |
| --- | --- | --- |
| `0 SUCCESS` | 已实际改变并重建缓冲 | **历史清零**，`H_eff` 从此刻重新计时 |
| `4 NO_CHANGE` | 与当前值相同（含夹紧后相同） | 无影响 |
| `1 NOMEM` | 分配失败 | 无影响（旧缓冲保留） |

---

## 7. 对直播响度表的操作建议

1. **启动时一次性分配足够大的最大窗口**（例如 30 s），之后只改 `ebur128_loudness_window()` 的读取窗长。读取窗长切换是无损的，可以 400 ms / 3 s / 10 s 任意切换。
2. 如果必须中途改最大窗口：
   - 把返回值为 `0` 视为"历史清零"事件，立即在 UI 上把宽窗口标记为"预热中"，读数为 `-HUGE_VAL` 或明显偏低时不报警；
   - 等到 `自重置以来喂入时长 ≥ 读取窗长` 再信任该窗口读数；
   - 返回 `4`（NO_CHANGE）不要误判为"已经改好了"——它意味着**值没变**，可能只是被夹紧回了原值。
3. **不要靠 `set_max_window` 来"收窄观察范围"**。收窄用读取窗长；收窄最大窗口会破坏历史（当前 10000 时发 100 会被夹紧成 400 并清空）。
4. 注意下限：M/I 模式最小最大窗口 400 ms，S/LRA 模式 3000 ms；小于下限的请求会被夹紧，可能触发清空也可能返回 NO_CHANGE，务必看返回值。
5. **窗口右端是最后喂入的样本，不是墙上时钟**。输入停流时读数冻结、不会滑入静音；监控程序应同时监测"最近一次喂帧的时间"。
6. 同时需要节目积分/全局响度时，用 `ebur128_loudness_global()`；它使用 gating 与另一套 `history` 上限，**不受窗口缓冲清空影响**（实测改窗口前后全局读数不变）。但 `ebur128_change_parameters()` 会清空窗口缓冲。

---

## 8. 复现方式

探针程序只链接本仓库的 `ebur128.c` 与 `ebur128/once.simple.c`，未修改任何项目文件：

```sh
clang -O1 -I ebur128 -I . -I ebur128/queue probe.c \
      ebur128/ebur128.c ebur128/once.simple.c -o probe -lm
```

核心驱动序列（与本文表格一致）：

```c
ebur128_state* st = ebur128_init(1, 48000, EBUR128_MODE_M);
feed_tone(st, 6.0, 0.5);                       /* 0–6 s 声音 */
feed_silence(st, 3.4);                         /* 6–9.4 s 静音 */
read_window(st, 400);                          /* -HUGE_VAL（滤波器尾音已下溢） */
ebur128_set_max_window(st, 10000);             /* 返回 0：历史清零 */
read_window(st, 10000);                        /* -HUGE_VAL */
read_window(st, 400);                          /* 也是 -HUGE_VAL */
feed_tone(st, 1.0, 0.5);
read_window(st, 10000);                        /* -19.024：1 s 真实 + 9 s 零填充 */
```

---

## 9. 源码索引

| 主题 | 位置 |
| --- | --- |
| 缓冲/窗口字段定义 | `ebur128/ebur128.c:185-236` |
| 缓冲长度取整（100 ms 向上） | `ebur128.c:111-135` |
| 缓冲分配与清零 | `ebur128.c:421-452` |
| 窗口重初始化（清空、指针归零、短时计数清零） | `ebur128.c:489-526` |
| 写指针推进与回绕 | `ebur128.c:1360-1374` |
| 窗口能量求和/平均、回绕起点 | `ebur128.c:1144-1191` |
| 能量→LUFS（含 -0.691 偏移） | `ebur128.c:1048-1050` |
| `set_max_window` 夹紧/NO_CHANGE/重建 | `ebur128.c:1290-1312` |
| `set_max_history`（不影响窗口缓冲） | `ebur128.c:1314-1344` |
| `change_parameters`（会重建窗口缓冲） | `ebur128.c:1210-1288`（重建在 `:1279`） |
| `energy_in_interval` 防御检查 | `ebur128.c:1586-1594` |
| `loudness_window` 超界检查与静音返回 | `ebur128.c:1636-1670` |
| 默认最大窗口（S=3000 / M=400） | `ebur128.c:711-726` |
| 通道数/采样率上限 | `ebur128.c:663-672` |
| 文档：窗口参数不得大于当前最大窗口 | `ebur128/ebur128.h:275-289` |
| 文档：`set_max_window` 会销毁缓冲内容 | `ebur128/ebur128.h:174-187` |
| 现有测试（夹紧、超界、溢出） | `ebur128/ebur128-test.cpp:221-299` |
