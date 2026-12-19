# Fenestra for Nikon Z6III (C2.01) · `c201-native` 分支

Z6III C2.01 Fenestra 公开开发源码，同时保留通用 Core、SDK、宿主工具与测试。
本分支基于 `main` 的 `21098a6`（公开 C2.01 源码快照），为 C2.01 Port 补上
`.wlm` 模块的启用开关与原生驻留模块（`.wlm` v4）支持，并为原生模块增加一组
Z6III 专用服务。

`main` 中的 C2.01 Port 有两处缺口：

- 没有任何代码调用 `fx_z63_startup_settings_request()`，启动记录无法设为启用，
  卡上的 `.wlm` 模块永远不会启动（构建报告中 `module_activation: false`）。
- Port 只启动 EL0 服务模块；`FX_SDK_NATIVE` 模块与原生驻留模块只在 C2.02 Port
  中实现。C2.01 Port 的 `fx_native_hooks()` 返回空，模块拿不到 `core.hooks`。

## 本分支的改动

**构建**

- `FENESTRA_C201_IMAGE_SHA256`：README 提到的环境变量此前没有被读取，13 处
  宿主工具与测试固定使用全零摘要，`card-port` / `card-loader` 会拒绝原厂镜像。
  现在各处读取该变量，未设置时仍为全零。
- `fenestra.py module --target z63-c201`：为 C2.01 构建模块（身份取自上面的
  环境变量），并打包清单。

**模块启用与原生驻留模块**

- Fenestra › 系统与调试 新增“外部模块”一行：切换启动记录，下次开机生效；
  显示 开启 / 下次开机开启 / 关闭 / 下次开机关闭 / 上次未正常关机 / 不可用。
- 发现阶段接受 `FX_SDK_NATIVE` 包，EL0 服务模块仍限于 `FX_Z63_SDK_CAPS`。
  原生入口经 Core `fx_resident_start()` 启动；内存来自卡分配器，页权限经
  Loader 已验证的 MMU 路径设置并回读。
- 单个原生模块启动失败只会被单独紧急停止，其余模块照常启动。设置任务每个
  周期轮询驻留模块（与 C2.02 管理循环相同），停止与故障清理会真正执行。
- 关机时通知驻留模块并最多等待约 0.5 秒；未能干净停止的模块保留启动标志，
  下次开机显示“上次未正常关机”，不自动启动模块。

**原生模块服务**（见 `include/fenestra_z63_module.h`）

| 名称 | 用途 |
| --- | --- |
| `z63.code.patch` / `z63.code.release` | 在应用代码段 `[0x40200000, 0x41680000)` 写入 1–16 个对齐指令字（同一 64 字节行内），可带前像校验；模块停止或故障时写回原值（只写回仍是本模块数值的字）。代码洞 `[0x416f6000, 0x41800000)`（原厂镜像在此全为零） 以 `FX_Z63_PATCH_KEEP` 按页认领，不写回，模块停止后保持认领直至重启。Port 自身路由点与其他模块的字被拒绝。 |
| `z63.module.rows` | 在 系统与调试 页显示模块自己的文字行，按 OK 计数。每个模块最多 4 行，最多 6 个模块同时登记，合计最多 16 行，按登记顺序显示。 |
| `z63.ui.ready` | 相机界面已就绪（APP_READY 之后，Setup 页、字体与文字属性根已存在），模块从此可修改界面表。 |
| 固件函数 | 与 `z63-c202` profile 同名同 ABI、地址取自 C2.01：`rtos.task.*`、`rtos.mmu.*`、`rtos.mmu.context.*`、`rtos.spinlock.*`、`camera.card.write/seek64/directory.*`。 |
| 卡路径包装 | `camera.card.open` 写入只允许 `A:\FENESTRA\<名>` 或 `A:\FENESTRA\<目录>\<名>`，不含 PORTS、PLUGINS、FONTS、MODELS、NVM 目录与 `*.BIN`、`*.WLM`、`S_*`、`B_*`、`P_*`、`GATE.CFG`；`camera.card.remove` / `rename` 改为经 Port 包装：`A:\FENESTRA` 之外的规范路径均可，之内只允许可写入的文件。 |

C2.01 仍不提供 `core.hooks`；代码修改一律经 `z63.code.patch`，以保证前像、
归属与回滚。Flash/NOR/NAND 写擦除、内部 NVM 写、刷机与任意地址写仍被禁止。

**与界面主题共存**

- Port 菜单安装接受被主题模块替换为副本的布局头（Setup、视频、监视器、声音、
  帧页面），Port 持有的描述符副本在每次查页时跟随原厂描述符的当前布局头。
  此前主题在开机时移动 Setup 标题会使 Fenestra 菜单无法安装。
- 系统与调试 页在模块行增减时重建到另一缓冲区，从不改写固件正在使用的页面。

