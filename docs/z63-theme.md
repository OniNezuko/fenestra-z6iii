# Z6III C2.01 内置功能：界面风格（主题）

状态：Port 编译通过；QEMU 中列出主题、切换、原厂外观、背景图主题、开机恢复、
功能开关的关闭与重新开启均已验证。**尚未在真机上验证本 Port 构建**（同一份
theme_core 以 theme.wlm 形式在真机上验收过：图标、配色、布局、背景图）。

## 来源

主题加载器来自 z6iii-theme-loader，以源码形式收入
`src/platform/z63_c201/theme/`（`theme/theme/*` 与 `theme/common/host.h`，
除许可证标记外未改动）。z6iii-theme-loader 仓库自身是 MPL-2.0；收入本仓库的这份由作者
改为与 Fenestra 相同的许可（CC BY-NC-SA 4.0 加 `EXCEPTIONS.md` 的商业摄影例外）。

- `theme_builtin_core.c`：只 `#include "theme/theme/theme_core.c"`，以放宽的警告
  选项单独编译。
- `theme_builtin.c`：Port 侧的宿主适配（卡文件、休眠、代码写入）、工作任务、菜单用的
  状态快照。
- 构建时 `build_z63_card_port.py` 的 `theme_generate()` 编译 tcave/tpal/tbg 三段处理器，
  由 `theme/theme/gen.py` 从本机原厂 EG 生成 `fw_theme.h`（固件字，不入库）和
  `tcave_blob.h`。

## 行为

- 功能 ID `theme`（目录序号 25），归在 Fenestra › 系统与调试，默认开启；Setup 菜单末尾
  新增一行 **界面风格**，打开页面 `0x7012`：
  - 卡上 `A:\FENESTRA\THEMES\*.Z6T` 的主题（最多 16 个），当前的前面有 `>`；
  - 原厂外观；
  - 重新读取 THEMES 文件夹；
  - 状态（未启动 / 等待相机界面 / 读取中 / 应用中 / 已应用 / 失败: 原因）；
  - 返回。
- 选择后回到 Setup，工作任务在约 0.1 s 内应用并把选择写入
  `A:\FENESTRA\THEME.CFG`（与 theme.wlm 同一文件、同一格式，模块用户的选择直接沿用）。
  刚返回的 Setup 画面可能还是旧配色，下一次重绘即为新主题。
- 开机：工作任务等相机界面就绪（`fx_z63_ui_ready()`，最多约 3 分钟），列出主题并应用
  保存的选择；固件表尚未稳定时（返回 -4）每 0.5 s 重试，最多 20 次。日志写入
  `A:\FENESTRA\THEME.LOG`。
- 关闭功能：回到原厂外观，**保存的选择不变**；重新开启时重新应用该选择。开机时功能处于
  关闭状态则工作任务只等待，不读卡、不改代码。
- 卡上存在 `A:\FENESTRA\PLUGINS\theme.wlm` 时内置功能不启动，由模块负责主题，避免
  两者写同一批钩子。

## 代码写入

全部经 Port 自有的写入接口（owner `FX_Z63_PORT_OWNER`，模块无法占用同一页或同一字）：

- `[0x416f6000, 0x41800000)` 内的处理器页（tbg `0x416fd000`、tcave/tpal `0x416fe000`）
  经 `fx_z63_port_cave_write`；
- 应用代码字（绘制、调色板、背景擦除等钩子）逐字经 `fx_z63_port_text_word`，带前像。

## 菜单接入要点

- Setup 行的选择事件指向页面 `0x7012`；`fx_z63_menu_navigate`（`0x403c0464` 钩子）
  只放行列出的 Port 页面，`THEME_PAGE` 已加入，否则固件不会查找该页。
- 页面按主题列表的“代”双缓冲重建，与外部模块页相同，从不改写固件正在显示的页面。
- 文字 ID `3500`–`3519`（`VIDEO_HELP_END` 与 `FX_Z63_PIXEL_TEXT_BASE` 之间）。
