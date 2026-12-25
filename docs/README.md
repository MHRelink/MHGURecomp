# MHGUXX-Relink 文档索引

> 最后整理：2026-12-25。本页是全项目文档导航；**当前实现/测试数字以本页末尾快照与各权威文档为准**，历史文档已归档到
> [`archive/`](archive/README.md)，不要按归档里的旧数字/旧计划判断现状。
> 链接检查：`python3 tools/check_docs_links.py`（当前 78 个 Markdown 文件、0 断链）。

## 1. 入门与构建

| 文档 | 内容 |
| --- | --- |
| [README.md](../README.md)（及 `README.en/zh-CN/...`） | 项目介绍、平台支持、构建/安装、鸿蒙/HarmonyOS、**Runtime Mods（RM API）总览** |
| [FAQ.md](../FAQ.md)（多语言 `FAQ.*.md`） | 常见问题（含鸿蒙手机/PC、模组、存档等） |
| [STATUS.md](STATUS.md) | 上游移植状态与工作笔记（引擎/图形/系统服务/已知问题；随上游同步） |
| [PORT-OHOS-MIGRATION.md](PORT-OHOS-MIGRATION.md) | OHOS（HarmonyOS 手机 arm64 与 PC x86_64/2in1）构建/签名/安装/验证 |
| [PARITY-ANDROID-OHOS.md](PARITY-ANDROID-OHOS.md) | Android 与 OHOS 功能对齐表 |
| [WINDOWS-CI.md](WINDOWS-CI.md)、[WINDOWS-COEXIST-TEST.md](WINDOWS-COEXIST-TEST.md) | Windows 构建/共存测试 |
| [RELEASE-V3.md](RELEASE-V3.md)、[EXIT-CODES.md](EXIT-CODES.md) | 发布说明 / 退出码 |
| [ohos/docs/PORT-VALIDATION.md](../ohos/docs/PORT-VALIDATION.md) | OHOS 真机/平台验证记录 |

## 2. Runtime Mods（RM API）

2026-12-25 起 RM 文档已合并。**日常只需要看下面这几个入口**：

| 文档 | 用途 |
| --- | --- |
| [RUNTIME-MODS-API.md](RUNTIME-MODS-API.md) | **唯一 API/规范/参考权威**：`rm.*` 宿主 API、`mhgu.*` 声明式注册层、内容目录/实例/交易元数据、武器表/图标/存档获取、模型 hooks、共享状态、原生导出、审核与发布清单、限制与边界 |
| [RUNTIME-MODS-GUIDE.md](RUNTIME-MODS-GUIDE.md) | **制作教程**：从最小 mod、F1/钩子/事件/补丁/UI、输入/网络/存档/资源，到 WASM/native、武器/风格/命中/图标/整页、调试/性能/迁移 |
| [RUNTIME-MODS-ROADMAP.md](RUNTIME-MODS-ROADMAP.md) | **路线图**：P2 原生引擎（全局装备/交易/风格/狩技/内容/音频）与 P5 开发者反馈（Windows、命中结算、模型、共享状态、独立武器） |
| [RUNTIME-MODS-STATUS.md](RUNTIME-MODS-STATUS.md) | **当前状态快照 + P2 逐轮记录**（含测试/证据/限制）；P1–P4 历史记录在 [`archive/RUNTIME-MODS-STATUS-HISTORY.md`](archive/RUNTIME-MODS-STATUS-HISTORY.md) |
| [RUNTIME-MODS-NATIVE-ABI-POLICY.md](RUNTIME-MODS-NATIVE-ABI-POLICY.md) | **Native ABI 政策**：v17 冻结、v13 兼容视图、协商/回退安全、30 项独立导出、各版本新增能力、外部 Forge/原生模组共存边界 |
| [evidence/README.md](evidence/README.md) | 实机证据索引（`evidence/registry/`、`evidence/m4-3/`、`evidence/p2/`，截图/日志/报告） |
| [`sdk/runtime-mod/examples/`](../sdk/runtime-mod/examples/) | 可运行示例：`regdemo`（武器+风格+图标+commands+gauge+setting）、`p2-panel`（自定义风格列表/获取目录页面）、`mod-weapon`、`model-shift`、`hud-panel`、`wasm-hello`、`wasm-rust`、`f1-page` 等 |

