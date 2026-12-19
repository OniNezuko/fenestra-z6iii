# Z6III C2.01 R3D NE（独立线核对）

## 结论

- **A｜来源与许可**：R3D NE 是 Z63-Ultra 自有原生功能（基线 `73f9c74`，`core/r3d_ne/r3d_ne.c`，`FEATURES.md` 第 12 项），不是 `z63patch` 的 AGPL 代码；Ultra 仓库 README 的“版权与开源许可边界”说明项目自有源码尚未声明通用开源许可证。本树只编码地址与 stock 字（事实数据）并注明来源，没有复制代码。
- **A｜25 站点**：`tests/verify_z63_r3d_ne.py` 在精确 C2.01 EG（`<stock-image-sha256>…`）上逐项核验 25 个入口的 stock 前像、W2 零洞 `0x416F0000..+0x400` 全零、`NRAW` 模板魔数、7×16 名称表可读；全部通过（`r3d-ne-sites-73f9c74.json`）。
- **A｜回退契约**：写入集只有 25 个字加 0x400 字节零洞；关闭时写回 25 个 stock 字并清零零洞，镜像逐字节复原。因为记录的 stock 字与实况前像相等且零洞本来为零，回退由构造保证。
- **A｜N-RAW 组合**：R3D 站点与 N-RAW 高码率 hook `0x40E99378`、裁切 hook `0x40D22258`、TENC `fmt==6` 续点 `0x40E99374` 无重叠；TENC stub 在 `fmt==6` 时回到 `0x40E99374`，可与 N-RAW 档位共存。
- **B｜运行时未启用**：菜单条件、9 段 cave stub、文件名/描述符 writer 与码流兼容性仍按录像线验证；本线只把可离线验证的站点/回退/组合接入回归，不在 Port 运行时打补丁。
- **A｜运行时小步（只读）**：`src/platform/z63_c201/r3d_ne.c` 在 Port attach 时只读核验 25 个站点字与 W2 零洞，把 `stock/cave/foreign` 记进 `r3d_state`；不写任何字。`tests/z63_r3d_probe_fixture.c` 覆盖三种状态，QEMU 侧待宿主机恢复后补 attach 读数。

## 为什么原厂 EG 里没有 R3D 字符串

`probe-route/r3d-scan.json` 记录的是原厂 EG 的 ASCII 扫描：没有 `R3D/NR3D/REDCODE` 字符串，原厂 10 行电影文件类型表也没有 R3D 行。这与 Ultra 的实现并不矛盾：R3D NE 正是通过新增第 8 个名称表项、`NR3D` 描述符和 25 处入口把该格式接进原厂电影菜单，原厂镜像本身不会带这些标识。起步依据是 Ultra `73f9c74`，不需要另找固件。

## 25 个站点

`core/r3d_ne/r3d_ne.c` 的 `fill_r3d_slots()` 把入口分成四组：

| 组 | 站点 | 作用 |
| --- | --- | --- |
| 名称表 | `0x40519A20..0x40519A38`、`0x40519A44` | 指向 cave 名称表，名称数 7→8 |
| 菜单/设置 | `0x403B3D0C`、`0x406DDC14`、`0x406DDC38` | 菜单条件与 setter 比较放宽到格式 7 |
| 编码/服务 | `0x40E99364`、`0x40761CD0`、`0x40761D14`、`0x407618EC`、`0x40761944`、`0x40762658`、`0x40762674`、`0x40D1B764` | TENC `fmt 7→2`、`fmt 6` 续接、应用层边界与 service patch |
| writer/容器 | `0x40CF003C`、`0x40CF007C..0x40CF0088`、`0x4035268C`、`0x403526A8`、`0x408BC518`、`0x40CEB32C` | `NR3D` 模板、容器类型、DCF 名与 FourCC 比较 |

每个站点的 stock 字与角色在 JSON 中逐项列出。运行检查：

```powershell
python tests/verify_z63_r3d_ne.py --firmware <stock-image.bin> --output r3d-ne-sites.json
```

`tests/test_z63_r3d_ne.py` 在没有 stock EG 输入时跳过，不伪造通过。

## 与 ProRes 线的关系

ProRes 的 NCTG/type/template/FourCC 路由和 R3D 的 25 站点没有交集；本线不改 `prores.c` 的租约路径，也不把 R3D cave 写入 Port。成片、parser/playback 与 R3D 真正的格式选择仍随录像线推进。

## 许可

Fenestra SDK 与运行时按 `release/v1.0` 的 CC BY-NC-SA 4.0 与 `EXCEPTIONS.md` 使用。R3D NE 站点数据来自作者自有 Z63-Ultra 仓库 `73f9c74`，仅作事实参考；未复制 `z63patch` AGPL 代码。
