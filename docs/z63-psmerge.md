# Z6III C2.01 内置功能：三脚架像素位移合成

状态：Port 编译通过，QEMU 中已验证：合成结果与 psmerge.wlm 逐字节相同，速度也相同。
**尚未在真机上验证本 Port 构建。** QEMU 无法进入回放（显示图像的硬件没有模型），
所以菜单行只在宿主测试中检查过；合成任务是用测试构建从卡上的请求文件触发的（见下文）。

## 作用

把一组像素位移照片（4/8/16/32 张 NEF）合成为 NX Studio 可打开的 `.NEFX`。引擎是
z8pixelshift（NikonFirmwarePatch，GPL-3.0-or-later）的 Z6III 移植，与 psmerge.wlm 和
NLoader 程序 PSMERGE.NLB 是同一份代码。成品写到
`A:\FENESTRA\MERGED\<文件夹>_<首帧>_MERGED[_n].NEFX`，完成后再写一个 `.OK` 标记
（没有 `.OK` 的成品视为未完成）。`MERGED` 文件夹需要先建好。日志：`A:\FENESTRA\PSMERGE.LOG`、
`PSMREAD.LOG`。

## 菜单

Port 原有的 **润饰 › 像素变化合成** 页（页 `0x7020`，回放 i 菜单进入）现在开头多两行：

| 行 | 作用 |
| --- | --- |
| 合成最新一组 | 合成卡上最新的一组未合成的像素位移照片 |
| 合成全部未合成的组 | 依次合成所有未合成的组 |
| 每组张数 / 浏览勾选帧 / 重新扫描 / 合成 | Port 原有的手动选帧；“合成”现在由同一引擎完成：所选照片正好是一组时合成这一组，否则显示“所选照片不是一组未合成的像素位移” |
| 状态 | 引擎的进度与结果（正在查找 / 合成中 n/m … % / 完成: 合成 x/y 组, t 秒 / 出错 n） |

合成进行中，按开头两行中的任一行即取消。在 Fenestra › 照片功能 关闭“像素位移合成”或拔出存储卡也会让任务停下。

## 与上游的不同

- 上游把 `pixel_shift_merge` 标成隐藏：它的版本没有 RAW 解码，只能输出本项目自定的
  `FNX1` 容器，并且“合成”只返回“缺少 RAW 解码后端”。现在去掉隐藏标记，功能在
  照片功能 页有开关，默认开启。
- 上游的 `fx_z63_pixel_shift_allowed` 用提供者名 `camera.photo.pixel_shift` 问门控，
  门控只认功能 ID，所以一直返回“不允许”（隐藏时看不出来）。现在用 `pixel_shift_merge`。
- 引擎通过上游预留的 `fx_z63_pixel_shift_set_runner` 接入“合成”行。

## 实现

- `src/platform/z63_c201/psmerge/`：`engine/`（与模块相同，只有 job.c 一行注释为通过公开导出检查改写了盘符）、
  `fxdir.c/h`（固件目录枚举，与模块相同）、`psmerge_core.c`（模块的 main.c，只把模块入口换成
  `psm_core_*` 三个函数，并加了按所选帧合成）、`psm_host.h`。`engine/` 来自 z8pixelshift，
  保留 GPL-3.0-or-later；其余（`psmerge_core.c`、`fxdir`、`psm_host.h`、`psmerge_builtin.c/.h`）
  是本项目自己的代码，许可与 Fenestra 相同。
- 引擎用双精度浮点：这几个文件编译时不加 `-mgeneral-regs-only`（`compile_pie_sources`
  新增 `general_regs=False`），只在自己的任务里调用。固件的异常入口会保存 Q0..Q31、FPCR、FPSR。
- `psmerge_builtin.c` 提供 `fxh_*`：用 `sdk.c` 中与模块绑定相同的卡函数（新导出
  `fx_z63_card_open/read/close/remove`）和相同的路径规则（只能写 `A:\FENESTRA` 下），
  写入与定位直接调用同样的固件函数 `0x402e37e0`、`0x402e38bc`。合成任务：256 KiB 栈，
  优先级 33，处理器 1，与模块相同。
- 卡上仍有 `PLUGINS\psmerge.wlm` 时内置引擎不启动，页面只保留上游原有的行。

## QEMU 验证（2026-12-19）

测试构建（未提交）在开机 40 秒后读 `A:\FENESTRA\PSMTEST.REQ` 中的任务并把结果写进
`PSMTEST.LOG`。依次执行“最新一组”、“所选 130 组的 4 帧”、“全部”：

- 三次都成功；130 组两次的成品（`_MERGED` 与 `_MERGED_2`）与模块此前的成品逐字节相同（SHA-256 `c2a163ca…`）。
- 120 组随后被“全部”合成。
- 速度：菜单打开时内置 3.6 秒、模块 3.8 秒（同一张卡、同一组）。停在实时取景画面时要慢约 4 倍，
  因为取景任务也占用模拟的 CPU，在真机上情况可能不同。
