# Z6III C2.01 Item 51 第二批：N-RAW Open Gate + ProRes 422

状态：宿主编译与单元测试通过；未启动 QEMU，未连接相机，未访问 `<external-drive>`，未推送。

## 功能落点

- `视频记录 > 帧尺寸/帧速率`：当 Fenestra 总开关开启且当前文件类型为 N-RAW 时，返回原生页
  `0x118` 的克隆，保留 127 行原厂表，只给 10 个隐藏 `[FX 3:2]` 行中的可用行赋标签并接通图标/显隐。
  默认开放 6K 6048x4032 与 4K 4032x2688 的 30/25/24p；50p 仅在以
  `FENESTRA_Z63_OPEN_GATE_50P=1` 构建且通过显式资格开关后出现；60p 行不接通、保持原厂隐藏。
  总开关关闭或切到其他文件类型时返回原厂页和原厂行状态。
- 原生 i-menu 的 N-RAW 帧尺寸条带：在 17 个原厂档位后追加 6 个默认 Open Gate 档位（50p
  资格开启时追加 8 个），复用对应原厂档位的图标、标签和条件，拨盘可在原厂档位与 Open Gate
  档位间切换，标题绑定并显示 `[FX 3:2]`。
- 记录/几何：N-RAW Open Gate 选中时使用现有 `0xBB5600` 四槽预留和停止归还路径；几何计划
  `0x4105D07C` 的输出记录在原厂值匹配时改为 6K/4K 全高行数，并在 `0x4109E61C` 合成 N-RAW
  头后修正编码行数、4K 比例及 IFD `0x45` 的全幅尺寸字段。6K 高画质仍走 `0x670E00`
  可用区上限。
- `视频记录 > 视频质量 (ProRes 422)`：新增总开关控制的子页，提供 HQ/Standard/LT/Proxy；
  选中时调用现有 ProRes 服务写入文件类型/色调/档位，并启用 G4 writer 的 type、MOV sample
  description、NCTG class 和 FourCC 修正。关闭总开关会恢复捕获前设置并立即让 writer 路由
  回到原厂。Port 默认开启 writer；需要旧默认时设 `FENESTRA_Z63_PRO_RES_WRITER=0`。

## 前像与失败关闭

原始 C2.01 `<stock-image.bin>`：88,830,365 字节，SHA-256
`<stock-image-sha256>`。

`host/z63_item51_preimages.py` 固定 69 个字节窗口与 47 条指令站点；所有新增页、表、函数窗口
都以原版字节 SHA-256 固定，所有被替换的 BL/B 站点固定原始指令字、目标或链接位。运行期
`fx_card_port_preimage_check()` 在任何路由写入前核对整表，字节/标志/映射失败路径由宿主夹具覆盖
失败关闭；构建脚本还会在生成路由前核对每个站点的原始字。映射区外的窗口仍按原规则标
`flags=0x3`（当前仅 `nraw.factor` `0x45501514`）；flags 含 deferred 但缺 host-verified 位时
直接拒绝，不读取该地址。

完整机器可读校验表是 `host/z63_item51_preimages.py`，运行 `tests/verify_item51_preimages.py --json`
可生成含 69 个窗口摘要和 47 条站点字的 JSON。
其中 `frame.*`、`geom.*`、`nraw.header*`、`imenu.*`、`prores.*` 与 `stock.*` 覆盖本轮新增地址；
`0xA034826F8/0xA03482D18/0xA03483CB8` 是运行期 BSS 对象，文件里没有可哈希前像，所以每个
使用点都先核对对象指针、条带计数、图标/标签数组指针，再写入；`0xA03F0EEE0` 是运行期
当前文件类型槽，和基线 `record_session.c` 共用，无法从文件哈希，读取后会再做类型与总开关判定。

## 宿主验证

```powershell
$env:FENESTRA_Z63_ORIGINAL = '<local-path><stock-image.bin>'
python tests/verify_item51_preimages.py --original $env:FENESTRA_Z63_ORIGINAL `
  --json build/item51-preimages.json
python -B -m unittest tests.test_z63_item51 tests.test_z63_fenestra_gate `
  tests.test_z63_prores tests.test_z63_prores_writer_routes `
  tests.test_z63_services tests.test_z63_boot -v
```

本轮结果：前像 69/69 窗口、47/47 站点通过；`test_z63*` 全量 39 项宿主测试通过（其中上述
六个相关模块 16 项）；C2.01 Port 132,160 字节、
82 条路由、SHA-256 `a8840aff713696ac0dc1295c563acba84c12922a83e14df29d9ec48c1bcc9358`。

## 仍未验证

- 未运行 QEMU、卡槽/插件安装或真实相机；上述 Port 是宿主构建产物，不是真机验收。
- 未验证真实传感器的全高读出、24/25/30p 码流、6K 高画质长录、热、卡速、代理、回放和 NLE。
- 50p 只有条件代码路径，未在真机确认传感行率与数字带宽；60p 保持关闭，不是待测项。
- ProRes 四档未在硬件编码器上成片，未验证文件样本描述、机内回放、NLE 打开、码率、热与长录；
  现有 FourCC parser 运行期路由仍按基线保持不安装，避免启动期递归。
- AF/触摸坐标、实时取景 3:2 蒙版/录制边框与回放越界修复不在本轮改动内，仍需单独真机验证。