**内置功能**（`c201-native-apps`：原先的独立模块改由 Port 自带，接入原生菜单）

| 功能 | 菜单 | 说明 |
| --- | --- | --- |
| 自定义快门声 `wav_shutter` | 设定菜单 › 照相机声音 › 卡内 WAV | 播放处理器来自真机验收过的 shutter.wlm；见 [docs/z63-wav-shutter.md](docs/z63-wav-shutter.md) |
| 界面风格 `theme` | 设定菜单 › 界面风格 | 主题加载器来自 z6iii-theme-loader（MPL-2.0）；见 [docs/z63-theme.md](docs/z63-theme.md) |
| 清理存储卡 `card_cleanup` | 设定菜单 › 清理存储卡 | 来自真机验收过的 cleanup.wlm；见 [docs/z63-card-cleanup.md](docs/z63-card-cleanup.md) |
| 竖拍视频 `video_orient` | 视频拍摄菜单 › 竖拍视频 | 来自真机验收过的 vorient.wlm；见 [docs/z63-video-orient.md](docs/z63-video-orient.md) |
| 手持引导 `handheld_guide` | 设定菜单 › 手持引导 | 来自真机验收过的 guide.wlm；见 [docs/z63-handheld-guide.md](docs/z63-handheld-guide.md) |
| 像素位移合成 `pixel_shift_merge` | 回放 i 菜单 › 润饰 › 像素变化合成 | 引擎来自 psmerge.wlm（输出与之逐字节相同）；见 [docs/z63-psmerge.md](docs/z63-psmerge.md) |

每项都在 Fenestra 的 照片功能 / 视频功能 / 系统与调试 页有开关。快门声、界面风格、竖拍视频、手持引导与像素位移合成在卡上仍有对应的旧模块（`PLUGINS\shutter.wlm`、
`PLUGINS\theme.wlm`、`PLUGINS\vorient.wlm`、`PLUGINS\guide.wlm`、`PLUGINS\psmerge.wlm`）时不启用，以免两者写同一批钩子。`GATE.CFG` 改为 v3 记录，
旧卡上新增的功能默认开启（见 [docs/z63-card-cleanup.md](docs/z63-card-cleanup.md)）。

## 验证

```sh
export FENESTRA_C201_IMAGE_SHA256=<本机原厂 C2.01 应用镜像的 SHA-256>
python -B tools/check_public_export.py
python -B -m unittest tests.test_z63_services tests.test_z63_item51_photo \
  tests.test_z63_fenestra_gate tests.test_z63_debug_bridge tests.test_z63_item51 -v
```

- 由本分支源码构建的 Loader `.zplugin` 与 `v0.1.0-c98c21e` 发布的候选文件逐字节
  相同；换用本分支只需替换卡上的 `BOOT.BIN` 与 `PORTS/P_236BBD.BIN`。
- `check_public_export.py`：0 违规。
- 64 项 `test_z63*` 中，与本分支改动相关的均通过；其余 7 项在 `main` 上同样
  失败（较新 clang 的符号转换告警 4 项、缺少 `unicorn` 1 项、需先完成发布构建的
  `wlm_matrix` 2 项）。
- 以上运行时行为仅在 QEMU 模拟环境中验证：启用开关与重启、原生模块在 EL1 运行、
  失败模块被隔离、断电后的异常记录、代码补丁写入、模块行、主题模块在开机时
  修改 Setup 布局后菜单正常、切回原厂外观。模块停止或故障时由 Port 写回代码字的
  路径尚未在运行时触发过。**尚未在真机上验证。**

## 已知限制

- 系统与调试 页上模块行的文字在重新进入该页时刷新。
- Fenestra 自身页面的标题布局取自菜单安装时的 Setup 布局头，之后切换主题不随之变化。
- 关机通知在关机流程任务中进行（与 C2.02 相同）；模块收到通知后若卡住，最多拖慢
  关机约 0.5 秒。

## 脱敏与边界

- 仓库只包含 UTF-8 文本源码、文档和合成夹具；不包含原厂固件、ROM、镜像、
  密钥、凭据、本机绝对路径或大二进制产物。
- 公开包不内嵌整机固件 SHA-256。需要整机身份绑定时，在本地设置
  `FENESTRA_C201_IMAGE_SHA256`；窗口前像仍逐字节校验。
- 自动化检查不连接相机、不写卡、不启动 QEMU。
- `SHA256SUMS.txt` 是早期 `v0.1.0-c98c21e` 发布二进制的历史校验清单，不作为
  当前源码构建产物。

项目材料沿用 [LICENSE](LICENSE)、[NOTICE](NOTICE) 与 [EXCEPTIONS.md](EXCEPTIONS.md)
中的许可和商业摄影例外。
