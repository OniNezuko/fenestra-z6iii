# Z6III C2.01 Item 51 C4：卡内 WAV 自定义快门声（Host 切片）

状态：Port 编译与单测通过；QEMU 中安装、开机恢复选择、PCM 载入已验证；
播放处理器字节与在真机上验收过的 shutter.wlm（2026-12-19，单拍、连拍、C15）
逐条指令一致。本 Port 构建尚未在真机扬声器上验收。

## 原生落点与播放站点

C2.01 原生自定义设定页位于 `group 2 / page 0x2ef`（页面对象 `0x453014f0`，
descriptor `0xa028d68a0`），标题文本 ID `2014 = "Camera sounds"`。原厂 6 行
依次为 `Shutter sound`（文本 ID `2372`）、`Volume`、`Type`、`Beep`（文本 ID
`2381`）、`Volume`、`Pitch`；`Type` 子页 `0x2f1` 提供 `Type A..E`，`Volume`
子页 `0x2f0` 提供 `5..1`，`Beep` 子页 `0x2f2` 提供 `On / Off (touch controls only) / Off`。

蜂鸣音命令 `Beep` 的处理器在 `0x40384700`，通过 `0x40e40b2c` 提交音型
`0x04210051` 并等待完成事件；释放处理函数 `0x40fc8cb4` 内 `0x40fc8d24` 以
`w0 = 7` 调用同一提交入口，这是快门音专用调用点，故只替换该调用点，不改
AF/蜂鸣音命令或其它 BeepPlay 调用者。

实现复用 `wav_shutter_core.c/.h` 的严格 RIFF/WAVE PCM 16-bit 解析。原生
`Camera sounds` 页被复制并在末尾加入一行 `卡内 WAV`，其子页 `0x7007` 提供
`关闭 / WAV 1..4`。卡内预设路径为 `A:\FENESTRA\SND\SHUT1.WAV` 至
`SHUT4.WAV`，选择时整文件读入并按 8–48 kHz、单/双声道、16-bit、PCM
512 KiB 与 3 s 上限校验；失败停在关闭并回退原厂声音。

播放钩子只在总开关、`wav_shutter` extension gate、有效 WAV 和已绑定 PCM
sink 同时满足时尝试自定义输出；锁忙、无 sink、解析失败或非 `sound_id=7`
都会回到原厂 `0x40e40b2c`。**EG 内未找到接收任意 PCM 的硬件播放 RPC；
当前设备构建没有绑定实际 PCM sink，因此真机仍播放原厂声音，宿主测试通过
sink 回调验证 WAV 视图确实被送到播放边界。** 这是待硬件/音频服务闭合项，
不能把宿主通过说成真实自定义声音已发声。

## 播放（2026-12-19 起）

处理器在 `src/platform/z63_c201/shutter_sound/`：两段汇编入口（`shs_entry.S`）
与 C 处理器（`shs_handler.c`，`shs.h`）。行为与在相机上验收过的 shutter.wlm
（z6iii-shutter-sound）相同，只保留 Port 用到的模式 0（关）与 4（完整播放，
连拍每张先停掉仍在播放的片段再重播）。2026-12-19 按书面行为规格重新编写
（编写者未看过旧代码），以去掉源自 z8shuttersound 的 GPL 代码；宿主测试
`tests/z63_shs_handler_host.c`（`tests.test_z63_wav_shutter` 运行它）。

- 构建时 `build_z63_card_port.py` 把这两个文件链接到 `SHS_CAVE + 0x40`
  （`SHS_CAVE = 0x417fc000`，C2.01 EG 中全零的已映射代码页），字节嵌入 Port。
- attach 时、模块启动之前，`fx_z63_wav_shutter_prepare` 用 Port 自有的
  `fx_z63_port_cave_write` / `fx_z63_port_text_word`（owner
  `FX_Z63_PORT_OWNER`，模块无法占用同一页或同一字）写入处理器，再在音频 API
  入口 `0x40e4043c`（`str x30,[sp,#-0x40]!`）与 PCM 提交入口 `0x40d28024`
  （`sub sp,sp,#0x90`）各写一条 B。处理器不能放在 Port 映像里：音频驱动从
  看不到 Port 内存的任务调用这两个函数（QEMU 中经 veneer 跳入 Port 即停机）。
- 选择 `WAV n` 时把 48 kHz 16-bit 单/双声道剪辑转成 48 kHz 立体声、最多 1.5 s，
  拷入音频池中的状态块（`0x40d32d00` 分配），处理器在原厂快门 PCM 处换成该
  剪辑：间隔 50 ms 后完整播放；连拍每帧打断仍在播放的剪辑并从头播放。
- 选择保存在 `A:\FENESTRA\SND\SHUT.CFG`（一个数字），开机恢复。
- 在 Fenestra › 系统与调试 关闭后再打开（同一次开机内）：重新挂钩并载入保存的
  声音（2026-12-19 新增；此前需要重新开机）。卡上有 `PLUGINS\shutter.wlm` 时不挂钩，
  这项检查在卡挂载后才做。
  文件以打开方式 `0x301` 写入（2026-12-19 修正）：原先的 `0x101` 能新建文件，
  但文件已存在时从菜单写不进去，之后的选择不会保存（QEMU 中确认：改为 `0x301`
  后 `SHUT.CFG` 由 1 变为 2）。
- 卡上仍有 `A:\FENESTRA\PLUGINS\shutter.wlm` 时内置功能不安装，钩子留给
  该模块：2026-12-19 之前的模块版本在发现钩子被占用时会栈溢出导致停机。
- 功能 `wav_shutter` 不再隐藏（与 `raw_precapture` 相同：provider、无独立行、
  默认开启）。

## 前像与 fail-closed