**权威顺序**：行为/API/规范以 `RUNTIME-MODS-API.md` 与 `RUNTIME-MODS-GUIDE.md` 为准；Native ABI/导出以
`RUNTIME-MODS-NATIVE-ABI-POLICY.md` 为准；测试数字与实机证据以 `RUNTIME-MODS-STATUS.md` 顶部快照、`evidence/README.md` 与 CI 为准；
`archive/` 下的旧版本文档（原 REGISTRY/TUTORIAL/MOD-SPEC/AUTHORING/REVIEW/SHARED-STATE/NATIVE-RESOURCES/SAVE-OBTAINABLE/
WEAPON-TABLES/WEAPON-ICONS/MODEL-HOOKS/M4-M5-REAL-PLAN/RUNTIME-MODS-ROADMAP.md/P5-ROADMAP）只作历史参考。

## 3. 兼容与外部模组

- [ANIME-TOON-COMPAT.md](ANIME-TOON-COMPAT.md)：Anime Toon 10.x 静态审计/共存（外部 Windows 渲染模组，不打包）
- [EDEN-BROWSER-COMPAT.md](EDEN-BROWSER-COMPAT.md)：Eden Browser 外部模组兼容说明（不打包/不内置/不自动启用）
- 外部 Native 模组/Forge 共存边界见 [RUNTIME-MODS-NATIVE-ABI-POLICY.md](RUNTIME-MODS-NATIVE-ABI-POLICY.md) 与 [RUNTIME-MODS-API.md](RUNTIME-MODS-API.md)

## 4. 平台、图形、输入与联机

| 文档 | 内容 |
| --- | --- |
| [SETTINGS_UI.md](SETTINGS_UI.md)、[TOUCH-CONTROLS.md](TOUCH-CONTROLS.md)、[GAME-ACTIONS.md](GAME-ACTIONS.md) | 设置界面/触控/按键动作 |
| [CUSTOM-DRIVERS.md](CUSTOM-DRIVERS.md) | Android 导入 Vulkan 驱动 |
| [FSR-PORT.md](FSR-PORT.md)、[HDR.md](HDR.md)、[SGSR2-PORT.md](SGSR2-PORT.md) | 超分/HDR/帧生成 |
| [FEDERATION.md](FEDERATION.md)、[FEDERATION-V3.md](FEDERATION-V3.md)、[MIDJOIN.md](MIDJOIN.md)、[CLOUD-UI-PARITY.md](CLOUD-UI-PARITY.md) | 联机/中途加入/云存档 UI |
| [ENGINE-MODULES.md](ENGINE-MODULES.md)、[PIPELINE_LIST.md](PIPELINE_LIST.md)、[SWITCH_COMPARE.md](SWITCH_COMPARE.md)、[PORT-OHOS-MIGRATION.md](PORT-OHOS-MIGRATION.md) | 引擎模块/渲染管线/与原版对照/移植记录 |

## 5. 历史归档

[archive/README.md](archive/README.md)：旧 RM 文档（原 REGISTRY/TUTORIAL/MOD-SPEC/AUTHORING/REVIEW/SHARED-STATE/NATIVE-RESOURCES/
SAVE-OBTAINABLE/WEAPON-TABLES/WEAPON-ICONS/MODEL-HOOKS/M4-M5-REAL-PLAN/RUNTIME-MODS-ROADMAP.md/P5-ROADMAP）、Phase 1/1.5/2/3/4 阶段报告、
`RUNTIME-MOD-API.md` 研究草案、`RUNTIME-MODS-VS-FORGE.md`、`RUNTIME-MODS-REPLAY-SOURCE-NOTES.md`、旧验证记录等。
归档文件保留历史内容与当时数字，不再维护。

## 6. 当前快照（2026-12-25，详见 `RUNTIME-MODS-STATUS.md`）

- **测试/CI**：`make ci` = native-abi 守卫 + `test-docs-links`（78 文件 0 断链）+ SDK/rmod_check + `test-runtime-mod` 双后端
  （LuaJIT + Lua54，**749 checks**）+ audio-pack **57 checks**；`make leak-runtime-mod` **669/0**；`tools/check_host_symbols.py`
  **30 项导出**；`rmod_check` 0/0。
- **宿主 API**：`rm.*`（钩子/事件/客机调用/guest 内存/补丁/UI 面板/HUD/整页/输入/键位/网络/ROMFS/存档/数据/共享状态/内容/实例/音频/setting）；
  LuaJIT、Lua 5.4、WASM（WAMR Fast-JIT/AOT/interp）与 native（v17）能力对齐；脚本/注入输入并入 RM input snapshot（run148）。
