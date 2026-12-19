# Fenestra C2.01 原生菜单与总开关适配

本目录提供 Z63-Ultra Core 到 Fenestra C2.01 Port 的薄适配层，不直接改固件菜单表、不写 NOR，也不启动 QEMU。Port 负责已校验的原生页面/描述符/事件表与菜单库持久化；本层固定总开关策略、功能目录、动态行注册/隐藏/回滚顺序和默认 MiSans 字库激活。

## 接口边界

- `core/extension_gate/z63_feature_catalog.*`：固定 14 个现有 `.wlm`、`desqueeze`、`debug_bridge` 与内建 `zh_font` 的稳定 ID、分类、Provider 绑定、语义原生菜单落点和行/控件 ID。
- `core/extension_gate/z63_extension_gate.*`：总开关和单功能开关状态机。总开关打开时只 arm/注册已选功能；关闭时先隐藏并注销全部扩展行，再按反序对全部已登记功能执行原厂回滚，但保留单功能选择掩码。单功能关闭时只注销该功能原生行并回滚该功能。
- `adapters/fenestra/z63_fenestra_adapter.*`：把总开关接到 Port 的 `z63_fenestra_host_t` 回调；`zh_font` 复用现有 `core/zh_font/zh_font_loader`，首启自动对 `A:\FENESTRA\FONTS\ZH_CN.HIF` 执行 fid=2 激活。
- `tests/test_fenestra_gate.c`：宿主夹具验证目录唯一性、总开关顺序、错误继续、行 gating、状态保存、字体默认启用/缺失回退及恢复原厂。

Port 每次执行 `feature_arm`、Provider 请求或菜单事件前，应从 `z63_fenestra_adapter_feature_allowed()` 或 `z63_extension_gate_dispatch()` 取得许可。总开关关闭后两者都 fail-closed；不能绕过框架直接调用 Provider。

## 14 个 `.wlm` 的原生菜单位置

`native_location` 是语义路由，不是已核准的 C2.01 地址。整合进 Port 时，每一项必须绑定到独立验过 `page/descriptor/rows/events/导航` 前像的 profile；`native_page=0` 表示由 Port profile 按 `native_area` 解析，不能猜地址。当前唯一可复用的 C2.01 实地址是 Setup 页 `690`。

| `.wlm` / 内建 | Provider | 语义原生位置 | 类别 |
|---|---|---|---|
| `raw_quality` | `camera.photo.raw_quality` | `photo.shoot.quality.raw`（照片拍摄 > 图像品质/RAW） | Provider |
| `photo_presets` | `camera.photo.color` | `photo.shoot.color.presets`（照片拍摄 > 优化校准/白平衡） | Provider |
| `paired_hdr` | `camera.video.paired_exposure` | `photo.shoot.exposure.paired_hdr`（照片拍摄 > 曝光） | Provider |
| `h265_quality` | `camera.video.quality` | `video.record.quality.h265`（视频记录 > H.265 质量） | Provider |
| `nraw_tier` | `camera.video.codec_nraw` | `video.record.quality.nraw`（视频记录 > N-RAW 质量） | Provider |
| `prores_ctrl` | `camera.video.controls` | `video.record.quality.prores`（视频记录 > ProRes 质量） | Provider |
| `video_color_lut` | `camera.video.color` | `video.record.color.log_lut`（视频记录 > Log/色彩） | Provider |
| `r3d_ne` | `camera.video.r3d_ne` | `video.record.quality.r3d_ne`（视频记录 > R3D NE） | Provider |
| `ai_model_switch` | `camera.ai.model` | `af.subject_detection.model`（AF > 主体侦测模型） | Provider |
| `false_color` | `camera.video.preview_frame` | `shooting.display.false_color`（拍摄/显示 > 伪色） | Overlay |
| `compose` | `camera.display.scene` | `shooting.display.composition_guide`（拍摄/显示 > 构图向导） | Overlay |
| `gyro_gcsv` | `camera.motion.gyro` | `shooting.display.gyro_gcsv`（拍摄/显示 > 陀螺仪导出） | Provider |
| `battery_guard` | 无 | `setup.status.battery_guard`（Setup `690`） | Status |
| `cfgmenu` | `card.files` | `setup.status.z63_config`（Setup `690`） | Diagnostic |
| `zh_font`（内建） | `z63.c201.assets` | 无菜单行；随总开关默认启用，恢复原厂时回退 fid=2 | Font |
| `desqueeze`（内建能力） | `camera.video.desqueeze` | `video.record.display.desqueeze`（视频页变形反压缩行） | Provider |
| `debug_bridge`（内建/WLM） | `z63.debug.bridge` | `system.debug.bridge`（管理页开关；绑定受总开关和本开关双重门禁） | Diagnostic |

星标、选中状态、选项值和父子关系由 Port 的原生菜单库 profile 保存/同步，不复制到 Fenestra 管理页。Fenestra 主页只保留总开关、总状态、四个分类入口（照片功能、视频功能、对焦与模型、系统与调试）、恢复默认与返回；分类子页只放逐项开关，开启后的参数仍在对应尼康原生页调整。总开关关闭时分类页所有开关显示关闭且拒绝切换，原生注入行全部撤下。

## Port 接线步骤

1. 在 Port 状态中嵌入 `z63_fenestra_adapter_t`，传入现有 `z63_font_ops` 和 `A:\FENESTRA\FONTS\ZH_CN.HIF`。
2. 在 `z63_fenestra_host_t` 中实现：`feature_arm/rollback/reset`、原生行 `menu_register/show/unregister/event`、菜单库 `state_load/save`。`menu_register` 接收目录中的语义位置与稳定 ID，映射到已校验的原生 descriptor 复制页。
3. 启动时调用 `z63_fenestra_adapter_init()` 与 `z63_fenestra_adapter_boot()`。首次无保存值默认总开关开，从而自动启用 MiSans；保存值关闭时保持原厂且不加载字库；字库缺失或格式错误只记录到 `font_last_result`/`failed_arm_mask`，不阻断菜单启动。
4. Fenestra 主页绑定总开关、总状态、四个分类入口、恢复默认与返回；分类页逐项绑定 `z63_fenestra_adapter_set_feature()`。`GATE.CFG` 以 `FXGT3` 记录总开关、32 位单功能掩码和保存时已知的功能掩码（之后新增的功能按默认开启），兼容读取 `FXGT2`（视为已知前 25 项）与原 `FXGT1`（按全开迁移）。C2.01 Port 的读写在 `src/platform/z63_c201/fenestra_gate.c`。
5. 原生扩展行事件必须进入 `z63_fenestra_adapter_dispatch()`；直接 Provider 路由先检查 `z63_fenestra_adapter_feature_allowed()`。总开关关闭时禁止任何扩展 Provider 写入。
6. 恢复原厂按“撤下全部扩展行 → 反序回滚全部 Provider/字体/覆盖 → 显式 reset 保存配置 → 保存总开关关”执行；单点失败不回滚已成功的其他项。

## 验证边界

已完成的仅是宿主编译与单测。未运行 QEMU，未核验 C2.01 运行时 descriptor/字体像素，未在真实 Z6III 上验证菜单呈现、Provider 输出或 MiSans 显示效果；这些留给整合后的独立 QEMU 与真机验收。
