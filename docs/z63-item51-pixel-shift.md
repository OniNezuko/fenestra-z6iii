# Item 51 C2-4：机内像素位移组浏览与 `.NEFX` 合成基础链路

> 2026-12-19 更新：“合成”现在由内置的 psmerge 引擎完成，输出 NX Studio 可打开的 `.NEFX`，
> 功能也不再隐藏；见 [z63-psmerge.md](z63-psmerge.md)。下文描述的是原来的 `FNX1` 基础链路。

## 结论

本批次在 C2.01 原版 `<stock-image.bin>` 上独立反汇编并固定了“润饰 > 像素变化合成”的原生落点、四组像素位移设置键与 `0x040E0009` 完成事件。功能接入 Fenestra 总开关和 `extension_gate`（`camera.photo.pixel_shift`），总开关/功能关闭时直接返回原厂润饰页和原厂模型，不发布自定义行。

实现已包含：

- 原生润饰页 `0x33B` 的只读复制与“像素变化合成”行注入；
- 4/8/16/32 张组档位切换、NEF 组扫描（最多 32 帧）及逐帧勾选；
- 直接复用 `nefx_merge_core.h/.c` 的纯 C99、零堆分配、72 KiB 固定工作区流式核心；
- 固定的 4096 样本分块、4/8/16/32 帧、14/16-bit Bayer/RGB、取消与失败回滚事务；
- `FNX1` 64 B 头 + 原始小端样本的流式文件 sink：仅写 `_MERGED.NEFX.TMP`，完整提交后重命名为 `_MERGED.NEFX`，失败/取消删除临时文件，拒绝覆盖既有成品，绝不改原片；
- 新前像表与 fail-closed 校验：映射区 `flags=0`，超界 `pixel.retouch_registry`（`0x45303170`）标记 `flags=0x3` 由宿主验证，运行时不越界访问。

**边界**：C2.01 原版没有任何 `NEFX` 字符串/UTF-16、扩展名或 NEFX writer（本轮已复核为 0），`FNX1` 是本项目的基础流式容器，不是 Nikon/NX Studio 兼容 `.NEFX`。本轮也没有接入 NEF RAW 解码器，因此设备端菜单的“合成”动作在未安装解码 runner 时明确返回 `FX_CAPABILITY`（“缺少 RAW 解码后端”）；宿主夹具提供原始采样 reader/sink 完成闭环验证。没有伪称机内已能生成可被 NX Studio 打开的 `.NEFX`。

## C2.01 原版 `<stock-image.bin>` 证据（独立反汇编）

- 镜像 SHA-256：`<stock-image-sha256>`。
- 144 B 配置块 `0x441E473C`，SHA-256 `8877b6bdf874e1edc1df7883292bfb930dfa7818cf94626db6eb09b312e6f5e0`。
- 设置键（只读核实；实现只在扫描时读取张数键作为默认档位，不写回拍摄设置）：
  - `0x06000600` 模式：`0x40894D00` 读键、`0x40894E08` 写回。
  - `0x02000601` 张数：`0x40894FB4` 读键、`0x408950BC` 写回、`0x40FAA6D8` 拍摄引擎读取。
  - `0x02000602` 延时：`0x4089526C` 读键、`0x40895368` 写回、`0x40FAA6FC` 加一后读取。
  - `0x06000603` 组内间隔：`0x40895518` 读键、`0x408955C0` 写回、`0x40FAA6EC` 引擎读取。
- 润饰动态页：
  - 页 `0xA02916170`，identity `0x033B0002`，11 行；descriptor `0xA028C65E0`（flags `0x1002`），header `0x43C2F168`，rows `0x43C2F1F0`，events `0x43C2F3D8`；
  - callbacks `0xA028FAE00` = `{0x405622AC, 0, 0x403C32C8, 0x405622FC, 0}`；
  - 英文资源实解码：ID 2501=`Retouch`，2195=`Pixel shift shooting`，2196=`Pixel shift shooting mode`；页内 11 行依次为 RAW processing、Trim、Resize、D-Lighting、Disable、Straighten、Distortion control、Perspective control、Monochrome、Overlay pictures、Trim video；
  - 动态注册表 `0x45303170` 同时指向 identity/callbacks/descriptor，作为宿主侧第二重结构证据（该窗口在 stage-6 映射外，flags=3）。
- 完成事件 `0x040E0009`：
  - `0x40E831F8` `mov w0,#9` + `0x40E83200` `movk w0,#0x40e,lsl #16` + `0x40E83210` `br x2`；
  - 另一处 `0x40E81DC8/0x40E81DD4/0x40E81DDC` 同样发射；
  - 事件只带 `w1=status`，不带帧指针、文件句柄或帧数，所以本轮不把完成事件直接当合成数据入口，也不自动触发合成。
- `NEFX` ASCII 与 UTF-16LE 在原版镜像中均为 0 次。

前像及结构断言在 `host/z63_c24_preimages.py`，独立复验脚本为 `tests/verify_c24_preimages.py`。

## 代码落点

- `src/platform/z63_c201/nefx_merge_core.h/.c`：逐字节复用已校验的固定工作区合并核心（仅增加 `FX_FREESTANDING` 下的 `fenestra_memory.h` 适配）。
- `src/platform/z63_c201/pixel_shift.c/.h`：组扫描/勾选/档位/门控/进度/取消/文本与核心调用。
- `src/platform/z63_c201/pixel_shift_file.c/.h`：`FNX1` 流式临时文件 sink、提交/回滚与卡文件 ABI 绑定。
- `src/platform/z63_c201/pixel_shift_menu.c/.h`：原生润饰页复制追加、组页与 32 帧勾选页。
- `src/platform/z63_c201/menu.c`：按 gate 路由润饰页与两个子页；关闭时回退原厂页。
- `src/platform/z63_c201/fenestra_gate.c` + `core/extension_gate/z63_feature_catalog.c/.h`：`pixel_shift_merge` provider 注册、回滚与 reset。
- `host/build_z63_card_port.py`：合并前像表、卡文件 rename 绑定及新增源文件。

## 已执行验证

- `tests.test_z63_pixel_shift`：通过；覆盖 4/8/16/32 张、14/16-bit、多 span、取消、commit 失败/重命名失败回滚、既有成品不覆盖、组页/32 帧页/润饰行、动态文本。
- `tests.test_z63_c24_preimages`（含原版镜像）：通过；30 个窗口、16 个分支/指令站点、结构断言与 flags=3 边界。
- `tests/verify_c24_preimages.py --original .../<stock-image.bin>`：`passed=true`，镜像 SHA-256 匹配。
- `tests.test_z63_fenestra_gate`、`tests.test_z63_services`、`tests.test_z63_item51`、`tests.test_startup_journal`：通过。
- 宿主 C2.01 Port 构建：成功（`port_bytes=128096`、`routes=56`）。

## 未验证 / 未完成

- 未启动 QEMU，未做真机菜单显示、真实卡目录/写入、NEF 解码、真实像素位移组与成片回放验证。
- 原厂没有 NEFX writer/扩展名；`FNX1` 不等同于 Nikon `.NEFX`，NX Studio/Nikon 兼容性未验证。
- 真实拍摄后自动收集该组文件的策略仍需 NEF 标签/解码证据；当前扫描按 `A:\DCIM` 下两层目录收集最多 32 个 `.NEF` 并让用户手工勾选，顺序按路径字典序。
- `0x040E0009` 完成事件只读核实并固定，未安装自动合成 hook。