- **注册层 `mhgu.*`**：声明式 `weapon/style/setting/hud/audio/item/equipment/trait/effect/monster/quest/map/recipe` + `finalize`；
  全局内容 ID 占号/元数据/目录字段（`rm.content_claim/alloc/meta/get/list`，weapon_piece 0x100–0xffff、icon_slot 128–255、
  style_id 10–65535、model_id）；`obtain.box` → `data/obtain.json` → `save_custom_weapon.py` → 读档加载（run107/108）；
  全局实例表 `rm.instance_*` + `mhgu.give` + native `rm_native_instance_v1`；交易/获取元数据（obtain 摘要 + recipe + 同命名空间交叉引用校验）。
- **P2.2 风格/动作**：`style_id`、`on_damage`/`on_settle`、`art_slots`/`arts`（GU `art_capacity`/`art_compatible`/`art_ready` hooks）、
  `commands`（run148 实机）；自定义风格列表/获取目录页面 `p2-panel`（run159 F12 截图+按钮实测）；真实怪物结算 run122（on_damage 11→5）/run130（HP 2204→2201 loss=3）/run137（猎人挥砍 39→19）/run153（猎人挥砍真实 HP：95→47 → HP 2196→2149 loss=47）。
- **武器/图标/模型/音频**：武器表/自定义 stats/等级、名称覆盖、独立模型替换与 M5 模型 hooks；可见图标覆盖 详情/大预览/右侧列表/
  队伍/通用 `0x76ea38` 行/**公会卡（0x7A41A0，run139/140）**；音频 pack 工具（manifest/WAV 校验/ARC 校验/source-ARC+MCA 构建；
  内置 DSP ADPCM 编解码 `tools/mhgu_adpcm.py` + `--encode-wav` 完整 WAV→MCA→ARC，真实 15.arc 编码/解码 SNR 40.3/34.4 dB；真实 15.arc
  校验 + 重建 ARC 的 ROMFS overlay 游戏内冒烟 run151；**run152 `rm.romfs_read` 读回**证明覆盖层提供 `--encode-wav` 重建 ARC（275,504 B/原版 275,777 B））。
- **外部/历史**：PR #14（panel focus + scoped Forge companions）、PR #15（OHOS 功耗优化，`74bd3d6`）、PR #16（Android native
  应用内部暂存加载，`4f002c6`）、PR #18（按宿主平台选择原生库入口，`2c057b6`）、PR #20（Android `runtime_mods/` 自动加载 + `# off:`
  停用 + 共享 scan 快照；维护者补测试隔离提交，`cb517f4`）已合并；PR #17（作者关闭）与 #19（重复）已关闭；PR #4–#13 已合并；
  上游 0.24.0/0.24.1 已同步；外部模组（Eden/Anime Toon）不打包/不内置。
- **平台**：Windows / Linux / Android / HarmonyOS 手机（`PLATFORM=ohos`, arm64）与 HarmonyOS PC（`PLATFORM=ohos-x86_64`, 2in1 窗口+键鼠）；
  Windows CI（`windows-runtime`）构建通过；Android native 加载由贡献者真机验证（PR #16）；OHOS 真机验证记录见 `PORT-OHOS-MIGRATION.md`。
- **已知未完成/边界**：完整自定义招式风格/狩技表/换装风格列表（native/Forge 风格引擎，`custom=true` 目前拒绝）；商店/工房/
  强化/派生原生 UI 注入；装备箱/商店/工房/管理行等不走 `0x76ea38` 的剩余图标行；道具/防具/怪物/任务/地图的真实游戏表注入；
  `art_capacity`/`art_compatible`/`art_ready` 真实狩技菜单实机；真实 MCA 听感与游戏内音频播放/替换验证（无音频采集）；Windows/Android/OHOS 实机运行由项目方/贡献者验证（外部）。

## 7. 文档维护规则

- Runtime Mods 的 API/规范/参考**只维护 `RUNTIME-MODS-API.md`**，教程只维护 `RUNTIME-MODS-GUIDE.md`，路线图只维护 `RUNTIME-MODS-ROADMAP.md`，
  状态/逐轮记录只维护 `RUNTIME-MODS-STATUS.md`；不要再新增平行的 RM API 文档；旧文档如需保留请放 `archive/`。
- 新增/修改功能时更新对应权威文档 + 本文索引 + `RUNTIME-MODS-STATUS.md`；测试/计数变化同步快照与 README 对应小节。
- 链接检查：`python3 tools/check_docs_links.py`（已纳入 `make ci`）。
- 平台状态声明以代码/构建脚本/验证记录为准（例如 OHOS PC：`PLATFORM=ohos-x86_64` + `ohos/ohos-x86_64.mk` + `c7bf137`），
  README/FAQ 多语言必须同步。