固定 C2.01 原版 EG：
`<stock-image-sha256>`
（88,830,365 字节）。构建时核对下列全部窗口与站点；`0x453014f0` 不在
stage-6 初始映射区，标 `flags=3` 延迟校验。

| Window | VA | Bytes | Flags | SHA-256 |
| --- | ---: | ---: | ---: | --- |
| `beep.command` | `0x40384700` | 176 | 0 | `fd1f1ede0a80b26976ea1a4139408e508e1e92e6f67513c97b66fcc663e82332` |
| `beep.dispatch` | `0x40e40b2c` | 152 | 0 | `f32286c98ec09b9eacaab308a1d948ccd0bdd04cfc5992a1f5dd9ef1523bbf1e` |
| `shutter.event` | `0x40fc8af0` | 464 | 0 | `a21245426bddd4bdc1da415edbb1b94c9c7f1301df8ecf31f9fda1304496fc33` |
| `shutter.play` | `0x40fc8cb4` | 160 | 0 | `1ed336b3d8f1bd76e5a1c532ca30bb20bada2d4889ab1bc1e9e80c0f91ef6def` |
| `shutter.settings` | `0x403ff308` | 52 | 0 | `e362648b0713972baa9f8da8090d92bfeaec53fe4808b68d6ca66ed60cb7b344` |
| `sound.menu.page` | `0x453014f0` | 96 | **3** | `fa76dc67042cfa0476636a89ff0e777c593db7d32cf25b8bb408e6be7440fa28` |
| `sound.menu.descriptor` | `0xa028d68a0` | 64 | 0 | `6f2eae03f18a46506b54820d77f6e447344bd87cde52cea06fe1fd1184a80951` |
| `sound.menu.header` | `0x43e36d40` | 272 | 0 | `6f46f53e770776547812fdb6547a13bd252df44d8792ca2f475ef4e2ded53ad3` |
| `sound.menu.rows` | `0x43e36e50` | 264 | 0 | `aed1ca1f4b9349f922705787840aba6eb2b0039d01fb8f5bbac94345c2c2a7e7` |
| `sound.menu.events` | `0x43e36f58` | 48 | 0 | `d3def32791507c04e2d17dca76f089a37151e56cd9a866d5781b32de21df5948` |
| `sound.menu.type_events` | `0x43e76718` | 512 | 0 | `5c5b80c1900d90f762b7fed1c9f8222bfdfd1f2aa2ce5bec25cc88f7e44dc892` |
| `sound.menu.type_rows` | `0x43e37444` | 220 | 0 | `282d11150e1334d407b4680a1bc2067346c81c6170af9f5d11e0d2885a41ee30` |
| `sound.menu.volume_desc` | `0xa028d68f0` | 64 | 0 | `a9a7877ac9727dfea097ac82569941404332c2c18fb25628b2e51fe146023d41` |
| `sound.menu.type_desc` | `0xa028d6940` | 64 | 0 | `fa1a6a93a8d231b6260698adaa9f4ff1d461010e63bb6be56ccc4ca908ee9651` |
| `sound.menu.beep_desc` | `0xa028d6990` | 64 | 0 | `3bfa806d9234ef8dd0bd259aa1e2cf05a2fd1f0c2b4cf4012f2250d0cdf5942f` |
| `sound.menu.volume_rows` | `0x43e37164` | 220 | 0 | `fd654fbda134064aeef46161322c01455d8004142eefdd6981261d5c655d93ec` |
| `sound.menu.beep_rows` | `0x43e3769c` | 132 | 0 | `f8a446192f60421da452aa0d99057902149266536e179a3332c8774a74896e40` |
| `sound.text.2014.entry` | `0x43352530` | 8 | 0 | `d2a4a226348034d8f01760cafa135603a1ec9bd915d79bfce8ec3a1bbd89faf3` |
| `sound.text.2014.string` | `0x433e5074` | 26 | 0 | `2e9b197cd7bf3a48b2b97df8e2348be2d348ddffc788d5e1a5c128eee086870c` |
| `sound.text.2372.entry` | `0x43352ac8` | 8 | 0 | `8319876b9672f39c483e3c775b7f796dfded17e83db3ecab8dfedc50894314d8` |
| `sound.text.2372.string` | `0x433e7c82` | 26 | 0 | `a175206503941dff5d17aa45f3fa67e667c034550dda5558a25c3242244abbe8` |
| `sound.text.2381.entry` | `0x43352aec` | 8 | 0 | `cb8094c9748829e7d8a6bf1e17ea58e4a66bd9dba5d21d52b6a87441519d6f36` |
| `sound.text.2381.string` | `0x433e7ce4` | 8 | 0 | `90c68ce7d8c57defcb27739c0479aa24e5e5bd293259d7459c97736edf4c3304` |

路由站点（另有上述两处由 Port 直接写入的函数入口 B）：

| Site | VA | Word | Target |
| --- | ---: | ---: | ---: |
| `shutter.play` | `0x40fc8d24` | `0x97f9df82` | `0x40e40b2c` |

复核命令：

```powershell
$py = '<local-path>'
& $py -B tests\verify_z63_wav_shutter_preimages.py `
  --original '<local-path><stock-image.bin>'
& $py -B -m unittest tests.test_z63_wav_shutter tests.test_z63_item51 tests.test_z63_fenestra_gate -v
```

## 未验证

- 本 Port 构建在真机扬声器上的输出（处理器与已验收的模块相同，但安装路径
  是新的）；静音、AF 提示音、录像音轨与音量设置下的表现。
- QEMU 不执行到快门音频调用，播放只能在真机上验证。
- 真机 FAT32/exFAT 路径读取、真实 4 个预设文件的校验与热插拔行为。
- HE/HEIF、电子快门、机械快门、电池与热条件下的真实声学验收。
