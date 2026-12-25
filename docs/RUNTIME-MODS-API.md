# Runtime Mods API 参考（唯一权威）

> 2026-12-25 合并整理：原 `RUNTIME-MODS-REGISTRY.md`、`RUNTIME-MODS-MOD-SPEC.md`、`RUNTIME-MOD-AUTHORING.md`、`RUNTIME-MOD-REVIEW.md`、
> `RUNTIME-MODS-SHARED-STATE.md`、`RUNTIME-MODS-NATIVE-RESOURCES.md`、`RUNTIME-MODS-SAVE-OBTAINABLE.md`、`RUNTIME-MODS-WEAPON-TABLES.md`、
> `RUNTIME-MODS-WEAPON-ICONS.md`、`RUNTIME-MODS-MODEL-HOOKS.md` 已合并为本文档；原 `RUNTIME-MOD-TUTORIAL.md` 合并为
> [`RUNTIME-MODS-GUIDE.md`](RUNTIME-MODS-GUIDE.md)；路线图合并为 [`RUNTIME-MODS-ROADMAP.md`](RUNTIME-MODS-ROADMAP.md)。

## 目录

1. [Runtime Mod 作者入门（Lua / WASM / native）](#1-runtime-mod-作者入门lua--wasm--native) — 原 `RUNTIME-MOD-AUTHORING.md`
2. [Runtime Mods 注册规范：武器注册、风格注册与通用注册项](#2-runtime-mods-注册规范武器注册风格注册与通用注册项) — 原 `RUNTIME-MODS-REGISTRY.md`
3. [MHGUXX-Relink 模组制作规范（Runtime Mods）](#3-mhguxx-relink-模组制作规范runtime-mods) — 原 `RUNTIME-MODS-MOD-SPEC.md`
4. [武器基础/等级数据表与自定义数值（M4-1）— 参考模组数据 + 本机实机验证](#4-武器基础等级数据表与自定义数值m4-1-参考模组数据--本机实机验证) — 原 `RUNTIME-MODS-WEAPON-TABLES.md`
5. [M4-3 可见武器图标替换（参考 super-wzk/mhgu-mods，2026-12-24 实机通过）](#5-m4-3-可见武器图标替换参考-super-wzkmhgu-mods2026-12-24-实机通过) — 原 `RUNTIME-MODS-WEAPON-ICONS.md`
6. [M4-5 可获取：用存档把自定义武器放进装备箱/当前装备（2026-12-24 实机验证）](#6-m4-5-可获取用存档把自定义武器放进装备箱当前装备2026-12-24-实机验证) — 原 `RUNTIME-MODS-SAVE-OBTAINABLE.md`
7. [模型/骨骼/顶点缓冲钩子（M5）— 调研与实现状态](#7-模型骨骼顶点缓冲钩子m5-调研与实现状态) — 原 `RUNTIME-MODS-MODEL-HOOKS.md`
8. [Forge ↔ Runtime Mods 共享状态（opt-in，RM 侧/文件快照）](#8-forge--runtime-mods-共享状态opt-inrm-侧文件快照) — 原 `RUNTIME-MODS-SHARED-STATE.md`
9. [Optional Runtime Mods host exports: panel focus & scoped Forge companions](#9-optional-runtime-mods-host-exports-panel-focus--scoped-forge-companions) — 原 `RUNTIME-MODS-NATIVE-RESOURCES.md`
10. [Runtime Mod 审核清单与 `rmod_audit.py`（P3）](#10-runtime-mod-审核清单与-p3) — 原 `RUNTIME-MOD-REVIEW.md`

---

## 1. Runtime Mod 作者入门（Lua / WASM / native）

> **定位**：本文只做速查入门；完整分步教程见 [`./RUNTIME-MODS-GUIDE.md`](./RUNTIME-MODS-GUIDE.md)，声明式注册/规范见
> [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md) 与 [`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)，历史对比见
> [`./archive/RUNTIME-MODS-VS-FORGE.md`](./archive/RUNTIME-MODS-VS-FORGE.md)；发现重复/不一致时以 REGISTRY/ABI 政策/代码为准。
>
> 信任模型：**运行 mod = 信任 mod**（类似 MC Java 版）。没有沙箱/权限门槛；Lua 有 `pcall` 错误隔离与 3 次错误禁用（不是安全边界）；native 崩溃归因退出码 25。先看 [`./RUNTIME-MODS-STATUS.md`](./RUNTIME-MODS-STATUS.md) 与 [`RUNTIME-MODS-PHASE2.md`](./archive/RUNTIME-MODS-PHASE2.md)。

### 0. 推荐入口：声明式注册（武器 / 风格 / 通用注册项）

做自定义武器/风格时，优先用 `lib/mhgu.lua` 的注册表 API，而不是手写 `content.register_weapon` + 图标/模型/风格钩子：

```lua
local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()
mhgu.style("mymod:valor_gs", { name = "勇气大剑", base = "valor", kinds = { "gs" },
    gauge = { x = 900, y = 96, w = 150, h = 10, segments = 3, get = function() return gauge, 30 end } })
mhgu.weapon("mymod:fang", { class = "gs", base_id = 1, data_id = 0x7f20,
    stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
    icon = "icon", style = "mymod:valor_gs", obtain = { box = true } })
mhgu.finalize()
```

- 详情/规范：[`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)（参考 super-wzk/mhgu-mods、Rise-Style、Free-Transmog 等源码与 Minecraft 注册表对照；注册项清单、ID 规则、生命周期、API、限制）。
- 制作规范：[`./RUNTIME-MODS-API.md`](./RUNTIME-MODS-API.md)。
- 可运行示例：[`sdk/runtime-mod/examples/regdemo/`](../sdk/runtime-mod/examples/regdemo)（武器+风格+图标+gauge+setting；run105 实机）、
  [`examples/p2-panel/`](../sdk/runtime-mod/examples/p2-panel)（自定义风格列表/获取目录页面；run159 实机截图+点击）。
- 低层 `content.lua`/`rm.*` API 仍可用，见下文与 [`./RUNTIME-MODS-GUIDE.md`](./RUNTIME-MODS-GUIDE.md)。

### 1. 最小 Lua mod

```
runtime_mods/hello/
  mod.ini
  main.lua
```
```ini
[mod]
id = hello
name = Hello
version = 1.0.0
kind = lua
api = 1
game = 1.4.0
lua = main.lua
```
```lua
rm.setting_bool{ id='enabled', page='mods', label='Hello enabled', default=true }
local h, e = rm.hook('game.hit', rm.AROUND, 0, function(call)
    rm.call_next(call)
    rm.call_set_result(call, rm.call_result(call) + 1)
end)
if not h then error(e) end
rm.log('info', 'hello loaded')
```
把可信的 `hello/` 目录放入 `runtime_mods/`。Android 下次启动时自动加载；其他平台需先在 `runtime_mods/enabled.txt` 中单独写一行 `hello`，再重启游戏。F1 → 模组 可见行与 "运行时模组" 管理/冲突页。依赖写在 `mod.ini`：
```ini
[dependencies]
dep-lib = >=2.0.0, <3.0.0
[optional_dependencies]
extra = >=1.0.0
[conflicts]
bad-mod = >=0.1.0
```

### 2. Lua API 速查

- **F1 行**：`rm.setting_bool/int/choice/text/float/action{ id, page='mods', key, label, help, label_key, help_key, default, choices, min, max, step, fn }`；`rm.config_get_bool/int/choice/text/float(key)`。
- **入口钩子**：`rm.hook(point_or_addr, phase, priority, fn [, flags]) -> handle`，`rm.hook_remove(handle)`；phase：`rm.BEFORE`/`rm.AROUND`/`rm.AFTER`/`rm.REPLACE`；命名点：`game.update`、`game.hit`、`game.monster.apply`、`game.monster.aggro`、`game.reaction.rank`、`game.net.action`、`game.equip.lookup`；任意函数入口用 `rm.hook(addr, ...)`。
- **调用控制**（hook 回调收到整数 `call`）：`rm.call_arg(call, idx)` / `rm.call_set_arg(call, idx, v)`（0..7；4..7 为栈参数）、`rm.call_result(call)` / `rm.call_set_result(call, v)`、`rm.call_next(call)`（AROUND）、`rm.call_skip(call, value)`。
- **事件**：`rm.event(name, fn) -> handle`，`rm.event_remove(handle)`；`host.frame`、`host.settings_save`、`game.update/hit/monster.apply/monster.aggro/reaction.rank/net.action/equip.lookup`；回调收到 `{name, dt}`；`game.*` 在点执行后发出（`dt=0`）。
- **补丁**：`rm.patch_add(addr, bytes, label) -> handle`、`rm.patch_remove(handle)`；数据区叠加/冲突保留先到者/恢复；代码区（同一函数内）自动 `dispatch_interpret` 解释执行（移除后函数保持解释）。
- **客机访问**：`rm.point_addr(name)`、`rm.game_base()`、`rm.guest_read_u32/write_u32`、`rm.guest_read_bytes/write_bytes`、`rm.guest_call(addr, a0..a7)`（8 参：r0-r3+栈；仅钩子/事件/动作的游戏线程回调）、`rm.guest_scan(pattern [, start [, size]])`；**P4**：`rm.guest_alloc(size)`/`rm.guest_free(addr)`（HLE 堆 arena 复用）、`rm.guest_exec(addr, a0..a7)`（执行 `guest_alloc` 块内 ARM 代码，解释/JIT）。
- **指令级钩子**：`rm.hook_insn(addr, rm.BEFORE|rm.AFTER, priority, fn)` / `rm.insn_remove(h)` / `rm.insn_skip(call, new_pc)`；含 PC 的函数切解释器；有指令钩子时解释器 JIT 关闭（性能注意）；优先用入口/命名点。
- **自定义 UI**：`rm.ui_panel(title, function() ... end)` / `rm.ui_remove(h)`；控件 `ui_text`、`ui_button`、`ui_checkbox`、`ui_slider`、`ui_input`、`ui_select`、`ui_table`、`ui_tree`/`ui_tree_end`；**P4 自绘/资源**：`asset_read`、`ui_texture`/`ui_texture_raw`/`ui_texture_destroy`、`ui_space/rect/line/text_at/image/image_at/progress/content_w/h`；面板存在时自动捕获 overlay 输入（不打开 Forge 窗口）；`rm.ui_panel(title, fn, {hud=true,x=,y=,w=,h=})` 为只读 HUD（不捕获输入、无标题栏、固定坐标）。
- **其它**：`rm.notify(title, text)`、`rm.log(level, msg)`、`rm.mod_loaded(id)`、`rm.mod_version(id)`、`rm.api_version()`；完整列表见 [`sdk/runtime-mod/README.md`](../sdk/runtime-mod/README.md)。

### 3. WASM（`kind=wasm`，Linux 桌面 Fast-JIT / Android interp）

```ini
[mod]
id = wasm-hello
name = WASM Hello
version = 1.0.0
kind = wasm
wasm = wasm-hello.wasm
api = 1
game = 1.4.0
```
- 头文件 [`sdk/runtime-mod/wasm/rmod_wasm.h`](../sdk/runtime-mod/wasm/rmod_wasm.h)；`clang --target=wasm32 -O2 -nostdlib -Wl,--no-entry -Wl,--export=rmod_init -Wl,--export=<cb> ...`。
- import 模块 `rm`；导出 `rmod_init() -> i32`、hook `fn(i32 call_id)`、event `fn(i32 kind)`（1 host.frame、2 host.settings_save、3 game.update、4 game.hit、5 monster.apply、6 monster.aggro、7 reaction.rank、8 net.action、9 equip.lookup）、ui panel 无参 `fn()`、action 无参 `fn()`。
- 示例：[`examples/wasm-hello`](../sdk/runtime-mod/examples/wasm-hello)；当前限制：无 WASI libc、Windows/OHOS stub。
- **AOT（可选，推荐移动端/启动性能）**：`sdk/runtime-mod/fetch_wamrc.sh` 取预编译 wamrc 2.3.0；`wamrc -o mod.aot mod.wasm`（Android：`wamrc --target=aarch64 -o mod.aarch64.aot mod.wasm`）；manifest 同时给 `wasm = mod.wasm` 和 `aot_x86_64 = mod.x86_64.aot` / `aot_aarch64 = mod.aarch64.aot`（或通用 `aot`）；运行时按主机架构选 AOT，缺省回退 wasm。`rmod_check` 校验 `\0asm`/`\0aot` magic；`rmod_pack` 会把 `.aot` 一起打包。

### 4. native（`kind=native`，Linux/Windows 桌面）

- **按宿主平台选择入口库（PR #18）**：`mod.ini` 的 `[mod]` 可写 `native_<os>_<arch> = <file>`（os = `windows`/`android`/`linux`/`macos`，
  arch = `x86_64`/`aarch64`；如 `native_windows_x86_64 = example.dll`、`native_android_aarch64 = libexample.so`）。精确匹配优先且与键顺序无关；
  未声明当前平台时才回退 `native = ...`；选中的入口缺失/非法/加载失败时模组直接失败，不会回退到其他库；`rmod_check` 检查所有声明的入口
  （同目录纯文件名、1–127 字节、文件存在）；旧宿主只识别 `native`。
- 头文件 [`runtime/mod_native.h`](../runtime/mod_native.h)，导出 `rmod_init(const RmHostApi*)`、可选 `rmod_shutdown`；`RM_NATIVE_API_VERSION` 14（v6：`guest_alloc/guest_free/guest_exec`；v7：`asset_read/asset_free`、`ui_texture_*`、自绘 `ui_*`；v8：`romfs_read/romfs_exists`；v9：`input_*`、`keybind_*`、`net_*`、`ui_panel_add_ex`；v10：`save_*`、`data_*`；v11：`*_list_*` 枚举；v12：`input_sticks/touch`；v13：`save_tx_*`/`ui_page_add`；v14：`guest_call_fp`；v15：`hit_context`；v16：`shared_set/get/delete/exists`；v17：`RmHitInfo` 增 hp_confirmed/settled/positive/aggregate/pending_count/pending）（F1 六类 + locale、钩子/事件/指令钩子、调用控制、guest、补丁、UI 面板、`game_base`/`point_addr`/mod 查询）。
- 回调运行在游戏线程；native 崩溃归因 exit code 25；Lua 错误不会杀进程。

### 5. 错误、调试与打包

- 错误：Lua `pcall` 捕获；WASM trap 捕获；同一 mod 3 次错误禁用其钩子/事件/面板；管理页显示最近错误与 `kind=`。
- 调试：`rm.log('info', ...)`；F1 → 模组 → 运行时模组（冲突/失败）；进程日志 `log.txt`；native 崩溃看 backtrace 与 exit 25；解释器统计 `MHGU_INTERP_STATS=1`。
- 静态检查：`python3 sdk/runtime-mod/rmod_check.py runtime_mods/<id>`（未知 API/事件、locale 缺键、manifest/依赖、WASM magic 等）。
- 脚手架（P3）：`python3 sdk/runtime-mod/rmod_new.py my-mod --kind lua|native|wasm [--dest DIR]`；native/wasm 会生成 `build.sh`（C 与 Rust 示例：[`examples/wasm-rust`](../sdk/runtime-mod/examples/wasm-rust)）。
- 发布密钥/索引/安装（P3）：`rmod_pack.py keygen --out keys`（ed25519 密钥对）→ `pack ... --ed25519-key keys/ed25519.key` → `index repo/ --ed25519-pub keys/ed25519.pub` → `install repo/index.json my-mod --dest runtime_mods --ed25519-pub keys/ed25519.pub`（`--force` 覆盖；安装前校验 sha256/签名/rmod_check）。
- 打包/校验（P3 starter）：
  ```sh
  python3 sdk/runtime-mod/rmod_pack.py pack runtime_mods/hello -o hello.rmod
  python3 sdk/runtime-mod/rmod_pack.py verify hello.rmod
  python3 sdk/runtime-mod/rmod_pack.py keygen --out keys
  python3 sdk/runtime-mod/rmod_pack.py pack runtime_mods/hello -o hello.rmod --ed25519-key keys/ed25519.key
  python3 sdk/runtime-mod/rmod_pack.py verify hello.rmod --ed25519-pub keys/ed25519.pub
  ```
  详见 [`RUNTIME-MODS-PHASE3.md`](./archive/RUNTIME-MODS-PHASE3.md)。

---

## 2. Runtime Mods 注册规范：武器注册、风格注册与通用注册项

> 面向模组作者与后续 native/Forge 集成的设计 + 现行实现（`sdk/runtime-mod/lib/registry.lua`、`mhgu.lua`）。
> 目标：把“注册（registration）”变成**声明式、可校验、有生命周期、可组合**的模组开发入口，而不是每个模组
> 自己重复写钩子、克隆、补丁、图标、HUD 和存档流程。本文先说清楚参考模组和 Minecraft 的做法，再给出
> MHGUXX-Relink 的注册表清单、规范与 API。

### 1. 参考模组审阅结论（用户提供的源码）

#### 1.1 `super-wzk/mhgu-mods`（更新至 `92d9118`）

Rust 编写的 Forge/NRO 内容 SDK（`crates/mhgu-sdk` + `plugins/mhgu-sdk-runtime`），目前最完整的 MHGU 模组
注册体系，值得直接借鉴：

| 注册/服务 | 作用 | 关键约定 |
| --- | --- | --- |
| `WeaponRegistry` / `WPN9` | 注册独立武器类型、风格、图标、装备条目、等级、模型、商店/工房/强化/派生 | `Weapon { id, ranged, icon }`；`Style` 与武器类型绑定；`register_icon(slot, path)` 把 128–255 私有槽绑定到独立 64×64 GU TEX；`register_equipment(&Equipment, &[Level], name, desc, model)` |
| `StyleRegistry` / `StyleRegistryV4` | 注册风格、动作、控制器、规则、HUD、预载、联机回放 | `Style { id(10..65535), weapon, art_slots, actions, commands, guard, rules, ... }`；`when_ready` 回调节点；独立控制组/动作组槽位、风格 ID 写存档并联网 |
| `EquipmentManager` / `EQM1` | 装备实例、原生行/高编号原生武器、防具/护石、特效/词条模板、预设、商店/工房交易 | 全局 `EquipmentId`：`0..255` 给原生低编号行，`256..65535` 给独立武器与高编号原生武器，同号只能登记一次；模型号自动分配（`w14` 150 起，其余 200 起，防具 800 起）；`StoredWeapon` 按实例保存等级/珠子/弩配件/猎虫（V2/V3 存档） |
| `ItemRegistry` / `ITM1`、`IMS1` | 追加式自定义道具/素材、多语言名称/说明、图标、堆叠、箱/袋侧车 | 道具 ID 高编号写角色侧车；不覆盖原生行 |
| Monster / Quest / Map 注册 | 自定义怪物/变种、任务、报酬、地图、场景 | 独立物种/任务 ID 与资源归档；任务 ID `>= 10000000`；与原生回退隔离 |
| 内容编号规范（`docs/content-ids.md`） | 保护 GU 原生编号；给风格、动作、控制器、地图、任务、物种、道具、装备划段 | “保留 GU 受保护编号和已发布内容的身份”；新运行时必须能拒绝旧号段/冲突；有 `verify_*` 回归脚本 |
| 数据驱动清单 + 代码描述符 | 装备/道具/任务/地图走 JSON 清单；武器类型、风格、控制器、回调走 Rust 插件 | 清单先静态校验（字段、引用、ID、资源），插件在 `when_ready` 注册一次；SDK 无内容时完全走 GU 原生行为 |

**最新版本（`92d9118`/`57538a3`/`4914d60`/`003fd1e`）新增的、与本规范直接相关的变化：**

- **统一高编号原生武器与独立武器的装备管理**：原生武器的低编号（`≤255`）仍追加 GU 表；高编号（`256..65535`）
  与独立武器共用全局 `EquipmentId` 注册表和实例模型；同号只能登记一次；原生类别仍只用 `0..255` 的 `mNo`/派生槽；
  高编号原生武器支持自动模型号、装备箱/工房/强化/派生/名片/联机资料，以及弩改装/猎虫参数（存档 V3）。
- **图标规则**：高编号原生武器沿用 GU 同类武器图标——按类别 `7 + kind` 查 GU 图标表 `0x0162E7DC`（与原版
  `0x560C5C` 一致）；装备箱/商店/工房/强化派生列表共用查到的图集 0 槽位；独立武器沿用各自登记的图标
  （64×64 TEX，私有槽 128–255）。这解释了为什么“图标绑定武器类型”：原生/高编号原生绑定的是**类别**，
  独立类型绑定的是 `Weapon.icon`。
- **“褪色者 / 碎星大剑”独立武器示例**（`plugins/tarnished`）：自定义类型 + 3 狩技槽 + 多把独立装备 + 自定义
  动作/战技/连段 + 图标 `GUI\er_tarnished\icon` + 商店/工房/强化；注册顺序为 `equipment::register()`（特效/词条模板）→
  `register_icon` → `register(&Weapon, &Style, ...)` → 装备清单 → 交易/配方 → 动作/资源组件。
- **统一猎人攻击结算生命周期**（`4914d60`，`crates/mhgu-sdk/docs/combat.md`）：把命中/受击/部位/词条/动作事件
  收敛到统一生命周期；内容插件通过声明式规则和回调参与，而不是各自复制结算入口。提示：风格/词条类的“注册”
  应当尽量声明规则与回调，而不是直接改共享结算函数。
- 文档清理（`003fd1e`）：`docs/porting/*`、`docs/design/*`、SDK 文档成为规范入口；旧怪物接口被移除，体现
  “注册表要能演进/废弃旧入口”的 ABI 思路。

#### 1.2 `MHGU_Voice_Tools`（语音工坊 / Voice Mod Exporter）

用户提供的语音 Mod 制作工具包（Python + PySide6 + 打包的 ArcTool/AdpcmEncoder/vgmstream），面向 Windows Recomp 的**猎人语音 ARC 覆盖 Mod**，是“资源/音频包”类模组的成熟范式：

- **槽位注册表**（`exporter/core/slots_def.py`）：`SLOTS` 13 条声明（`slot_id`、`display_name`、`file`、`target_mca`、`gain_factor`、`reverb_tail_ms`）+ `ARC_PATH_PREFIX`、`TARGET_ARC=nativeNX/arc/player/com/f/vo/15.arc`、`MOD_FOLDER_NAME`、`PRESERVE_PATTERNS`（`*.sbkr`/`*.srqr`）、`PRESERVE_EXPLICIT`（`f15_12/13.mca`）。换槽位 = 改这组声明并跑 `--validate-only`，槽位/路径不散落在 UI/编码逻辑。
- **清单 + 校验**（`manifest_builder.py`）：`manifest.json` 记录 schema/package version、generator、`target_arc`、源 ARC SHA256、`entry_count`、`preserve_from_source`、`audio_spec`（48k/单声道/16bit/ADPCM）、`target_peak_ceiling_dbfs=-1.0`、`gain_authority=gain_factor`、soft_tanh limiter、`mod_folder_name`、toolchain、slots 的 WAV 探测/时长/峰值；构建前 10+ 步断言（preserve 展开非空、preserve 与 slots 互斥、target 唯一且存在、条目数一致、SHA256、WAV 格式/峰值/时长、混响尾），失败即中止并输出 `AssertionReport`。
- **确定性产物**（`build_pipeline.py`）：按源 ARC 模板替换目标 MCA，DSP→增益→软限幅→ADPCM 编码→回包→重新解析校验 preserve/条目数→vgmstream 回解校验→输出**固定时间戳/权限/跨平台一致的确定性 zip**；根为 `<MOD_FOLDER>/romfs/nativeNX/arc/player/com/f/vo/15.arc`，`_build_info/` 放 wav、manifest、build_report、解码试听 wav。
- **边界与合规**：分发包**不含游戏原始 ARC/素材/成品 Mod**；源 ARC 与录音由使用者自备；第三方工具（ArcTool MIT、vgmstream ISC、AdpcmEncoder 未附明确许可）列出来源/许可/替换方式；文档提醒换槽位需同步槽位定义、preserve、`entry_count`。
- **启示**：资源/音频类模组适合“**声明式槽位表 + manifest + 构建前断言 + 确定性打包 + 构建报告**”，不需要运行时 Lua；Runtime Mods 注册层应把这类内容作为**资源包/音频包注册项**（`audio` kind 仅校验/保留 manifest，构建仍由工具/ARC 管线完成），而不是塞进 `style/weapon`；同时保留“不改真实存档/不内置游戏文件/外部工具许可清单”的规范。

#### 1.3 `CatGrowth-RE148`（Prowler/猫成长 Native C 模组，2026-12-25 收到）

另一个作者提供的源码（`cg148117/`，310 文件、5.9 MB；**无 README/LICENSE**，仅作参考阅读，不要直接复用其代码/素材）：

- **形态**：单文件 `cat.c`（47 KB）+ 90 个 `.inc`/32 个 `.h`（`gear.h`/`styles.h`/`profile146.h`/`elements.h`/`fusion_map.h` 等）+ 178 个 Python
  脚本（资产/夹具生成 + `terrain_test`/`v19_test`/`dlc_test`/`stress`/`bench`/`barrel_stress`/`check_all` 等离线验收）+ 4 个 JSON/CSV 数据
  （`fixtures32.json`、`profile82.json`、`themes.json`、装备/地图/异常 CSV）。内容围绕猫（Prowler）等级/装备/风格/技能/FX/HUD 的完整玩法系统。
- **构建**：`build.py` 用 `zig cc -target arm-linux-gnueabihf -mcpu=cortex_a9 -marm -mfpu=vfpv3 -ffreestanding -Os` + `ld.lld -T link.ld`
  生成裸 ARM ELF，再手工拼 NRO 头/`.rodata`/`data`/`mod` 元数据与导入表（仅 `forge_onLoad/onInit/forge_mem_getMainTextAddr/
  forge_hook_create/forge_log` 等 Forge 导出），可选 `-DCAT_HUD` 编出 HUD 变体；产物 `CatGrowth/romfs/nativeNX/plugins/z_cat_growth.nro`。
  无外部 SDK/运行时，完全 Forge 插件 ABI；与 Runtime Mods 的 `RmHostApi` 不兼容。
- **可借鉴**：① 最小 Forge NRO 启动/确定性构建/可选 HUD 双变体（与 super-wzk 的 SDK 路线互补）；② 玩法逻辑用大量静态数据表 + Python 离线
  夹具/压力测试（`check_all.py`）验证，不依赖每次进游戏；③ 猫/Prowler 是当前 Runtime Mods 完全未覆盖的玩法面（无猫装备/风格注册 API），
  属 P2/P3 研究范围；④ 无 README/许可，参考价值 > 复用价值，若要吸收任何代码需先向作者确认许可。

#### 1.4 其它模组源码

- **Rise-Style Charge Blade / Switch Axe / Long Sword（Akumi-xu）**：风格（“凌光风格/崛起风格”）是**重型内容**：
  不仅是一个名字，而是一整套动作/输入派生/移动/音效/特效/狩技/替换技/设置/猎人笔记，需要 NRO 插件 + ARC 差分合并 +
  菜单/风格列表/动作表/狩技（`style.c`、`refmap`、`build_*.py`、`package_*.py` 等）。这验证了两点：
  1. **风格注册 ≠ 只写一个描述符**；完整的自定义动作/风格引擎应作为 native/Forge 能力或未来 native 风格注册表；
  2. 风格注册必须有**明确的玩家可见入口**（装备箱风格列表/狩技界面/手册）和**可卸载/恢复原生**的边界。
- **Free-Transmog**：外观预设/配色按角色保存、可扩展预设组、旧预设兼容、“卸载前先解除原生幻化”；对应
  “注册项要有持久化身份与卸载清理”。
- **Rise-Sharpness-HUD**：HUD 资源/插件覆盖；对应 HUD/资源类注册与冲突（同一 HUD 只能一个覆盖）。
- **Seikret、外观工具 12.3、LS Stride 等**：分别是坐骑/动作资源、ARC 资源/改名工具、单点钩子；说明除“内容注册”外，
  还有**资源/工具类**和**轻量钩子类**模组，不应被重型注册表强迫改造。
- **`mhgu-mod-port` SKILL**：强调“先确认范围/底包/GU 可复用项；逐招验收；保留原生回退；工具/资源/实机证据分开”；
  注册规范也应输出可验证的声明（ID、动作、资源、验收项），而非隐藏副作用。

### 2. Minecraft 模组注册表对照

Minecraft（Java 版 Forge/NeoForge/Fabric）把“注册”作为模组与游戏引擎的正式契约：

- **命名空间 `ResourceLocation` / `Identifier`**：所有注册项都有 `namespace:path`，模组默认命名空间就是 mod id；
  同名注册项不能重复注册，注册表在所有模组加载完成后冻结（`Registry` 冻结；Forge 用 `RegisterEvent` /
  `DeferredRegister`，Fabric 用 `Registry.register`）。
- **类型化注册表**：物品 `ITEM`、方块 `BLOCK`、方块实体 `BLOCK_ENTITY_TYPE`、实体 `ENTITY_TYPE`、菜单 `MENU`、
  配方序列化器/类型 `RECIPE_SERIALIZER`/`RECIPE_TYPE`、战利品表 `LOOT_TABLE`、附魔/药水/状态效果
  `ENCHANTMENT`/`POTION`/`MOB_EFFECT`、属性 `ATTRIBUTE`、粒子/声音、创造模式标签页 `CREATIVE_MODE_TAB`、
  数据包注册表（生物群系/结构/维度/画/伤害类型/结构处理器等）。
- **生命周期**：mod 构造期只登记 `DeferredRegister`；`RegisterEvent` 把延迟项填进注册表；随后 `commonSetup`/
  `FMLCommonSetupEvent` 做跨引用与运行期初始化；客户端 `clientSetup`；数据包重载（`AddReloadListenerEvent`/
  `SimpleJsonResourceReloadListener`）处理数据驱动注册表；注册表冻结后不允许再注册。
- **标签/数据生成**：`TagKey` 给注册项分组（工具类型、可生产配方、可接受附魔等）；`DataGenerator` 生成配方/战利品/
  标签/模型/语言文件；`assets/<namespace>/...`、`data/<namespace>/...` 与代码注册一一对应。
- **可组合的注册项**：一个物品通常同时登记 item、creative tab（分组）、recipe（数据）、loot table（数据）、
  语言键、模型/贴图；方块还有 block、block item、block entity、渲染类型等。模组作者只写声明，引擎负责注册/校验/
  客户端资源/网络同步。
- **创造模式标签页（“物品栏”）**：它是**分组/导航**注册，不改变物品本体身份；对应 MHGU 的商店/工房/装备箱分类、
  武器类别（GS/LS/…）与“获取方式”；应作为“获取/展示分组”声明，而不是把每件武器硬编码到某个菜单。

### 3. MHGUXX-Relink 的注册模型

MHGU 没有引擎级通用注册表，但 Runtime Mods 已有可复用宿主原语（武器 lookup 克隆、图标 sprite/descriptor、模型/骨骼、
输入、HUD/UI、设置、存档、native ABI、ARM detour）。因此采用**声明式 facade + 宿主应用器**：

```
模组 main.lua
  ├─ mhgu.style("ns:id", {...})      ─┐
  ├─ mhgu.weapon("ns:id", {...})     ─┼─> Registry (lib/registry.lua)
  ├─ mhgu.setting/hud/...            ─┘      │
  └─ mhgu.finalize()                          ▼
        ① validate/resolve（纯校验、跨引用、数字 ID 分配、聚合报错）
        ② apply（style: HUD/回调/原生 base style；weapon: content.register_weapon+图标；
                 setting/hud: rm.setting_*/rm.ui_panel；安装 game.update/game.hit 运行时钩子）
        ③ ready hooks（可安全使用已应用句柄）
        ④ freeze（之后 define 报错）
```

- **一个模组一个 Lua 状态**：当前 `registry.lua` 是 mod 本地注册表；跨模组的全局数字 ID/命名空间冲突由宿主
  （hook 优先级、`record_conflict`、patch 冲突、导出/设置 ID）兜底。未来 native 装备管理器/全局注册表落地时，
  可把同一份 `mhgu.*` 声明翻译成 native 注册；作者 API 不变。
- **失败即失败（fail fast）**：重复 ID、非法命名空间、未知字段、非法数值、未知风格引用、风格/武器类别不匹配、
  自定义动作风格（`custom=true`）等都在 `finalize()` 抛出聚合错误；模组加载失败，宿主回滚该模组。
- **模组编号即命名空间**：`mod.ini` 的 `id` 应等于命名空间（示例 `regdemo`），条目 ID 形如 `regdemo:rune_ls`。

#### 3.1 为什么是这些注册项（“常用东西都封装好”）

按“MC 注册项 → MHGU 对应物 → 宿主现状”列出应封装的清单：

| MC 概念 | MHGU 对应物 | Runtime Mods 状态 |
| --- | --- | --- |
| `ITEM` / 物品栏 tab | 武器条目 + 获取方式（箱/商店/工房/强化/派生） | **weapon 已实现**（数据/名称/等级/图标/模型/风格/obtain 元数据）；商店/工房/箱 UI 注入尚未由 Lua 宿主实现 |
| `BLOCK` / block entity | 防具系列/护石/装饰品、装备实例 | 元数据 `equipment` 已校验；native/Forge 装备管理器路线（见 super-wzk） |
| 附魔/效果/属性 | 武器/防具效果、词条、技能、风格规则 | `effect`/`trait` 元数据；Lua 侧可用 `game.hit`/`on_hit` 等回调做轻量逻辑；完整词条生命周期属 native |
| 实体/生物 | 怪物/变种、随从/坐骑外观 | `monster` 元数据；native/Forge 注册 |
| 配方/战利品表 | 商店购买、工房生产、强化、派生、素材 | `recipe` 元数据 + `weapon.obtain`；**`obtain.box` 已接最小闭环**（manifest → `save_custom_weapon.py --manifest` → 存档副本读档即加载，run108）；商店/工房/强化派生 UI 注入属 native（super-wzk `trade::register_*` 路线） |
| 创造模式标签页 | 武器类别/商店分类/装备箱顺序 | weapon 的 `class/kind`、`sort_id`、`obtain` 元数据；分类菜单注入属 native |
| 数据包/标签 | 任务/地图/素材池/风格适用类别 | `quest`/`map` 元数据；`style.kinds`/`style.weapons` 即过滤标签 |
| 语言文件 | 武器/风格/设置/手册的多语言名称与说明 | `locale` 表 `{zh,en,ja,...}` + `mhgu.locale` 选择；`setting` 支持 `label_key/help_key`；游戏内语言表 native 路线 |
| 资源包/模型/贴图 | 64×64 图标 TEX、模型 ARC、romfs overlay | weapon 的 `icon`（自动规范化 + 私有 descriptor 绑定）与 `model_id/patches`；资产放 `romfs/nativeNX/...` |
| 配置 | F1 设置行/按键/选项持久化 | **setting 已实现**（自动调 `rm.setting_*`，配置写 `runtime_mods/<id>/config.ini`） |
| HUD/UI | 风格槽 HUD、自定义覆盖层、页面 | **style.gauge / hud 已实现**（`rm.ui_panel` HUD）；`ui_page` 仍可直接用 `rm.*` |
| 注册事件/生命周期 | `define → finalize → ready → frozen` | **已实现**；`on_ready` 在宿主应用之后执行 |
| 数据驱动清单（JSON/RON） | 武器/风格/装备/交易/任务数据 | 规划：`mhgu` 可读取 `data/*.json` 并转成同一注册项；当前先 Lua 声明 |
| 资源包/音频包（ARC overlay） | 语音槽位、BGM/SE、模型/贴图 ARC 覆盖 | **`audio` kind 已实现**（槽位/目标/preserve/音频规格校验与 manifest 声明；实际 MCA/ARC 编码由 Voice Tools/ArcTool 等工具完成）；`asset` 元数据；资源包通常是无 `mod.ini` 的 `mods/<name>/romfs/...` overlay |

**实现优先级（本仓库落地策略）**

- **P0（已做，Lua 宿主可用）**：`weapon`、`style`（原生基础风格 + 元数据 + gauge + commands + 回调）、`setting`、
  `hud`、`locale`/文本解析、`icon` 自动绑定、`command`、`recipe/item/...` 元数据校验与保留。
- **P1（下一步，需要宿主扩展）**：装备箱/商店/工房/强化/派生 UI 注入（`trade::register_*` 等价物）、保存式“进入装备箱”、
  道具/素材注册、游戏语言表写入、武器列表/网格图标全覆盖（M4-3 剩余列表项）。
- **P2（native ABI / Forge 风格引擎）**：完整自定义风格（动作/运动/控制器/联机回放/狩技表/风格列表）、
  自定义怪物/任务/地图、词条生命周期、装备实例管理器。`super-wzk/mhgu-mods` 是 P2 的直接参考实现。

### 4. 注册规范（模组作者必须遵守）

1. **命名空间 ID**：`<mod-id>:<path>`，小写；`mod-id` = `mod.ini` 的 `id`；`path` 用 `[a-z0-9_./-]`；
   长度 ≤96；发布后不要改 ID（存档/联机/引用会断）。同 kind 内 ID 唯一；重复注册直接失败。
2. **数字 ID**：
   - 自定义武器行 `data_id`（piece id）：`0x100..0xffff`，必须 ≠ `base_id`（`0..255` 保留给 GU 原生行；与 super-wzk
     新版全局 `EquipmentId` 256–65535 对齐）。显式 `data_id` 通过宿主 `rm.content_claim("weapon_piece", id)` 全局占号，
     与其它模组（或本模组另一注册项）冲突时 `finalize()` 报 `already claimed by mod <id>`；省略时由
     `rm.content_alloc("weapon_piece", 0x7f00, 0x7fff)` 跨模组分配最低空闲号。模组失败/卸载/shutdown 时宿主自动释放占号。
   - 风格：Lua 层用命名空间字符串；GU 原生风格索引 `0..5`（guild/striker/alchemy/aerial/adept/valor）；
     自定义风格数字 ID `10..65535` 属 native 风格引擎保留段（`rm.content_claim("style_id", ...)` 已支持占号，Lua 层
     `custom=true` 会明确拒绝并提示）。
   - 图标：每模组用独立 64×64 TEX 路径 `GUI\<namespace>\<name>`（放 `romfs/nativeNX/GUI/<namespace>/<name>.tex`）；
     带 `icon` 的武器自动通过 `rm.content_alloc("icon_slot", 128, 255)` 占用一个私有 64×64 槽（也可显式
     `icon_slot = 128..255` 占号），跨模组冲突/耗尽在 `finalize()` 报错；当前 Lua 绑定仍按 TEX 路径/descriptor 工作，
     `icon_slot` 同时为后续 native 图标表注册保留身份。
   - 狩技/动作/控制器/任务/物种/道具编号：保留给 native/Forge 注册表；Lua 层元数据不得伪装成已生效 ID。
3. **资产布局**：`mod.ini`、`main.lua`、`lib/{content,registry,mhgu}.lua`（整目录复制）、`assets/`（自定义 UI 贴图 PNG）、
   `romfs/nativeNX/...`（图标 TEX、模型/ARC overlay）；不要内置/打包 Eden Browser、Anime Toon 等外部模组。
4. **性能与副作用**：`finalize()` 之前只声明、不写 guest 内存/不装钩子；`apply` 由注册表统一做；模组失败时宿主回滚。
   回调不要阻塞；背包/存档修改一律用托管 patch/API，并使用存档副本验证。
5. **兼容与降级**：不破坏 `RmHostApi` v17、`RmHookFn`、`RmUiOps`；新宿主能力用独立导出或 Lua 内部实现；未知/缺失
   原生数据时回退原版行为；风格 `base` 原生索引越界/未知会校验失败，`apply=false` 可只做元数据/回调。
6. **文档/测试/证据同步**：每个注册项变更同时更新 README/本文档、示例、`rmod_check`、无头测试（`tests/test_runtime_mod.c`
   的 `registry-test`/`registry-bad`）与实机日志/截图（save 副本；`docs/evidence/`）。

### 5. API 速查（`lib/mhgu.lua`）

```lua
local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()   -- loads lib/content.lua + lib/registry.lua
```

#### 5.1 `mhgu.style(id, def)`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `name` | string / locale 表 | 必填；HUD/手册/日志显示 |
| `description` / `manual` | string / locale 表 | 说明/操作手册；`mhgu.manual(id)` 可读取并附命令列表 |
| `base` | `"guild"|"striker"|"alchemy"|"aerial"|"adept"|"valor"` 或 0–5 | 原生 GU 风格索引；装备该风格武器时写入 hunter record `+0x4d9`（托管 patch），卸下/换武器自动恢复 |
| `apply` | bool（默认 `base~=nil`） | `false` = 只做元数据/回调/HUD，不改原生风格字节 |
| `kinds` | 数组（kind 7–21 或别名） | 风格允许的武器类别；武器 `style` 绑定与 `style.weapons` 都校验 |
| `weapons` | 数组（武器 ID） | 额外/显式绑定武器（与 weapon.style 可同时用；冲突会报错） |
| `style_id` | 10..65535 | 可选：全局自定义风格数字 ID（GU 原生 0..5；省略时自动从 10 分配，跨模组占号）；写入 `style_id` 全局元数据 |
| `art_slots` / `arts` | 0–3 / 数组 | **`art_slots` 实际应用**：激活风格时经 `rm.hook(0x4778AC, AFTER)` 覆写 GU `art_capacity(manager,style)`；`art_slots=0` 时经 `rm.hook(0x4A26C8, AFTER)` 禁用 `art_ready(actor,slot)`；**`arts` 为数字狩技 ID 数组**（0..65535），非空时经 `rm.hook(0x477848, AFTER)` 覆写 `art_compatible(manager,weapon,art)`：仅列表内 ID 兼容（1），其余 0；空/未设保留原值。狩技表写入/风格列表/换装菜单仍属 native |
| `gauge` | `{x,y,w,h,segments=1..8,get=function() return cur,max[,segs] end,label,visible,color,bg,gap}` | 自动创建 `rm.ui_panel(..., {hud=true})` 分段 HUD；`get` 每帧绘制时调用 |
| `commands` | `{ {id,buttons={"Pad X",...},handler=function(ctx),when=function(ctx),hold=false} }` | 每个游戏帧检测按键（默认 `input_pressed` 边沿；`hold=true` 用 `input_down`）；匹配则调用 `handler(ctx)`。`host_input_scripted_held` 把 `MHGU_CONTROL`/`MHGU_INPUT` 注入的 Pad 按键并入 RM input snapshot（run148 实机：两次 `X 6` → 两次 `command Pad X fired`）；无头 `test_mhgu_commands` 验证物理快照与脚本注入两条路径的边沿触发/释放/原 `game.update` 仍执行 |
| `on_frame` / `on_hit` / `on_equip` / `on_unequip` | function(ctx[, call]) | `on_frame` 每帧激活时；`on_hit` 为 `game.hit` AFTER 回调（可读 `ctx`/call 修改结果）；`on_equip/unequip` 在武器切换时 |
| `on_damage` / `on_settle` | function(ctx, call) | P2：`on_damage` 在 `game.hit.damage` BEFORE（args `enemy, part, damage, kind`，用 `rm.call_set_arg(call, 2, n)` 真正改写该次伤害）；`on_settle` 在 `game.hit.settle` AFTER（HP 已应用，用 `rm.hit_context()` 读 hp_before/after/loss）；仅激活风格生效 |
| `custom` | 禁止 | 若 `true` 明确报错：自定义招式风格需 native/Forge 风格引擎（Rise-Style/super-wzk 路线） |

`ctx` 字段：`frame, player, weapon, style, style_id, weapon_id, content, pressed(name), down(name), sticks(), frame_name()`。

#### 5.2 `mhgu.weapon(id, def)`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `name` | string / locale 表 | 必填；原生名称覆盖（vtable+0xbc AFTER hook，已验证） |
| `description` | string / locale 表 | 元数据（`mhgu.description(id)`）；原生说明覆盖待 native/后续（见限制） |
| `kind` / `class` | 7–21 / 0–14 或别名 `gs,ls,hbg,lbg,gl,bow,cb` | 必填其一；`kind = 7 + class`（class 5 保留）；别名仅列已验证项；其余用数字 |
| `base_id` | 1..65535（默认 1） | 克隆的底装 ID（同 kind）；高层显示/模型/图标以克隆为准 |
| `data_id` / `piece_id` | 1..65535 | 自定义行号；省略则从 `0x7f00` 自动分配；必须 ≠ base_id |
| `stats` / `levels` | 表 / 表数组 | 单 `stats` 按 base 等级数重复（GS/kind7 修复）；显式 `levels` 按给定行；可用键：`attack, defense, affinity, slots, kire_type, kire_level, element_value, element_value2, arc_shot`（范围校验） |
| `icon` | string | `"icon"` → `GUI\<namespace>\icon`；或完整 nativeNX 无扩展名路径；64×64 TEX 放 `romfs/nativeNX/...`；自动安装详情/大预览/列表/队伍图标钩子，并自动占用一个 128–255 私有图标槽 |
| `icon_slot` | 128..255 | 可选：显式声明私有图标槽；省略且带 `icon` 时自动分配；冲突/耗尽在 `finalize()` 报错 |
| `model_id` | 0..65535 | 替换 entry+0x08 模型号（已有模型） |
| `patches` | 数组 `{offset, u32/u16/u8/bytes}` | 克隆后的额外数据补丁 |
| `layout` / `slot_size` / `size` | `"auto"|"direct"|"slot"` / 4..64 / 字节 | 覆盖底装 lookup 布局/克隆大小（默认 auto/8/0x200） |
| `style` | 风格 ID | 绑定风格；必须在同模组内已注册（或先定义）；类别需匹配 |
| `obtain` | `{box=true, shop={...}, forge={...}, upgrade={...}, derive={...}}` | 获取方式元数据；当前宿主交易/箱 UI 尚未消费（native 路线），存档可获取仍用 `scripts/real/save_custom_weapon.py` |
| `hooks` | `{on_equip=fn(ctx), on_unequip=fn(ctx)}` | 武器级回调（与 style 回调同时可用） |
| `rarity/price/sort_id/element/element2/slots/max_level/notes` | 元数据 | 供后续交易/UI/native 注册消费 |
| `locale` | 表 | 文本备选（也可直接写 `{zh=...,en=...}`） |

返回注册项 entry（`entry.id`, `entry.def`, `entry.values.{piece_id,kind,base_id,icon}`, `entry.reg`（finalize 后））。

#### 5.3 `mhgu.setting(id, def)` / `mhgu.hud(id, def)`

- `setting`：`type` = `bool|int|float|text|choice|action`；`page`（默认 `"mods"`）、`key`、`label`、`help`、`default`、
  `min/max/step`、`choices`、`fn`（action）、`label_key/help_key`；`finalize()` 时自动调用对应 `rm.setting_*`。
- `hud`：`draw(ctx)` 必填（在 `rm.ui_panel` HUD 内用 `rm.ui_*` 画）；`x,y,w,h`、`label`、`visible`。

#### 5.3.2 `mhgu.audio(id, def)`（语音/音频资源包 manifest，元数据注册）

```lua
mhgu.audio("mymod:voice_f15", {
    name = "女性15号语音",
    target_arc = "nativeNX/arc/player/com/f/vo/15.arc",
    mod_folder = "Female15-MyVoice",
    slots = {
        { id = "00", file = "00.wav", target = "sound/se/pl/vo/f15/wav/f15_00.mca", gain_factor = 8 },
        { id = "05rev", file = "05rev.wav", target = "sound/se/pl/vo/f15/wav/f15_05rev.mca",
          gain_factor = 4, reverb_tail_ms = 650 },
    },
    preserve_patterns = { "*.sbkr", "*.srqr" },
    preserve = { "sound/se/pl/vo/f15/wav/f15_12.mca" },
    audio_spec = { sample_rate = 48000, channels = 1, bit_depth = 16 },
})
```

- 校验（`finalize()`）：`target_arc` 相对路径、`mod_folder` 单级名、slots 非空且 `id`/`target` 不重复、`preserve` 不与 slot target 重叠、`gain_factor/gain > 0`、`reverb_tail_ms >= 0`、`audio_spec` 正数。
- **声明 → 离线构建（P2.4）**：`finalize()` 写 `<runtime_mods>/<mod>/data/audio.json`（`mhgu: wrote audio manifest ...`）；`tools/audio_pack.py`
  读取该 manifest：`--wav-dir` 校验每个槽 WAV（48kHz/单声道/16-bit PCM/峰值 ≤ -1.0 dBFS/非空）；ARC 支持三种模式：
  * `--arc FILE`：校验/打包外部工具（Voice Tools/ArcTool）预构建的目标 ARC；
  * `--source-arc FILE --mca-dir DIR`：复制源 ARC，按槽把 `<wav 同名>.mca`（外部编码器预编码）替换进对应 `target` 条目（zlib 压缩）；
  * `--source-arc FILE --wav-dir DIR --encode-wav`：**内置 DSP ADPCM 编码**（`tools/mhgu_adpcm.py`，GC/Switch DSP ADPCM：0xD8 头 +
    8 字节/14 采样；以源 ARC 对应 target 的 0xD8 字节头为模板；标准 8 组预测系数），把每个槽 WAV 编成 MCA 后替换 target；无需外部
    `AdpcmEncoder.exe`。`--mca-dir` 与 `--encode-wav` 互斥，`--encode-wav` 需 `--source-arc` 与 `--wav-dir`。
  preserve/preserve_patterns 条目保持不变，校验条目数/替换结果，生成新 ARC（不原地改源 ARC）；`--out-dir` 写
  `_build_info/<target>.arc`（供检查）并打包确定性 zip（固定时间戳/权限/跨平台，条目 `<mod_folder>/romfs/<target_arc>`）+
  `_build_info/build_report.json`（arc source/output sha256、replaced、zip sha256、逐槽 WAV/MCA 信息、`encoded`/`samples`、errors/warnings）；
  两次构建字节一致。
  ARC parse/build 在 `tools/arc_archive.py`（改自 MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze；`tools/licenses/ArcTool-LICENSE.txt`）；
  MCA 编解码在 `tools/mhgu_adpcm.py`（参考 super-wzk/mhgu-mods 的 DSP ADPCM 算法，MIT，(c) 2026 super-wzk and mhgu-mods contributors；
  `tools/licenses/super-wzk-LICENSE.txt`）。
- 资源包作为 overlay 安装到 `mods/<mod_folder>/romfs/nativeNX/...`（不要求 `mod.ini`，与 Runtime Mods 的 `mod.ini` 运行时代码模组区分）。
- **真实数据校验（2026-12-25）**：本机 `build/data/romfs/nativeNX/arc/player/com/f/vo/15.arc`（275,777 B / 17 条目，本地 dump 不入库）经
  `scripts/real/audio_pack_real15_check.py` 验证：
  * 预编码 MCA 模式（`--source-arc 15.arc --mca-dir`：真实 f15_01 体作为 00、f15_05rev 作为自身）：输出 ARC 保持 17 条目（两个同名
    `snd_pl_vo_f15` 条目也保留）、f15_12/13 与 `*snd_pl_vo_f15*` preserve 体不变、00 被替换为 01 体、两次构建 zip 字节一致。
  * **完整 WAV→MCA→ARC**：把真实 f15_00/f15_05rev 解码为 WAV（`mhgu_adpcm.decode`，28805 samples 等）→ `--encode-wav`（以真实 target
    0xD8 头为模板）→ 重建 ARC（17 条目、preserve 不变、确定性 zip）→ 再解码重建后的 target，与源解码 WAV 的 SNR 为 **40.3 / 34.4 dB**。
  * 证据 `docs/evidence/p2/audio-pack-real15-report.txt`。（真实 15.arc 的条目名用反斜杠 `sound\se\...`，与示例 manifest 的 `/` 写法均按原样匹配。）
  * **未验证**：编码后音频的实际听感与游戏内音频播放/替换效果（无音频采集）；内置编码器 SNR 验证的是“解码→编码→解码”与源 WAV 的
    波形误差，不替代人耳/实机音频验收。
- **游戏内 overlay 冒烟（run151）**：把上述 zip 的 `Female15-RealCheck/romfs/nativeNX/arc/player/com/f/vo/15.arc` 放进 `mods/voice15-check/romfs/`
  （加空 Lua 主文件）；启动日志显示 `[romfs] mod .../voice15-check/romfs: 1 files found ... applying them` 与
  `1 files in 0.0 s (1 archive(s) checked against the game's, 0 merged)`，游戏正常进标题/读档/进任务（`regdemo-save: local piece...`）无报错；
  证据 `docs/evidence/p2/run151-voice-overlay-real.txt`。**未验证**：具体音频播放/替换听感（无音频采集，且 "0 merged" 的确切合并语义未深究）、
  未跑完整语音触发；仅证明 ROMFS overlay 管理器读取并校验了我们的重建 ARC、游戏带该 overlay 正常运行。
- **overlay 读回校验（run152）**：把 `--encode-wav` 重建的 15.arc（275,504 B，sha256 `24faebf3…fbf`）放入 `mods/voice15-check/romfs/`，
  模组在首个 `game.update` 里 `rm.romfs_read('app:/nativeNX/arc/player/com/f/vo/15.arc')`：返回 `len=275504`、头 `4152430011001100`、
  4KB 校验 `3417867375`，与 Python 计算的重建 ARC 完全一致（原版 15.arc 为 275,777 B）→ 游戏 RomFS 覆盖层确实提供我们重建的 ARC。
  证据 `docs/evidence/p2/run152-voice15-romfsread-real.txt`。仍**未验证**音频解码播放/人耳听感。
- 测试：`tests/test_audio_pack.py`（**57 checks**，`make test-audio-pack` 已入 `make ci`）覆盖合法构建、确定性 zip、峰值/采样率/缺文件、
  重复 target/preserve 重叠/`..` 路径/多级 mod_folder/非正 gain、manifest-only、缺 arc、ARC 解析/匹配（含合成 ARC：slot 缺失、
  preserve 缺失、pattern 无匹配、坏 magic）、source-ARC + MCA 替换构建（替换字节/preserve 不变/源 ARC 不变/条目数/确定性/缺/空 MCA/
  `--mca-dir` 无 source/互斥参数）、DSP ADPCM 合成正弦编解码（SNR > 30 dB/填充长度/头字段/模板头/短 MCA 拒绝）、
  source-ARC + `--encode-wav` 构建（模板头、编码体长度、解码回 SNR > 25 dB、preserve 不变、确定性、缺 source/wav/参数互斥、CLI）；
  无头 `test_mhgu_registry` 还断言 `data/audio.json` 含 target_arc/槽 target/preserve_patterns。
- 参考：`MHGU_Voice_Tools/exporter/core/{slots_def,manifest_builder,build_pipeline}.py`。

#### 5.3.1 宿主全局内容 ID：`rm.content_claim` / `rm.content_alloc`

```lua
rm.content_claim(kind, id)              -- true，或 nil, err（已被其他/本模组占用、越界）
rm.content_alloc(kind, first, last)     -- 最低空闲 id，或 nil, err（区间耗尽/非法）
```

- `kind`：`weapon_piece`/`weapon`（0x100..0xffff）、`icon_slot`/`icon`（128..255）、`style_id`/`style`（10..65535）、
  `model_id`/`model`（0..65535）；P2.3 内容目录：`item`、`equipment`、`trait`/`effect`、`monster`、`quest`、`map`、`recipe`
  （各自 0x100..0xffff，按 kind 独立命名空间；`mhgu` 自动段 0x7000..0x7fff）。
- 占号表由宿主 `RmHost` 维护（`runtime_mod.c`：`RmClaim`），同一 ID 对任何模组（包括同一模组）只允许一次；模组
  `rollback_mod`/卸载/shutdown 时自动释放（`rm_host_claims_release`）。`mhgu.weapon` 的 `data_id`/`icon_slot` 自动使用它；
  低层 `content.register_weapon` 仍不强制占号（保持旧行为）。旧宿主没有这两个函数时 `mhgu` 回退到模组内分配器。
- 测试：`tests/test_runtime_mod.c::test_mhgu_content_ids` 覆盖跨模组显式冲突报错（`... 0x7f40 already claimed by mod
  registry-id-a`）、卸载后释放、跨模组自动分配（0x7f00/0x7f01）、重载后重用；无头 `make ci` 730 checks、leak 650/0。

#### 5.3.3 全局内容元数据（P2，跨模组）：`rm.content_meta` / `rm.content_meta_get` / `rm.content_list`

```lua
rm.content_meta(kind, id, json)          -- true | nil, err；要求该 ID 已由本模组 claim
rm.content_meta_get(kind, id)            -- json, owner_mod_id | nil
rm.content_list(kind)                    -- { {id=..., owner=..., meta=...}, ... }（只列带 metadata 的已占号项）
```

- 宿主 `RmClaim` 的 `json` 字段保存归属模组的 JSON 描述（≤8192B）；跨模组/跨 Lua 状态可查，用于原生注册表/交易/UI/其他模组解析
  其他模组注册的内容；模组回滚/卸载/shutdown 自动释放（`rm_host_claims_release`）。
- `mhgu` 对每个武器在 `finalize()` 后自动写 `weapon_piece` 元数据：
  `{"id":"<ns:path>","name":"...","piece_id":N,"kind":K,"base_id":B,"icon_slot":S|null,"style":"<style id>"|null,"obtain_box":true|false,"box_level":L}`；
  日志 `mhgu: content meta set for weapon_piece 0x...`。
- 无头 `test_mhgu_content_meta`：`registry-id-a` 注册 0x7f40 后，`registry-meta-reader` 只读 `content_meta_get`/`content_list` 得到
  `ok n=1 owner=registry-id-a` + JSON（含 `"piece_id":32576`）；卸载后 reader 单独加载得到 `bad n=0 owner=nil meta=nil`；
  `registry-test` 再验证 `style_id` 元数据 `{"id":"regtest:valor","name":"Valor Test","style_id":10,"base":5,"art_slots":3,
  "arts":[],"kinds":[7],"custom":false}`；`make ci` **730 checks**、leak **650/0**。这是 P2.1 全局装备/内容注册表的“跨模组元数据”基础。
- 风格也走全局数字 ID（`style_id` 10..65535，自动/显式经 `content_claim`；P2.2 基础）：`mhgu.style{style_id=...}` 分配/占号并写
  `style_id` 元数据（id/name/style_id/base/art_slots/arts/kinds/custom），供后续 native 风格引擎/菜单/其他模组解析。
- P2.2 结算回调：`style.on_damage(ctx, call)`（`game.hit.damage` BEFORE，可 `call_set_arg(call,2,n)` 改写伤害）与
  `style.on_settle(ctx, call)`（`game.hit.settle` AFTER，读 `rm.hit_context()`）；无头 `test_mhgu_on_damage_settle`：
  原始伤害 100 经 on_damage 改 50 → `game.hit.damage` 累计 50 → `game.hit.settle` 扣 HP 100→50，on_settle 标记触发。
- P2.2 `art_slots` 实际应用：`install_runtime_hooks` 在存在带 `art_slots` 的风格时注册
  `rm.hook(0x4778AC, rm.AFTER)`（GU `art_capacity(manager, style)`，对应 super-wzk 偏移 `0x2778AC`）；激活风格时
  `call_set_result(art_slots)`，未激活/未设该字段保留原值。无头 `test_mhgu_art_capacity`：未激活返回原值 `0xABCD`（dispatch stub），
  激活（`art_slots=2`）返回 2，卸载后不再覆写；`make ci` **730 checks** 双后端、leak **650/0**。
  **实机验证（任务 404 + `MHGU_START_AREA=4` + `MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1`，存档副本 0x7f31）**：
  - run122：`on_damage raw=11 -> 5`、`on_hit result=0`、`on_settle` 触发（探针当时误写无参 `rm.hit_context()` → hp 字段 nil）；
    怪物 HP `2204→2199`（实际扣 5）→ 证明 `call_set_arg(call,2,n)` 改写进入真实结算；证据 `docs/evidence/p2/run122-ondamage-real.txt`。
  - run130（探针修正为 `rm.hit_context(call)`）：`on_damage raw=6 -> 3`、`on_hit result=1`、`on_settle hp_before=2204 hp_after=2201
    loss=3`，`keephp HP 2201/2204` → **真实 HP 前后值/损失全部对上**；证据 `docs/evidence/p2/run130-onsettle-real.txt`。
  - **猎人自身挥砍实机（run137）**：探针改为 `base="guild", apply=false`（之前 `base="valor", apply=true` 时 X 拔刀是 Valor 的 Guard Point，
    不造成伤害，故 run128/129 的 X 未命中）；任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED` + `PLCOLL=1`：
    `[plcoll] hit: attack 0c0f6e00` → `on_damage raw=39 -> 19` → `[dummy] hit: part 3, damage 19, kind 1` → `on_hit result=0` →
    `on_settle hp_before=2203 hp_after=2202 loss=1`（DUMMY 模式固定每击只扣 1 HP、用于耐久，实际 HP 账本以 run130 的 SUMMON 为准）；
    证据 `docs/evidence/p2/run137-hunter-hit-real.txt`。run122/run130 的命中（hate `pal` 高、damage 6/11）则来自随从/非玩家挥砍，
    走同一真实 `game.hit`/`game.hit.damage`/`game.hit.settle` 链路。
  - **真实 HP 账本（run153，猎人自身挥砍 + SUMMON/KEEPHP，无 DUMMY）**：`MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240
    MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1`；`base="guild", apply=false`；连续 X 拔出攻击：`[plcoll] hit: attack 0c1067f0` →
    `on_damage raw=95 -> 47` → `on_settle hp_before=2196 hp_after=2149 loss=47`（`keephp: HP 2149/2204`）；下一次 `raw=95 -> 47`、
    `HP 2140→2093 loss=47`；`raw=72 -> 36`、`HP 2086→2050 loss=36` → **猎人自身挥砍的改伤进入真实 HP 结算，前后值与损失完全一致**；
    证据 `docs/evidence/p2/run153-hunter-hit-keepreal.txt`。run137（DUMMY 模式）的 HP loss=1 只是 DUMMY 保耐久行为。
  - `rm.hit_context(call)` 必须传 call 句柄；`art_capacity`/`art_compatible`/`art_ready` 在真实装备/狩技菜单中的表现尚未实机确认（当前暂停菜单无狩技入口）。
- P2.2 输入/命令：`host_input_scripted_held` 将控制文件/`MHGU_INPUT` 的 Pad 按键并入 RM input snapshot（`runtime_mods_frame` 去重合并）；
  实机 run148（`examples/regdemo`，`QUICKHUNT=101`）：两次 `X 6` 各触发一次 `regdemo: command Pad X fired, style=regdemo:valor_ls`
  （`docs/evidence/p2/run148-command-padx-real.txt`）；无头 `test_mhgu_commands` 同时覆盖物理快照与脚本注入边沿（730 checks/628 leak）。
- P2.2 `arts` 列表应用：非空数字 `arts` 数组时注册 `rm.hook(0x477848, rm.AFTER)`（GU `art_compatible(manager, weapon, art)`，对应 super-wzk
  偏移 `0x277848`），激活风格仅允许列表内 art ID；`art_slots=0` 时注册 `rm.hook(0x4A26C8, rm.AFTER)`（`art_ready(actor,slot)`）返回 0；
  无列表/未配 0 时保留原值。无头 `test_mhgu_arts_list`：`arts={100,200}` 时 100/200→1、150→0；`art_slots=0` 时 ready→0；卸载后不再覆写；
  `make ci` **730 checks** 双后端、leak **650/0**。

#### 5.3.4 P2.3 内容目录 ID：`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe`

- `mhgu.item()/equipment()/effect()/trait()/monster()/quest()/map()/recipe()` 现在除校验/保留元数据外，还会：
  - 为每个条目分配/占号 `content_id`（显式 `content_id=0x100..0xffff` 经 `content_claim` 全局占号；省略时从 `0x7000` 起按 kind
    自动分配；`trait`/`effect` 共用 trait 命名空间；每 kind 独立命名空间）；
  - 写对应 `content_meta`：`{"id":"ns:path","name":"...","kind":"item|equipment|...","content_id":N[, "recipe_kind":"shop",
    "item":"<id>","target":"<id>","materials":[...]][, catalog 字段]}`；`rm.content_list(kind)` 可跨模组枚举；卸载自动释放。
- **目录字段校验/导出**（`validate_meta_fields`）：数值字段 `base_id` 0..65535、`rarity`/`grade`/`rank` 0..10、`price` 0..99999999、
  `slots` 0..3、`level` 0..32、`defense`/`attack` 0..9999、`duration` 0..999999、`count`/`stack` 1..9999；字符串字段 `category`/`slot`/
  `kind`/`size`；校验通过后按原字段名写入 `content_meta`（供交易/UI/其他模组解析；如 item `category/price/stack`、equipment
  `slot/defense/rarity/slots`、trait `kind/level/duration`）。
- 无头 `test_mhgu_metadata_content_ids`：`registry-extras` 声明 item 0x7010 / equipment 0x7000 / recipe 0x7011 / trait 0x7000 /
  monster 0x7000 / quest 0x7000 / map 0x7000；`registry-extras-reader` 跨模组核对 id/meta（`content_id:28688`、
  `recipe_kind:"shop"`、`price:120`）→ `ok item=0x7010 equip=0x7000 trait=0x7000 recipe=0x7011`；`registry-extras-dup` 声明同 0x7010
  时失败 `content id item 0x7010 already claimed by mod registry-extras`，卸载后 dup 单独加载成功；`make ci` **730 checks**、
  leak **650/0**。
- 当前仍是注册/元数据层（真实道具/防具/怪物/任务/地图表注入与 UI 属 P2.3 后续 native 工作）。

- 字段校验/导出测试：`registry-extras` 的 item（category/price/stack）、equipment（slot/defense/rarity/slots）、trait（kind/level/duration）
  均写入 `content_meta` 并由 reader 核对；`registry-extras-bad`（`slots=9`）报 `slots must be a number 0..3`；`make ci` **730 checks**、
  leak **650/0**。

#### 5.3.5 交易/获取目录：`obtain` 摘要 + `recipe` 元数据（P2.1/P2.3）

- **目录交叉引用校验（P2.3）**：`recipe.target`/`recipe.item`/`recipe.materials[].item` 若使用 recipe 自己的命名空间（如 `trade:`），
  必须指向本模组已注册条目，且类型正确（target = weapon/equipment/item；item/materials = item）；数字/原版 ID 与其他命名空间留给运行时。
  例：`recipebad:shop` 的 `target='recipebad:missing'` → `recipe.target 'recipebad:missing' is not registered in this mod`；
  `registry-trade` 注册 `trade:ore` 后通过（`trade:blade_forge` 的 `materials={{item='trade:ore',qty=2},{item=0x7001,qty=1}}`）；
  无头 `test_mhgu_trade_catalog` 含 `registry-recipe-bad`（错误断言）；`make ci` **730 checks**、leak **650/0**。
- **`weapon.obtain`** 校验并写入 `weapon_piece` 元数据；其中 `obtain.box` 在 `finalize()` 时为该武器自动创建一个默认全局实例
  （level = box level，meta `{"weapon":...,"level":L,"source":"obtain.box"}`），实例 ID 记入 `weapon_piece` 元数据 `"instance"` 与
  `data/obtain.json` 行 `"instances":[{"id":N,"level":L}]`；`mhgu.give()` 可再建额外实例。
  - `box`：boolean 或 `{level=1..32}`；`shop`：boolean 或 `{price,rank,stock}`（≥0）；`forge`：boolean 或 `{materials={{item,qty}...}, price}`
    （`item` 为命名空间 ID 或数字 item id，`qty>=1`）；`upgrade`/`derive`：boolean 或表；`notes` 字符串。
  - `weapon_piece` meta 新增 `"obtain":{...}`（box/shop/forge/upgrade/derive 摘要），供交易/UI/其他模组读取（`rm.content_list("weapon_piece")`）。
- **`mhgu.recipe`**：`kind=shop|forge|upgrade|derive`；可选 `content_id`（0x7020 等全局 recipe ID）、`target`（命名空间内容 ID，如武器/装备）、
  `item`（命名空间或数字 item ID）、`price`（≥0）、`materials={{item,qty}...}`；写 `recipe` 元数据
  `{id,name,kind,content_id,recipe_kind,target,item,price,materials}`。
- 无头 `test_mhgu_trade_catalog`：`registry-trade`（weapon 0x7f60，obtain box/shop/forge/upgrade/derive + 两条 recipe 0x7020/0x7021）
  + `registry-trade-reader` 跨模组核对 weapon meta 的 `obtain` 摘要、recipe 的 `recipe_kind/target/materials/price` →
  `ok w=true f=true s=true`；`registry-trade-bad`（`obtain.shop.price=-1`）失败 `obtain.shop.price must be >= 0`；
  `make ci` **730 checks**、leak **650/0**。
- 仍是目录/元数据层：商店/工房/强化/派生真实 UI 行注入与购买/生产执行属 native 行 hook（P2.1 后续）；`obtain.box` 已有 save 文件闭环（run107/108）。

#### 5.3.6 native 侧全局目录查询：`rm_native_content_query_v1`（P2.1）

- 独立导出（`runtime/mod_native_content.h`；无需 `RmHostApi`，dlsym/GetProcAddress）：`RmNativeContentQueryV1 { size, version=1,
  meta_get(kind,id,owner,json), meta_count(kind), meta_at(kind,index,&id,owner,json) }`；只读查询 `RmClaim` 元数据目录；字符串截断安全。
- 写路径（v1，传 `api`）：`rm_native_content_claim_v1(api, {kind,id(0=自动),json,out_id})` 与 `rm_native_content_meta_set_v1(api,
  kind,id,json)`；与 Lua 共用 `RmClaim`（显式/自动/冲突/释放），metadata 失败回滚；native 模组可直接注册并描述自己的武器/风格/内容 ID。
- 测试：`tests/native_content_mod.c` + `test_native_content_query`（Lua 注册 `nativemeta:blade` 0x7f70，native fixture 经 dlsym 读到
  owner/json、缺失/未知 kind/越界返回 0、小缓冲截断 NUL 安全；随后 claim 0x7f71 + trait 自动分配、重复占号被拒、`meta_set` 更新并
  读回、卸载后 Lua 模组重新占用 0x7f71）；`tools/check_host_symbols.py` 导出 26→**29**；
  `make ci` **730 checks**、leak **650/0**。详见 `RUNTIME-MODS-NATIVE-ABI-POLICY.md`。

#### 5.3.7 全局装备/内容实例：`rm.instance_*` + `mhgu.give`（P2.1）

```lua
rm.instance_create(kind, content_id, level, json?)  -- id | nil, err（content 必须已在全局目录占号/注册；level 0..32；json ≤4096B）
rm.instance_get(id)                                 -- {id, kind, content_id, level, owner, meta} | nil
rm.instance_list([kind])                            -- 数组（可按 kind 过滤；跨模组可见）
rm.instance_update(id, level, json?)                -- true | nil, err（仅属主模组）
rm.instance_delete(id)                              -- true | nil, err（仅属主模组）
mhgu.give(weapon_id, {level=1..32, meta=json?})     -- 为已 finalize 的武器创建 weapon_piece 实例并返回实例 id
```

- 宿主 `RmInstance`（`runtime_mod.c`）：自动递增实例 ID（shutdown 重置）、属主模组、kind、content_id、level、JSON 属性；内容必须已由 `RmClaim`
  占号（保证实例引用有效）；跨模组可读/可枚举，但 update/delete 仅属主；模组回滚/卸载/shutdown 自动释放（`rm_host_instances_release`）。
- `mhgu.give` 默认 meta 为 `{"weapon":"<id>","level":L}`；实例不写存档，属于运行时全局实例表（存档获取仍走 `obtain.box`/`save_custom_weapon.py`）。
- native 侧（P2.1）：独立导出 `rm_native_instance_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeInstanceV1{size,version,create,get,count,at,update,remove}`）
  与 Lua 共用同一实例表；create/update/remove 传 `api`，get/count/at 只读；native fixture 通过 dlsym 创建/查询/更新/删除并将卸载释放交给 Lua 侧检查。
- 无头 `test_instance_registry`：`registry-instances` 创建 0x7f72 的 level 3（更新 meta `upgraded:true`）与 level 1 两个实例（ID 1/2）；
  `registry-instance-reader` 跨模组 `instance_list` 校验 owner/level/meta，并验证它模组 update/delete 被拒；卸载后 reader 单独 `instance_list`
  为空；重启后 ID 从 1 重新分配；`obtain.box` 武器自动生成的实例出现在 `obtain.json`（`"instances":[{"id":1,"level":3}]`）；
  `make ci` **730 checks**、leak **650/0**。

#### 5.4 生命周期/其它

- `mhgu.define(kind, id, def)`：通用入口；`recipe/item/equipment/effect/trait/monster/quest/map/locale/asset/command`
  当前作为**校验过的元数据注册项**保存（`mhgu.get/entries`）；不会假装修复原生表/菜单。`command` 的 `buttons/handler`
  供以后接入统一命令层；目前风格动画/动作请用 `style.commands` 或自己的 `rm.hook`。
- `mhgu.finalize()`：校验 → 应用 → `on_ready` → 冻结；返回 `mhgu`；之后 `mhgu.define/weapon/style` 报错。
- `mhgu.equip(id[, opts])` / `mhgu.unequip([id])` / `mhgu.equipped()`；`mhgu.get/entries/weapon_entry/style_entry`；
  **同模组武器切换**：`mhgu.equip` 先释放本模组其他已注册武器仍持有的 piece id/level/look 托管补丁，再应用新武器（修复 A→B 切换
  `patch conflict ... first writer kept`）；无头 `test_mhgu_weapon_switch`（0x7f56→0x7f57→0x7f56）、实机 run159 页面按钮切换验证。
- **自定义风格列表/获取目录页面**（`examples/p2-panel`）：`rm.ui_page` 全页列出 `rm.content_list("style_id"/"weapon_piece"/"recipe")` 与
  `rm.instance_list("weapon_piece")`，按钮 `mhgu.equip`/`mhgu.give`；run159 实机（F12 截图含 overlay + `mouseat` 点击）：
  0x7f63 → 0x7f62（style 恢复）→ 0x7f63（style 激活）→ 实例 #3。**这是 RM 自定义覆盖层页面，不是原生游戏风格/商店/菜单**。
  `mhgu.description(id)`、`mhgu.manual(id)`、`mhgu.set_locale("en"|"zh"|...)`、`mhgu.text(v)`。
- 直接低层 `content.register_weapon` 仍可用；`mhgu` 是声明式简化层。

### 6. 最小完整示例（`sdk/runtime-mod/examples/regdemo`）

```lua
local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()
mhgu.style("regdemo:valor_ls", {
    name = "勇气测试风格", base = "valor", kinds = { "ls" }, art_slots = 3,
    gauge = { x = 900, y = 96, w = 150, h = 10, segments = 3, color = 0xFFD070FF, bg = 0x223344FF,
              get = function() return gauge, 30, 3 end },
    commands = { { id = "x", buttons = { "Pad X" }, handler = function(ctx) rm.log("info", "Pad X") end } },
    on_frame = function() gauge = (gauge + 1) % 31 end,
})
mhgu.weapon("regdemo:rune_ls", {
    name = { zh = "注册测试太刀", en = "Registry Test Long Sword" },
    class = "ls", base_id = 0x67, data_id = 0x7f31,
    stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
    icon = "icon", style = "regdemo:valor_ls",
    obtain = { box = true, shop = { price = 58000 }, forge = { materials = { { item = 100, qty = 3 } } } },
})
mhgu.setting("regdemo:show_gauge", { type = "bool", page = "mods", label = "Show registry gauge", default = true })
mhgu.finalize()
```

完整可运行示例见 `sdk/runtime-mod/examples/regdemo/`（含 `lib/`、`romfs/nativeNX/GUI/regdemo/icon.tex`、README）。

### 7. 实机与无头验证（2026-12-24）

- **无头**：`tests/test_runtime_mod.c::test_mhgu_registry` 写入 `registry-test`（合法声明 + 自动/显式 ID + 风格解析 +
  setting + audio manifest + 非法命名空间 pcall 检查）与 `registry-bad`（未知风格引用 → 失败）；断言 loaded=1/failed=1、失败原因含
  `style 'bad:nope' is not registered`、通知 `ok w=1 s=1 style=5 id=0x7f21 audio=1`、0 运行时错误；`test_mhgu_content_ids`
  （跨模组 ID 占用/释放/自动分配）；`test_mhgu_audio_pack`（重复 target 拒绝）。`make ci` **730 checks** 双后端、leak **650/0**。
- **原生风格字节**：run99 只读/写入 `record+0x4d9`：初始 `style=0`（Guild）写 3 → 读回 3
  （`docs/evidence/registry/run99-style-readback.txt`）。
- **完整注册表示例**（run105，精确使用 `examples/regdemo`；save 副本 + `MHGU_QUICKHUNT=101`）：
  - 装备前：`kind=14 id=0x67 style=0`；`equip ok=true`；
  - `mhgu: style regdemo:valor_ls activated ... (record=0x199b210c base style 0 -> 5)`；`on_frame` 读回 `style=5`；
  - `content: custom stats level rows at 876 count 3 for kind 14` + `cloned base weapon kind=14 -> mod id 0x7f31`；
  - 装备详情弹窗 + 右侧装备详情列表显示自定义 checker 图标、`注册测试太刀`、LV3、攻击 777、会心 25%、防御 +88、2 孔；
  - 约 50s 后 `mhgu.unequip`：`deactivated (base style 5 restored)`，3 帧后读回 `style=0 id=0x67`。
  - 证据：`docs/evidence/registry/run105-regdemo-exact.png`、`run105-log.txt`。
- **HUD gauge**：`mhgu: gauge HUD panel for regdemo:valor_ls handle=1` 已创建（`rm.ui_panel(..., {hud=true})`）；
  游戏 `shot` 只截游戏画面、不含 ImGui overlay，所以截图里看不到 gauge；HUD 面板本体由既有 `hud-panel` 示例验证。
  若需 overlay 截图，可用桌面级抓屏（X11 `import`/Wayland）另测。
- 原生风格字节**行为**（例如 Valor 的招式差异）尚未逐招实机验证；当前只验证了写入/读回/恢复和 UI/无崩溃。对需要
  严格动作验证的风格请设 `apply=false` 并走 native/Forge 风格引擎。

### 8. 已知限制与路线图

1. **自定义招式风格**（Rise-Style / super-wzk `Style.actions/commands/controllers`）不在 Lua 层范围：`custom=true` 会
   报错。Lua `style` = 原生基础风格 + 元数据 + 回调/Buff/命令观察 + HUD；完整动作/运动/输入接管/联机回放/风格列表
   需 native ABI 或 Forge 插件（可直接参考 `super-wzk/mhgu-mods` 的 `StyleRegistryV4`/动作/控制器实现）。
2. **狩技 `arts`/`art_slots`** 已实际应用：`art_slots` 经 GU `art_capacity`（0x4778AC）覆写；`art_slots=0` 经 `art_ready`（0x4A26C8）禁用；非空数字 `arts` 列表经 `art_compatible`（0x477848）过滤允许的狩技 ID（无头 `test_mhgu_arts_list`）；写入狩技表/风格列表/换装菜单仍需 native 风格引擎。
3. **武器 `description`** 仅元数据（原生说明 vtable+0xc0 覆盖未验证）；名称/数值/图标/已有模型已实机。
4. **交易/获取**：`obtain.box` 已接最小闭环——`mhgu` 写 `data/obtain.json` → `scripts/real/save_custom_weapon.py --manifest`
   改存档副本 → 读档即加载自定义武器/风格（run107/108，`docs/evidence/registry/run108-*`）；`obtain.shop/forge/upgrade/derive`
   与 `recipe` 仍为元数据，商店/工房/强化/派生 UI 注入属 native/P2 后续。
5. **图标**：详情/大预览/右侧列表/队伍/通用 `0x76ea38` 列表行已覆盖（run90/95/96/97/98/105）；**公会卡装备行**由 `0x7A41A0` AFTER hook 覆盖（run139/140，run141 回归）；装备箱网格/商店/工房/管理行等不走 `0x76ea38` 的独立行仍未逐屏实测，需按 super-wzk `trade/menu/native.rs`、`equipment/grid/management.rs` 路线补行级 hook。
6. **多模组全局注册**：命名空间/类型注册项（`registry.lua`）仍是模组内；**数字 ID** 已由宿主 `RmClaim` 表
   （`rm.content_claim`/`rm.content_alloc`）跨模组占号/分配（weapon_piece 0x100..0xffff、icon_slot 128..255、
   style_id 10..65535、model_id）。**全局装备/内容实例**已落地：`rm.instance_*`/`mhgu.give` + native `rm_native_instance_v1`，
   `obtain.box` 自动创建默认实例并写入 `obtain.json`；运行时不写存档（存档获取仍走 save 工具）。完整交易/模型表与 native 商店/工房 UI
   仍待后续。
7. **游戏语言表**：`locale` 表用于自有 UI/日志/手册；游戏内文本表替换待 native。
8. **未实现的原生注册项**：`item/equipment/effect/trait/monster/quest/map` 仅校验/元数据；实现时保持同一命名空间 ID
   与 `mhgu.get/entries` 接口，作者声明可平滑迁移。

### 9. 相关文档

- `docs/RUNTIME-MODS-API.md`（模组制作规范清单）
- `docs/RUNTIME-MODS-API.md`（M4 数值/名称/模型/存档）
- `docs/RUNTIME-MODS-API.md`（图标机制与覆盖）
- `docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md`（native ABI 政策）
- `sdk/runtime-mod/examples/regdemo/`、`examples/p2-panel/`（可运行示例）

---

## 3. MHGUXX-Relink 模组制作规范（Runtime Mods）

面向 Runtime Mods（Lua / WASM / native）作者的统一规范；声明式注册见 [./RUNTIME-MODS-API.md](./RUNTIME-MODS-API.md)。
目标是让一个“自定义武器 + 风格”模组从几百行样板缩减为几十行声明，同时保证 ID、存档、资源、兼容和测试都可核对。

### 1. 目录与清单

```
<mod-id>/
  mod.ini                 # [mod] id, name, version, kind=lua|wasm|native, api=1, game=1.4.0, lua=main.lua
  main.lua                # 入口：声明注册项 → mhgu.finalize()
  lib/                    # 从 sdk/runtime-mod/lib/ 复制：content.lua, registry.lua, mhgu.lua（+ 需要的 model.lua）
  assets/                 # 自有 UI 贴图（PNG 等，rm.asset_read / rm.ui_texture）
  romfs/nativeNX/...      # romfs overlay：图标 TEX、模型/ARC 等（GUI/<namespace>/icon.tex）
```

- `mod.ini` 的 `id` 必须等于目录名，也是命名空间；`version` 用 semver；依赖写 `[dependencies]` / `[optional_dependencies]`。
- 不要内置/打包 Eden Browser、Anime Toon 等外部模组；需要时由作者单独安装（外部 Runtime Mod / Forge），宿主只保留兼容能力。
- 不修改真实存档；实机验证一律用副本（`.work/p5-real/save` 等）并设置 `MHGU_SAVE_DIR`。

### 2. 命名与 ID

| 项 | 规范 |
| --- | --- |
| 注册项 ID | `<mod-id>:<path>`，小写，`path` 仅 `[a-z0-9_./-]`，≤96 字节；发布后不改 |
| 自定义武器行 `data_id` | `0x100..0xffff`，≠ `base_id`；显式值经宿主 `content_claim("weapon_piece", id)` 全局占号；省略时 `content_alloc("weapon_piece", 0x7f00, 0x7fff)` 跨模组分配；卸载自动释放；`0..255` 为 GU 原生行 |
| 自定义风格 | 命名空间字符串；原生 `base` 仅 0–5（guild/striker/alchemy/aerial/adept/valor）；自定义风格数字 ID 10–65535 属 native 风格引擎 |
| 图标 | 64×64 GU TEX；`GUI\<namespace>\<name>`；放 `romfs/nativeNX/GUI/<namespace>/<name>.tex`；路径独立；`icon` 自动占 `icon_slot` 128–255（或显式 `icon_slot`），跨模组冲突/耗尽 fail-fast |
| 模型/ARC | 已有模型用 `model_id`（0–65535）；新模型/ARC 走 `romfs/nativeNX` overlay，命名带自己 namespace |
| 狩技/动作/怪物/任务/道具/装备实例等 | 保留给 native/Forge 注册表；Lua 层只声明元数据，不伪造已生效编号 |

### 3. 注册流程（作者视角）

1. 顶部加载：`local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()`（内部加载 `content.lua`、`registry.lua`）。
2. **只声明**：`mhgu.style(...)`、`mhgu.weapon(...)`、`mhgu.setting(...)`、`mhgu.hud(...)`（可任意顺序；跨引用在 finalize 校验）。
3. `mhgu.finalize()`：一次性校验/分配/应用/装钩子/冻结；任何错误都会作为模组加载失败报出（见 §5）。
4. 之后才可 `mhgu.equip/unequip/equipped/get/entries`，或在 `game.update`/UI/命令回调中操作。
5. 卸载/换装：托管 patch 自动还原；`style` 原生字节在卸下/换武器/切记录时恢复；HUD/钩子随模组移除。

### 3.1 资源包/音频包（无运行时代码的 overlay）

- 语音/音频/贴图/模型 ARC 覆盖类模组通常**不需要 `mod.ini`/Lua**：把 `romfs/nativeNX/...` 放 `mods/<Name>/` 下即可（例如语音包
  `mods/<Name>/romfs/nativeNX/arc/player/com/f/vo/15.arc`）；与 Runtime Mods 代码模组分开管理，不往包里塞外部工具或游戏原始文件。
- 需要声明/校验槽位与目标时用 `mhgu.audio(id, def)`：`target_arc`、`mod_folder`、`slots`（`id/file/target/gain_factor/
  reverb_tail_ms`）、`preserve/preserve_patterns`、`audio_spec`；校验规则见 `docs/RUNTIME-MODS-API.md` §5.3.2。
- 离线工具：`mhgu.audio` 已写 `data/audio.json`；`python3 tools/audio_pack.py --manifest <data/audio.json> [--wav-dir wav/]
  (--arc 15.arc | --source-arc src15.arc --mca-dir mca/) [--out-dir out/]` 校验槽位 WAV（48k/mono/16-bit/峰值≤-1 dBFS）、校验/构建
  overlay ARC（`--source-arc` 用外部编码器预编码的 `<slot>.mca` 替换目标条目、preserve 不变），打成确定性 `<mod_folder>-AudioPack.zip` +
  `_build_info/build_report.json`（不编码 MCA/ADPCM；`make test-audio-pack` 38 checks）。
- 构建参考 `MHGU_Voice_Tools`：槽位表 → manifest（源 ARC SHA256/audio_spec/峰值上限/gain_factor/soft_tanh/混响尾）→ 构建前断言
  （preserve 非空且与 slots 互斥、target 唯一且存在、条目数一致、WAV 格式/峰值/时长）→ 编码/回包 → 回解校验 → 确定性 zip +
  `build_report`。换槽位同步槽位声明/preserve/entry_count，并先 `--validate-only`。
- 合规：不携带游戏原始 ARC/作者录音；第三方工具/编码器保留许可与 `SOURCES_AND_LICENSES`；工具链只作参考，不打包进启动器/发行包。

### 4. 常用注册项清单（“直接封装好”）

- **风格 `style`**：`name/description/manual`、`base` 原生基础风格、`apply`、`kinds/weapons`、`art_slots/arts`、`gauge`（HUD 分段条）、
  `commands`（按键组合→回调）、`on_frame/on_hit/on_equip/on_unequip`、`rules/notes`。
- **武器 `weapon`**：`name/description/locale`、`kind/class`、`base_id`、`data_id`、`stats/levels`、`icon`、`model_id/patches`、
  `style`、`obtain`（box/shop/forge/upgrade/derive 元数据）、`hooks`、`rarity/price/sort_id/element/...`。
- **设置 `setting`**：`bool/int/float/text/choice/action`，自动注册 F1 行并持久化到 `runtime_mods/<id>/config.ini`。
- **HUD `hud`**：`draw(ctx)` + `x,y,w,h`；与 `style.gauge` 二选一或并存。
- **交易/获取目录**：`weapon.obtain={box,shop={price,rank,stock},forge={materials,price},upgrade,derive}` 与 `mhgu.recipe{kind,target,item,price,materials,content_id}` 均已结构校验并写入 `weapon_piece`/`recipe` 元数据（见 REGISTRY §5.3.5）；真实 UI 注入待 native 行 hook。
- **装备/内容实例**：`mhgu.give(weapon_id,{level,meta})` / `rm.instance_*` 创建/查询/更新/删除全局实例（属主校验、跨模组可读、卸载释放；实例不直接写存档）。
- **内容目录 ID**：`item/equipment/effect/trait/monster/quest/map/recipe` 可显式 `content_id=0x100..0xffff` 或自动分配（0x7000 起，按 kind），并写 `content_meta`（见 REGISTRY §5.3.4）。
- **跨模组内容元数据**：`rm.content_meta(kind,id,json)`/`rm.content_meta_get`/`rm.content_list`；`mhgu` 自动为武器写 `weapon_piece`
  元数据，供其他模组/原生/交易 UI 解析（见 REGISTRY §5.3.3）。
- **元数据保留项**：`recipe/item/equipment/effect/trait/monster/quest/map/locale/asset/command`；当前 `mhgu.get/entries`
  可查、可校验引用，待 native 注册表/宿主菜单注入后由同一份声明迁移（不改变作者 ID）。
- **低层 API**：`content.register_weapon`、`model.lua`、`rm.hook`、`rm.patch_add`、`rm.ui_*`、`rm.setting_*`、`rm.guest_*` 仍可用；
  需要超出注册层的能力时可混用，但请保持托管 patch/钩子与清理。

### 5. 错误处理与校验

- 声明期（`define`）：非法命名空间、重复 ID、缺必填字段、未知字段 → 立即抛错并指出 ID/字段。
- `finalize`：聚合所有错误（如多个非法 stats/未知风格引用），一次性报告；不会应用一半再继续。
- 运行时回调（`on_frame/on_hit/commands/gauge.get`）用 `pcall` 隔离并 `rm.log("error", "mhgu: ...")`；不因单个回调错误杀进程。
- 模组加载失败：宿主回滚该模组的钩子/面板/patch；日志/管理页显示最近错误。
- 不要用 `error()` 做正常分支；不要吞掉异常；不要依赖未声明的全局变量（LuaJIT/Lua54 双后端）。

### 6. 资源、图标与模型

- 图标：64×64 TEX（BC1 可用；`NullWhite` 模板/自生成）；`icon = "icon"` 自动映射 `GUI\<namespace>\icon` 并安装详情弹窗/大预览/
  右侧列表/队伍/通用列表图标钩子（`content.lua` 的 `icon_install`）。不占用 128–255 私有槽数字。
- 模型：已有模型用 `model_id`；新 ARC/模型用 overlay，至少核对 `swo<id>/ken<id>/saya<id>` 命名与 `model` 字段（M4 记录）。
- 自定义 UI 贴图：`assets/*.png` 用 `rm.ui_texture`；不放到 `romfs/nativeNX`（避免与游戏资源混淆）。
- 资源缺失/非法：声明期检查字段/形状；实际 TEX/归档加载失败在运行时记录错误并保持原版图标/模型（不崩溃）。

### 7. 兼容、安全与边界

- 不修改 `RmHostApi` v17 / `RmHookFn` / `RmUiOps`；新能力走独立导出或 Lua 内部（见 native ABI 政策）。
- 不覆盖原生受保护表/行；不全局替换共享结算函数；使用托管钩子/补丁并尊重冲突诊断（`record_conflict`）。
- 联机：当前 Lua 注册层只保证本地资料/数值/图标；自定义动作/风格列表/高级装备实例的联机同步属 native（super-wzk `92d9118` 有完整方案）。
- 外部模组不打包；原版行为在无注册/无匹配时必须保持（含空清单、缺模组、卸载后回退）。
- 存档安全：优先运行时 overlay/托管 patch；需要写存档时只用副本、先备份、验证读档与重启。

### 8. 测试与证据

- 静态：`python3 sdk/runtime-mod/rmod_check.py <mod-dir>`（清单/字段/资产/入口；`make test-rmod-sdk` 覆盖 examples）。
- 无头：`tests/test_runtime_mod.c` 的 `registry-test`（合法注册/自动 ID/风格解析/setting/非法 ID）与 `registry-bad`（未知风格引用
  必须失败）；`make ci` 双后端（当前 730 checks）。
- 实机：`MHGU_SAVE_DIR=<副本> MHGU_RUNTIME_MODS_DIR=<mods> MHGU_CONTROL=<ctl> MHGU_WINDOW=1280x720 MHGU_QUICKHUNT=101
  MHGU_FPS=1 MHGU_NO_PREWARM=1 ./mhguxx-relink`；装备详情菜单 `PLUS 6 → RIGHT 6 → DOWN 6 → A 6`；`shot <name>` 保存在 `build/shots/`。
  验证点：日志 `mhgu: finalized...`、`style ... activated/deactivated`、`cloned base weapon`、`custom stats level rows`、读回 `style=5/0`、
  截图自定义图标/名称/数值/列表；`docs/evidence/registry/` 有 run99/105 证据。
- 提交前：`make ci`（LuaJIT + Lua54）、`make leak-runtime-mod`、`rmod_check`、`server go test ./...`（如改服务端）；更新文档与状态。

### 9. 风格/武器注册的当前边界（务必如实）

- **已实现并实机**：武器名称/数值（含 kind7 多级）/已有模型/存档可获取/图标（详情+大预览+右侧列表+队伍+通用列表行）；
  风格原生基础字节应用/恢复、帧/命中/装备回调、命令匹配、gauge HUD 面板创建、设置自动注册、命名空间/ID/校验/回滚。
- **已实现并实机（2026-12-25 更新）**：`art_slots`/`arts` 的 GU hook（`art_capacity`/`art_ready`/`art_compatible`，无头验证）；
  `on_damage`/`on_settle` 真实怪物结算（run122：on_damage 11→5；run130：HP 2204→2201、loss=3）；猎人自身挥砍命中并改伤
  （run137：`[plcoll] hit`、on_damage 39→19、dummy damage 19；**run153**：猎人挥砍 raw 95→47 → 真实 HP 2196→2149 loss=47，keephp
  一致）；`commands` 实机（run148：两次 `X 6` 各触发一次）；公会卡图标
  （run139/140）；`mhgu.give`/`rm.instance_*`/`rm_native_instance_v1` 实例表；`obtain.box` 自动实例与 `obtain.json`；目录字段校验/导出。
- **未实现（native/Forge 路线）**：完整自定义动作/运动/输入派生/控制器/联机回放/换装风格列表/狩技表（Rise-Style、super-wzk
  `StyleRegistryV4`/`tarnished`）；商店/工房/强化/派生/装备箱原生 UI 注入（`obtain`/`recipe` 元数据仅声明）；道具/防具/护石/词条
  的真实游戏表注入；怪物/任务/地图真实表；游戏语言表；剩余未知行图标（装备箱/商店/工房/管理行等）。
- **未逐项验证**：原生 `base` 风格的具体招式行为（只验证字节读回/恢复与 UI 无崩溃）；`art_capacity`/`art_compatible`/`art_ready`
  真实狩技/装备菜单表现；gauge overlay 截图（游戏 `shot` 不含 overlay）；切回原版后的全部列表图标恢复；真实 MCA 编码/听感。

---

## 4. 武器基础/等级数据表与自定义数值（M4-1）— 参考模组数据 + 本机实机验证

参考：`super-wzk/mhgu-mods`（`plugins/mhgu-sdk-runtime/src/equipment/tables.rs`、`crates/mhgu-sdk/src/weapon/native.rs`、
`docs/design/weapon-equipment-ids.md`），以及 Akumi-xu / Wilds Gunlance 等外部模组源码。本文记录在本机真实游戏
（MHGU 1.4.0，真实 save 副本）实测确认的布局与 `content.weapon_stats` / `register_weapon{stats=...}` 实现。

### 表位置与索引

- 装备管理器 = `content.manager()`（GOT → manager；本机实机 `0x19ad2350`，主代码 `main+0x1856B18` 也指它）。
- 管理器 `+4*slot` 是表对象；表对象 `+100` = 行数，`+108` = 行数组指针（行前 8 字节有 header：stride、count）。
- 武器类按 **class**（记录 `+0x4d4`；0..14，跳过未使用的 class 5）取紧凑槽 `s = class > 4 ? class-1 : class`：
  - base 表槽 `20 + s`，level 表槽 `34 + s`，消息表槽 `48 + s`。
  - 猎人的 piece kind（`piece+4` 低 5 位）= class + 7；本机 Long Sword 为 class 7 / kind 14 → s=6 → 槽 26（base）与 40（level）。
- 本机实测：slot 26 表对象 `0x19add350`，count 127，rows `0x197bb3a8`；slot 40 表对象 `0x19916580`，
  count 876，rows `0x195f9098`，stride 20。
- **base 行** 40 字节；`entry = rows + id*40`（实测 `0x197bb3a8 + 0x67*40 = 0x197bc3c0` = `lookup(14,0x67)`）。
- **level 行**是对象（`+0` vtable，真实游戏 LS 为 `0x01939d54`），melee/GL/HH/IG/LS 行 20 字节，DB/SA/CB 24 B，
  Bow 36 B，Bowgun 104 B（见 mhgu-mods `tables.rs`）。

### base 行字段（LS class 7 / kind 14，entry 0x67 实测）

| 偏移 | 含义 | 0x67 值 |
|---|---|---|
| +0x00 | vtable | 0x01939a4c |
| +0x04 | 行号/id | 0x67 |
| +0x08 u16 | 模型 id（`weapon\w07\swo<id>\ken<id>`） | 171 |
| +0x0a u16 | `srqr_no` 音效/资源请求号 | 171 |
| +0x0c u8 | `snd_material` | 1 |
| +0x0d u8 | 最大等级索引（`+1` = 等级数） | 2（→ LV3） |
| +0x0e u8 | `max_lv_for_limit` | 1 |
| +0x0f u8 | 稀有度 | 9 |
| +0x10 u32 | 价格 | 58000 |
| +0x14 u8 | `price_change_lv` | 0 |
| +0x15 u8 | 属性类型 `element`（0=无；0x68..0x6b = 4/3/2/5） | 0 |
| +0x16 u8 | `color_index` | 0 |
| +0x17 u8 | 未由 mhgu-mods writer 覆盖（0xee，待确认） | 238 |
| +0x18 u16 | `sort_id` | 153 |
| +0x1a u8 | `named` | 0 |
| +0x1b u8 | `special_skill` | 0 |
| +0x1c..+0x20 | `derive_lv[5]` | 0 |
| +0x21..+0x25 | `derive_id[5]` | 0 |
| +0x26 u16 | **level 表起始行号**（0x30b=779） | 779 |
| +0x27 u8 | 0x03（未定；LS 的 0x67..0x6b 均为 3） | 3 |

`content.weapon_stats` 也按 class 兼容 ExtraByte（DB/GL/SA/IG/CB：element/color/sort 偏移后移）与 Bowgun（无 element，sort 在 +0x16）布局。

### level 行字段（melee 20B；实测行 779..781）

| 偏移 | 含义 | 0x67 lv1/2/3 | 0x68 lv1.. |
|---|---|---|---|
| +0x00 | vtable（**不可为 0**；否则 UI 调虚方法会崩） | 0x01939d54 | 0x01939d54 |
| +0x04 u32 | 行号 | 779/780/781 | 782.. |
| +0x08 u8 | `mNo` = base 行号（LS id） | 103 (0x67) | 104 (0x68) |
| +0x09 u8 | level（1-based） | 1/2/3 | 1..6 |
| +0x0a u8 | `kire_type` 斩味类型 | 133/134/135 | 146.. |
| +0x0b u8 | `kire_level` 斩味等级 | 10 | 4..12 |
| +0x0c i16 | **攻击力** | 310/320/330 | 160/180/240/... |
| +0x0e u8 | **防御力** | 60 | 0 |
| +0x0f i8 | **会心率** | 0 | 0 |
| +0x10 i16 | 属性值（原始值，如 31..36；元素类型在 base+0x15） | 0 | 31..36 |
| +0x12 u8 | **孔位数**（标准 melee；GL/HH 在 +0x13，DB/SA/CB 在 +0x14） | 3 | 1/1/2/2/2/2 |
| +0x13 u8 | 尾字节（0x19/0 等，保留/待定） | 0x19/0/0x19 | — |

- 其它 class 的 level 布局（mhgu-mods `write_weapon_level`）：Bow：attack+0xa、def+0xc、aff+0xd、element+0xe、slots+0x10、
  arc+0x11、charge_levels+0x12、charge_shots+0x13..16、coatings+0x17..22；Bowgun：attack+0xa、def+0xc、aff+0xd、
  slots+0xe、deviation+0xf、reload+0x10、recoil+0x11、special_shots+0x12..16、unique_shell+0x17..1b、…、load_enable+0x47..67。
- 本机 UI 验证：装备详情显示 **真名·麦里特塞盖尔 / LV3 / 攻击力 330 / 会心 0% / 3 孔 / 防御 +60**；与 row781 完全一致。
  poke `piece+4` 高 bits 到 0/1/2/3 → UI LV1/2/3/4、攻击 310/320/330/310；等级超出该武器行范围时 UI 回落到首行/旧缓存值。

### vtable 尾部（实测，entry 0x67；`vt` = entry+0x00 指向 0x01939a4c）

- `+0xd4 = 0x3112e4` → 返回 `this+4`（id）。
- `+0xd8 = 0x327070` → **按 (this, r1=level 索引) 返回 level 行对象**；UI 随后调用该行对象 vtable 的方法
  （这也是为什么自定义 level 行 +0 必须保留真实 vtable）。
- `+0xe0 = 0x3112ec` → setter `this+0x26` u16；`+0xe4 = 0x3112f4` → getter `this+0x26`（level 起始行号）。
- `+0xdc = 0x2da3b8` 默认返回 0；`+0xe8..` 为 0x2da3cc.. 默认方法。

### 已实现 API（content.lua）

- `content.weapon_stats(kind, id, level)`：kind = piece kind（7..21）；level = 0-based（UI=level+1，超界 clamp 到该武器等级数）；
  返回 `attack/defense/affinity/slots/kire_type/kire_level/element_value/...` + base 字段（model_id/srqr_no/snd_material/rarity/
  price/sort_id/named/special_skill/derive_*/level_start/max_level/...）。实机 run44：`kind=14,id=0x67,level=2` →
  `attack=330 defense=60 affinity=0 slots=3 kire=135/10 model=171 srqr=171 rarity=9 price=58000 sort=153 maxLevel=3 start=779`；
  `level=0/1` → 310/320。无头 `content-stats-test`（fake 表，545 checks）。
- `content.local_weapon_stats()`：直接用本地猎人 `kind/id/level` 调上函数。
- `content.register_weapon{ ..., stats={attack=777, defense=88, affinity=25, slots=2, kire_type=135, kire_level=10},
  levels={{...}, ...} }`：
  - 克隆 base 行后，把该类 level 表扩展：复制原 rows 到 guest 新缓冲区（保留原缓冲区不释放），追加自定义 level 行
    （`+0` vtable 复制自 base level 行、+4 行号、+8 mNo=base_id、+9 level、各 stats 字段），更新表对象 `+100/+108`；
    克隆 base 行 `+0x26 = 新起始行号`、`+0x0d = 等级数-1`；
  - 只支持已经由 `class` 判定的原生武器类（melee/bow/bowgun 布局）；`unregister()` 恢复表对象 rows/count 并释放扩展缓冲区。
  - **实机 run47**（`scripts/real/mods/stats-test`，`id=0x7f01, base_id=0x67, name='Relink Stats 测试',
    stats={attack=777,defense=88,affinity=25,slots=2,kire_type=135,kire_level=10}`）：
    装备详情显示 **Relink Stats 测试 / 攻击力 777 / 会心 25% / 防御 +88 / 2 孔**（`.work/p5-real/run47/stats.png`）；
    walk 武器模型仍是 `swo171`；首次尝试因自定义 level 行 `+0` 写 0 导致 UI 调虚方法崩溃，复制真实 vtable 后通过。
  - 注意：UI 的 LV 标签来自记录 `piece+4` 高 bits，与 level 行序号独立；想让 LV 与自定义等级一致可用
    `content.weapon_equip(reg,{level=...})`。base 的价格/稀有度等仍可用 `patches` 覆盖。
- 参考：`sdk/runtime-mod/lib/content.lua`、`tests/test_runtime_mod.c`（`test_content_weapon_stats`/`content-stats-test`）、
  探针 `scripts/real/mods/weapon-tables`、`stats-test`；日志 `.work/p5-real/run43/44/46/47`。

### 多等级职业的单行 `stats` 扩展（2026-12-24 修复，run82/87/88）

- 现象：`register_weapon{id=0x7f01, base_id=1, kind=7, stats={...}}` 在 GS（kind7）装备详情显示自定义名但数值
  **攻击 0 / 防御空**；LS（kind14）单行 stats 正常。
- 根因：UI 通过 `entry vtable+0xd8` 按 `piece` 当前 level 索引 level 行（`start + level`），**不会按自定义行数夹取**；
  单行 stats 只追加 1 行，piece level>0（本机 level=2）时读到 `start+2` 的越界/清零行 → 全 0。LS 当时的测试恰好 level 行
  读取在有效范围（或等级 0），未暴露。
- 修复（`content.lua`）：`stats=`（单表）按 base 行的等级数 `base_max_index+1`（`r8(obj+0x0d)+1`，GS id1 为 9、LS 0x67 为 3）
  重复生成同样行；显式 `levels={...}` 保持给定行数（需自行保证 ≥ piece level+1，或 `weapon_equip{level=0}`）。
- 实机 run88：GS 自定义（kind7, base 1, id 0x7f01, name 图标测试大剑, stats 777/88/25/2）在 piece level=2 显示
  **LV3 / 攻击 777 / 会心 25% / 防御 +88 / 2 孔**；日志 `custom stats level rows at 959 count 9 for kind 7`。
  run87 同样 3 行 level0 也显示 777。LS 仍为 3 行（310/320/330 系列逻辑不变）。

---

## 5. M4-3 可见武器图标替换（参考 super-wzk/mhgu-mods，2026-12-24 实机通过）

参考：`super-wzk/mhgu-mods` → `plugins/mhgu-sdk-runtime/src/weapon/icon.rs`（+ `weapon/icon/overhead.rs`、`weapon/inventory.rs`、
`equipment/grid.rs`、`weapon/menu.rs`、`docs`）。作者的自制武器以**武器类型**（`Weapon { id, ranged, icon }`）绑定图标，独立装备继承
`Weapon.icon`；图标槽 0–127 为 GU 原生图集（`icon_rect` 图集：x=class*28、y=324..352 等），**128–255 为私有图标槽**：通过
`register_icon(slot, nativeNX_path)` 绑定一张独立 64×64 GU TEX（无扩展名、反斜杠路径，如 `GUI\xr_accel_axe\icon`）。
玩家侧不需要替换 ARC，直接由运行时加载 TEX 并绑定。

### 机制（与 super-wzk 一致）

1. **资源加载**：`resource::load(0x21255d0, path)` → `manager = read(base+0x2126a64)`，`load = read(read(manager)+48)`，
   `ptr = load(manager, base+0x21255d0, path, 1)`；`ptr` 是加载后的 `rTexture`（`+80` flags，`+220/+224` 尺寸；
   直接用 `ptr+40` 作为 descriptor 的 texture 字段）。资源请求异步，需要等 `(flags & 0x51)==1`。
2. **私有 descriptor**（16×u32）：`{0xffffffff, 4, 0, height<<16|width, 0,0,0,0,0,0, texture, 0,0,0,0,0}`；`size = 64`。
3. **绑定 sprite**：`sprite(panel,group,part)` 由 `layout=read(panel+36)`、`stock=read(layout+664)`、`groups=read(layout+248|660)`、
   `group=read(groups+g*4)`、`nodes=read(group+216)`、`sprite=read(nodes+part*4)` 解析；写 `sprite+260 = descriptor`，
   再调用 `f_c4fb58(sprite, crop=[0,0,64,64])`（abs `0xc4fb58`；super-wzk 的 `gu!(0xa4fb58)`）。
4. **装备详情图标**：原版 `status_weapon_details`（text `0x57f468` → abs `0x77f468`）的 `r0` 是详情 panel；其图标元素为
   **group=17, part=2**（super-wzk `icon::equipment(panel,17,2,entry)` 即 `icon_set(panel,17,2,0,icon)`）。在
   `status_weapon_details` BEFORE 给 `sprite(panel,17,2)` 绑定私有 descriptor 即可替换**装备详情左上角图标**（run91/92/95/96）。
5. **队伍/成员列表图标**：`icon_set(panel, group=6, part=2, atlas=4, icon=class)`（abs `0x76e6a8`；super-wzk 的 `icon::draw`
   在 atlas 4 分支处理 room 图标）是**队伍列表**上显示的图标；在此调用上绑定私有 descriptor 并跳过原函数即可改变队伍列表图标
   （run90 实测生效；用户确认改的是队伍列表图标）。`icon_set` 参数顺序：`(panel, group, part, atlas, icon)`。
6. **恢复原版**：`f_746f84`（text `0x546f84` → abs `0x746f84`，即 super-wzk `stock_crop`）在切回原生图标时按
   `sprite+260` 是否私有 descriptor 恢复 stock sheet（`resources=sprite+120; read(resources, sprite+256)` 或缓存旧 descriptor）；
   当前实现只在非自定义武器时恢复。
7. **图标绑定类型**：super-wzk 把图标槽放在 `Weapon.icon`，同类型所有装备继承（稀有度只改颜色 `icon_set_color`/`f_760ef0`）；
   我们的 Runtime Mod 自定义武器通过 `register_weapon{icon=...}` 给该注册武器（类型）绑定独立图标。若多把自定义武器各自不同图标，
   可分别为每个注册项给不同 `icon` 或扩展注册武器类（custom WeaponId）。

### 本仓库实现（`content.lua`）

```lua
local reg = content.register_weapon{
    id = 0x7f01, base_id = 1, kind = 7, name = '图标测试大剑',
    stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
    icon = 'GUI\\relink_mod\\icon',   -- nativeNX 无扩展名路径；64×64 TEX；放在 runtime_mods/<id>/romfs/nativeNX/...
}
```

- `content.lua` 增加 M4-3 图标助手：
  - 资源预加载（`game.update` AROUND 重试，直到 `(flags&0x51)==1`）、构造 16-word descriptor、`sprite`/`crop`/`bind`；
  - 钩子 `status_weapon_details`(0x77f468) BEFORE：本地猎人 `id == reg.id` 时绑定 `sprite(panel,17,2)`，否则恢复；
  - 钩子 `game.equip.icon_set` AROUND：`atlas==4 && group==6 && part==2` 且本地 `id==reg.id` → 绑定并 `call_skip`（队伍列表）；
  - 钩子 `f_746f84` BEFORE：非自定义武器时恢复 stock descriptor；
  - 独立 64×64 TEX 通过 **runtime mod romfs 覆盖层** 提供（如 `scripts/real/mods/icon-test/romfs/nativeNX/GUI/relink_mod/icon.tex`；
    用 BC1 生成，见 run92–96）。
- **实机证据**（save 副本 + `MHGU_QUICKHUNT=101`，`PLUS 6→RIGHT 6→DOWN 6→A 6` 打开装备详情）：
  - run90：绑定 `icon_set panel=0xc3d5e10 group=6 part=2 atlas=4 icon=0` 的 sprite → 用户确认**队伍列表图标**变化；
  - run91/92：绑定 `status_weapon_details` panel 的 `sprite(panel,17,2)` → 装备详情图标变为 NullWhite（白方块）/自定义 checker（run92）；
  - run95/96（最终 `content.register_weapon{icon=...}` API）：装备详情显示 **自定义 checker 图标 + 图标测试大剑 / LV3 / 777 / 25% / +88 / 2 孔**
    （`docs/evidence/m4-3/custom-icon-checker-detail-run96.png`）；队伍列表钩子同一 TEX（`custom-icon-party-list-run90.png` 为 run90 证据）。
- 限制/现状（2026-12-25 更新）：
  - 详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行与**公会卡 0x7A41A0** 已覆盖；装备箱网格/商店/工房/管理行等其它独立路径仍未逐屏实测；
  - 切回原版武器的 `f_746f84` 恢复逻辑已写但未做完整截图回归（当前自定义 GS→原版 LS 切换需实机验证）；
  - 仅验证 64×64 BC1 TEX；其它尺寸/格式需按 GU TEX 支持；TEX 覆盖走 mod romfs（需启用该 mod）。

### 补充（run97/98）：大预览 / 武器列表图标

用户反馈：run95 只替换了“点开的详情面板”，**装备详情大预览**（右侧显示武器+已装备防具/护石的列表）和武器列表图标还没换；super-wzk 也覆盖了
这些列表（`equipment/grid.rs` 的 `0x56ea38` icon hook、`weapon/menu.rs` 的 `0x630268` equipment_overview / `0x589d50` load_status_list、
`weapon/trade/*` 的商店/工房行、`weapon/guild.rs` 的 0x5a41a0、`equipment/grid/management.rs` 的 0x72c7e0/0x72cec4 等）。

已在 `content.lua` 的 `icon_install` 补充：

- **大预览/右侧装备列表**：
  - `cUIOStatusList` load_status_list（text 0x589d50 → abs `0x789d50`）AFTER：`group = read(text+0x163053c)`（abs `0x183053c`），
    绑定 `sprite(ui, group, 1)`；
  - `cUIOStatusEquipWindow` equipment_overview（text 0x630268 → abs `0x830268`）AFTER：绑定 `sprite(ui, 5, 1)`。
  - 对应 super-wzk `weapon/menu.rs` 的 `load_status_list` / `equipment_overview` 中 `icon::equipment(ui, group, 1, ...)` / `icon::equipment(ui, 5, 1, ...)`。
  - 实机 run97/98：右侧“装备详情”列表第一行（图标测试大剑）图标变为自定义 checker（`docs/evidence/m4-3/custom-icon-detail-and-overview-run98.png`）。
- **通用图标元素 / 武器列表行**：`0x76ea38`（text `0x56ea38`；super-wzk `equipment/grid.rs::icon` hook）函数签名
  `icon(panel, group, part, record, style, flag)`；`record+4` 是 u16 kind/level，`record+6` 是 u16 equipment id。
  `content.lua` 在 AROUND 中先 `call_next`，若 `((u32(record+4)>>16)&0xffff) == reg.id` 则把私有 descriptor 绑到
  `sprite(panel,group,part)`（覆盖原版 stock 图标）。装备箱网格、武器列表、管理/工房/商店等使用该 icon 元素的列表行都会命中；
  与 super-wzk 相同位置。
- 说明：run97/98 验证了详情面板 + 大预览/右侧列表；公会卡已由 0x7A41A0 hook 覆盖（run139/140）；装备箱网格/商店/工房等其它列表
  仍未逐屏截图验证（走 `0x76ea38` 的通用行已覆盖，其余独立行需按 super-wzk `trade/menu.rs`/`equipment/grid/management.rs` 补 hook）；
  切回原版武器时 `f_746f84` 恢复逻辑仍需完整回归。

### 补充：super-wzk 新版本（92d9118）的高编号原生武器图标规则

- 高编号原生武器（原生类别 `w00..w14`，装备 ID `256..65535` 走全局注册表）**沿用 GU 同类武器图标**：按装备类别
  `7 + kind` 查 GU 1.4 图标表 `0x0162E7DC`（与原版 `0x560C5C` 一致）；装备箱、商店、工房、强化/派生列表共用查到的
  **图集 0** 槽位。
- **独立武器类型**（自定义 `WeaponId`，如褪色者/爆速斧/穿龙棍）沿用各自 `register_icon(slot, path)` 登记的
  64×64 TEX（私有槽 128–255）或原生槽；图标随 `Weapon.icon` 绑定到类型，同类型装备共享，稀有度只改颜色。
- 对我们的启示：`0x760c5c`（abs）很可能是可见图标按类别取图集槽位的通用查询入口；后续若要覆盖装备箱网格/商店/工房/
  管理行中不走 `0x76ea38` 的独立行，可以对照 `0x0162E7DC`/`0x560C5C` 与 super-wzk `trade/menu/native.rs`、
  `equipment/grid/management.rs` 的行级 hook；公会卡已由 `0x7A41A0` 覆盖（run139/140）。当前 Lua `content.register_weapon{icon=...}`
  的私有 descriptor 绑定已覆盖详情/大预览/右侧列表/队伍/通用 0x76ea38 行/公会卡。


### 公会卡（run136 → run139/140 已覆盖）

- Bherna 村庄路径：`PLUS → RIGHT(页2) → DOWN×3 → A → A` 打开公会卡片，`R` 切 8 页；第 2 页「装备」行显示自定义武器名称
  `注册测试太刀`，图标原来是**原版 LS 粉太刀**（run136：`docs/evidence/p2/run136-guild-card-crop.png`）→ 原版绘制不走 `icon_set` 的
  通用路径。
- **修复（run139/140）**：`content.lua` 的 `icon_install` 增加 `rm.hook(0x7A41A0, rm.AFTER)`（super-wzk `weapon/guild.rs` 偏移
  `0x5a41a0` + 基址 0x200000）；原函数绘制后取 `group = *(text+0x16310cc)`、`icon_sprite(view, group, 1)`，绑定私有 TEX descriptor
  （非自定义武器时 `icon_restore`）。实机公会卡第 2 页装备行显示 **checker 自定义图标**（`docs/evidence/p2/run140-guild-card-custom-icon.png`
  / `-crop.png`）；同环境 run141 复查 装备详情/右侧列表 仍显示 checker + 名称/数值，无回归（`run141-equipment-detail-regression.png`）。
- 仍属剩余 native 行级 hook 的界面：装备箱/商店/工房/强化派生/管理行等（`0x76ea38` 已覆盖走该通用行元素的界面；未实测的独立行绘制路径
  需逐界面确认）。村庄暂停菜单页 2 还含 能力值/装备详情/公会卡片/确认特殊许可券/动作/选项/结束游戏（`run131-village-menu2.png`）。

---

## 6. M4-5 可获取：用存档把自定义武器放进装备箱/当前装备（2026-12-24 实机验证）

参考：`MHGU-MOD源码-最新版.zip` 的 `MHGU/MHGU-Switch-Save-Editor/source/{save_core,equipment}.cpp`
（Switch 存档格式，GPL-3.0；上游 Cotto-MHGU-Editor / MHXXSwitchSaveEditor / Scrimas save map）。`源码整合.zip` 里的
`外观工具12.3_源码`、`MHGU-Free-Transmog`、`MHGU-Rise-Style-*` 等为外观/模型/武器参考（后续 M4-3/M5 用）。

### 存档装备布局（Switch `system`，5,159,100 B）

- 头 36 B；`header+0x10+i*4` 为角色偏移：`0x18CC78`, `0x2AC53C`, `0x3CBE00`（`header+4+i` 为使用标记）。
  角色 base = `36 + offset`；本机真实存档副本有两个猎人（slot 0/1）。
- **装备箱**：`base + 0x62EE`，2000 格 × 36 B：
  - `+0` u16 = `type | ((level-1)<<5)`，`type = p[0]&31`（武器即 piece kind：7=GS…14=LS…21）；`level` 1..32；
  - `+2` u16 = 装备 id（LS 0x67 = 真名·麦里特塞盖尔）；
  - 其余字节：护石技能/孔位等（武器/防具此处为 0）。
- **已装备区**：`base + 0x110`，7 槽 × 44 B（0 武器、1..5 防具、6 护石）；本机存档槽 0 为 LS 0x67/level3。
- 本机原始 `system` 中 `4e 00 67 00`（LS/level3/0x67）出现 4 次：两猎人各自 **worn +0x110** 与 **box slot 11（+0x647A）**。

### 实机结论（run69–72）

- 只改 worn +0x110：本地 `piece` 仍为 0x67（run69/70：`local piece=0x199b2124 kind=14 id=0x67`）。
- 把 **box 中当前装备条目（slot 11）** 一起改为自定义 id 0x7f01 后：真实游戏读档后
  `local piece kind=14 id=0x7f01`（run71/72，**无任何内存 patch**）；打开装备详情显示 **箱中太刀 7F01 / LV3 / 攻击力 777 /
  会心 25% / 防御 +88 / 2 孔**（`.work/p5-real/run72/box.png`，`scripts/real/mods/box-test` 只注册 `id=0x7f01, base_id=0x67,
  name='箱中太刀 7F01', stats={attack=777,defense=88,affinity=25,slots=2,...}`，未改 piece）。
- 说明：游戏当前装备的武器数据来自 **装备箱条目**（worn 区不是本机读档的来源，或至少需两者一致）；因此“可获取”可通过
  **存档写入自定义武器条目** 实现：放到箱子里即可在游戏装备箱出现/可装备（本机已验证被游戏当作当前装备读取并显示完整名称/数值）。

### 可重复脚本/探针

- `scripts/real/save_custom_weapon.py <src save dir> <dst save dir> [--from-id 0x67] [--to-id 0x7f01] [--level 3]`：
  复制 `system`/`system_backup` 并把 LS 0x67 的 worn+box 条目（以及第一个空箱格）改成自定义 id；**绝不改真实存档**。
  注意：脚本把当前 LS 0x67 条目替换为自定义 id（为了在实机直接验证“读档即当前装备”）；如只想新增箱子条目而不替换，
  需另行定位“当前装备引用”或手动把箱中自定义条目设为佩戴（当前本机读档使用 box slot 的 id）。
- 探针 `scripts/real/mods/box-test/`（注册自定义武器 + 记录本地 piece，不改内存）；存档副本 `.work/p5-real/save-box/`，
  运行方式：`MHGU_SAVE_DIR=<save-box> MHGU_RUNTIME_MODS_DIR=... MHGU_QUICKHUNT=101 ...`，菜单 `PLUS 6→RIGHT 6→DOWN 6→A 6`。
- 参考：`MHGU-Switch-Save-Editor/source/equipment.cpp`（Box 0x62EE/EntrySize 36/type/level/id 解析）、
  `source/save_core.cpp`（HunterOffsets、SaveSize）；`MHGU-MOD源码-最新版.zip` 原件在 `.work/ref-zips`/附件。

### 注册表驱动的存档获取闭环（2026-12-25，run107/108）

`mhgu` 现在把 `obtain.box` 发布为可被离线工具消费的 manifest，不再是纯说明字段：

1. `mhgu.weapon{..., obtain={box={level=3}}}`：`finalize()` 后写
   `<runtime_mods>/<mod-id>/data/obtain.json`（日志 `mhgu: wrote obtain manifest for N weapon(s) to data/obtain.json`）；
   每行 `{id,name,piece_id,kind,base_id,level,icon_slot}`（`piece_id` 已由宿主 `content_alloc` 占号；`icon_slot` 为 128–255）。
2. `scripts/real/save_custom_weapon.py <src save> <dst save> --manifest <obtain.json> [--index 0]`：
   - 通用化参数：`--from-kind/--from-id/--from-level`（默认 LS 14/0x67/3）→ `--to-kind/--to-id/--to-level`；
   - 按 manifest 取目标 `kind/piece_id/level`；替换当前装备模式（worn+box）并在第一个空箱格追加条目；
   - 仍只写副本 `save_0/system`+`system_backup`，绝不碰真实存档。
3. 实机 run107/108（save 副本 + `scripts/real/mods/regdemo-save`，**无任何运行时 `mhgu.equip`/piece patch**）：
   - run107（原存档）：manifest `[{"id":"regdemo:rune_ls","name":"注册测试太刀","piece_id":32561,"kind":14,"base_id":103,"level":3,"icon_slot":128}]`；
   - 脚本：`from kind=14 id=0x67 lv=3 -> kind=14 id=0x7f31 lv=3; replaced=4, appended_box=3`；
   - run108（`save-grant`）：读档后 `cloned base weapon kind=14 -> mod id 0x7f31`；`local piece from save (no runtime equip):
     kind=14 id=0x7f31 style=0` → `style regdemo:valor_ls activated ... base style 0 -> 5`；装备详情显示自定义 checker 图标 +
     `注册测试太刀` + LV3/777/+88/25%/2 孔（`docs/evidence/registry/run108-save-obtain.png`、`run108-log.txt`、
     `run108-manifest-and-patch.txt`）。
   - 说明：这验证了“箱中自定义武器可被游戏直接读档加载并显示/激活风格”，即 M4-5 可获取 + 注册表 `obtain.box` 的最小闭环；
     商店购买/工房生产/强化派生菜单仍属 native 交易注册（`obtain.shop/forge/upgrade/derive` 目前仅元数据）；多人联机未测。

---

## 7. 模型/骨骼/顶点缓冲钩子（M5）— 调研与实现状态

> **2026-12-24 已实现（真实游戏验证）**：`game.model.draw` (0xa94ff0) / `game.model.before_draw` / `game.model.after_draw` /
> `game.model.stage_draw` (0x71bed0) 命名点；`sdk/runtime-mod/lib/model.lua`（context / joint shift+restore / on_draw）；
> 猎人根 19 joints、子模型 arm9/wst8/leg7/helm6/hair3/face1、武器 `weapon\w07\swo171\ken171`(3)+`saya171`(1)；
> joint stride 0xa0、world +0x10；draw 前改 joint 世界矩阵并在 after 恢复已在任务 101 截图验证（run34/run35）。详见
> `RUNTIME-MODS-REPLAY-SOURCE-NOTES.md` 与教程 §7.9ac。**M5-4 资源字段**：`model.lua context` 已暴露 resource 的
> `nv/ni/mesh_count/mesh_ptr/vb`（Wilds 源码 + run49/50 实机数据）。**NVN 层 VB/IB 只读追踪**：`MHGU_NVN_DRAW_VB=1`
> 记录不同 `(LR, index_buffer, VB0, VB1)` 的地址/大小（run57：模型 draw `elements-basevertex` ib=0x6fea0060 count=118
> vb0=0x6fe10120:524096 等）；真正读写 API/自定义网格仍待做。

> 2026-12-24：已可在本机真实游戏做 M5 实机定位；首批数据与分轮计划见
> [`./RUNTIME-MODS-ROADMAP.md`](./RUNTIME-MODS-ROADMAP.md)（NVN draw 追踪、`f_dbe9c8` 统一 draw 函数、
> 猎人模型/骨架指针等）。下面保留原调研背景。

反馈 v1（`Relink_接口反馈_v1`）模型侧优先级：**成对的绘制前后回调、模型实例标识、骨矩阵数量与临时修改的恢复时机**；顶点缓冲读写与独立武器数据留到后续。本文件记录现有资产、缺口与实现计划；**当前 RM 还没有模型/骨骼/绘制钩子**（不夸大）。

### 现有资产（调研结论）

- 渲染是移植层自带的 NVN 实现：`runtime/nvn/objects.c`、`cmdbuf.c`、`maxwell/translate.c`、`vulkan/*`（桌面/Android/OHOS），不是黑盒；Forge 只挂 device/queue/window/present（`forge_nvn_device`/`forge_nvn_window_textures`/`forge_nvn_present`，`forge_onNvnRender` 可往 present 画）。
- 绘制入口（HLE，host 侧，不是可被 RM hook 的 guest 函数）：`runtime/nvn/cmdbuf.c` 的
  `nvnCommandBufferDrawElements(cmd, mode, type, count, index buffer)`、`...BaseVertex`、`...Instanced`、`...Indirect`；顶点属性/缓冲在 `nvnCommandBufferSetVertexAttrib*` 等同文件；实际提交在执行器/`maxwell/translate.c`/`vulkan/exec.c`。
- 游戏侧对象：猎人 `+0x2384[0..8]` 是装备/武器部件（0 胸甲，7/8 武器），部件模型在 `part+0x1384`；**胸甲模型即猎人骨架（hunter+0x494）**（`runtime/hle/partmodel.c` 注释与 STATUS #573）；Palico 同构；模型查找 `0x488d10`（`hunter, part number, part`），请求 `0x4899fc`。怪物/武器/防具模型各自来自 archive。
- 因此“模型实例标识”可由游戏侧 part/model 指针 + 帧内序号生成；“骨矩阵”在骨架/model 对象内（偏移需逆向确认）；“顶点缓冲”可从 NVN command buffer 记录中拿到 host/guest 地址、count、stride/format。

### 计划（分阶段；每阶段需真实画面验证，外部/项目方）

1. **M5a 定位（调研）**
   - 在 `generated/main` 找到模型/骨架更新与绘制提交的游戏函数（沿 `nvnCommandBufferDrawElements` 的 HLE 调用者/`partmodel` 的模型指针），确认：模型对象结构（矩阵数组偏移/数量）、每帧 draw 调用点、是否按材质拆分、多实例/批处理。
   - 产出：`docs` 记录偏移/地址 + 探针 `examples/model-probe`（只读日志；无 UI）。
2. **M5b 只读绘制前后回调 + 骨架矩阵**
   - 命名点/事件（建议）：`game.model.before_draw` / `game.model.after_draw`（成对，包裹一次模型 draw）；`rm.model_context(call)` → 表：`model`（模型/实例指针）、`instance_id`（本次出现序号）、`part`/`owner`（可选）、`bone_count`、`bone_matrix_addr`（guest 地址；只读快照/可 `rm.guest_read_bytes`）、`vertex_count`/`index_count`、`material`、`world_matrix`（如可得）。
   - 恢复时机：BEFORE 可临时改矩阵/顶点（后续阶段）；宿主在 AFTER 后恢复原始副本，或文档约定“临时修改只允许在 BEFORE→AFTER 间、由 AFTER 恢复”；首版只读，不写。
   - 安全：只读 `kernel_mapped` 校验；矩阵/顶点尺寸上限；回调轻量（渲染线程）；不阻塞/不做 IO。
3. **M5c 顶点/索引缓冲**
   - 只读：暴露 VB/IB guest/host 地址、大小、stride/format、count、index type；在 `after_draw` 后释放/失效。**安全同字节写回已验证**（`rm.guest_write_bytes` 写回同一 16B 再读一致，run62/63）；修改数据内容/dirty 上传/GPU buffer 同步后续阶段，需 Vulkan 后端配合。
4. **M5d 独立武器模型**
   - 先“映射/克隆现有模型”（content 的 `patches`/lookup 数据替换模型指针）；自定义网格/骨骼资源需模型格式与 archive/资源加载器支持，工作量大，放最后；与 M4 名称/图标/数值一起走真实 save 验证。

### 风险/外部依赖

- 渲染线程与队列提交时序（RM 回调在哪个线程、是否可重入）；`nvnCommandBuffer` 记录的是命令而非最终 GPU 状态；Android Vulkan/OHOS 路径需一致抽象；模型骨架偏移与 draw 调用点必须真实游戏逆向+画面验证；性能（逐 draw 回调）需基准。
- 在完成 M5a 定位前不提供占位 API，避免模组作者按错误语义开发。

### M5-4 NVN VB/IB 读取 API：`rm.nvn_draw` / `rm.nvn_draws`（2026-12-24 实机验证）

- 宿主 `runtime/nvn/cmdbuf.c` 在每次 NVN draw 录制时调用 `rm_nvn_draw_note`：记录 `what`（`arrays`/`elements`/
  `elements-basevertex`/...）、`lr`、`count`、`index_buffer`（elements 类的 NVNbufferAddress；arrays 为 0）以及绑定的
  `vb[1..vb_count] = {address,size}`（`BindVertexBuffers`/`BindVertexBuffer` 影子；最多 8 个）。最近一次和最近 16 次在
  RAM 环形缓冲（不持久化）。
- Lua API：
  - `rm.nvn_draw()` → 最近一次 draw 的表：`{generation, what, lr, count, index_buffer, vb_count, vb={ {address,size}, ... }}`，
    没有 draw 时 `nil`。
  - `rm.nvn_draws(n)`（1..16）→ 新的在前，最多 n 条（用于在 `game.update` 时找回本帧较早的模型 draw；收尾 UI draw 往往
    覆盖 `rm.nvn_draw()`）。
  - 地址是 guest NVNbufferAddress，可直接配 `rm.guest_read_bytes(addr,len)` / `rm.guest_write_bytes(addr,bytes)`（1..4096 B）。
- **实机 run62/63**（`scripts/real/mods/nvn-read`，`game.update` AROUND 每 20 帧查 `rm.nvn_draws(16)`）：
  - `gen=10341 elements-basevertex lr=dc03a0 count=118 ib=6fd20060 vb=8`：
    `ib@6fd20060=00000100020003000300040004000500`（u16 索引 0,1,2,3,3,4,4,5）、
    `vb@6fc90120=000080c2000080c200000000ffffffff`（-64.0f 等顶点数据）；
  - `gen=112596 count=376 ib=6fd20884`：`ib=14001500160017001700180018001900`、`vb@6fc97da0=5655753f...`（浮点顶点）；
  - **安全写验证**：对 `ib` 读 16B → `rm.guest_write_bytes` 写回相同 16B → 再读一致：`ib write_same=true readback_same=true`
    （run63）；未做改变数据的写入（避免破坏画面），但读写通道均已实机走通。
  - 说明：`rm.nvn_draws` 只有 16 条；模型 draw 在录制早期，若一帧 draw 很多可在更早/更频繁的 `game.update` 轮询或按需扩大环。
- 无头 `test_nvn_draw_api`：宿主 `rm_nvn_draw_note` 两次后 `rm.nvn_draw`/`rm.nvn_draws(16)` 字段与环形顺序断言 →
  **730 checks**（LuaJIT/5.4）、valgrind **650/0**。探针 `scripts/real/mods/nvn-read/`。

### 目标轮 19：`game.model.stage_draw` 独立实机验证（run64）

- 探针 `scripts/real/mods/stage-probe` 同时挂 `game.model.stage_draw`（0x71bed0）BEFORE/AFTER：
  - 进镇/加载阶段统计 `stage_before=stage_after=286`（每帧/阶段回调成对，随后任务切换仍触发）；
  - 真实 stage 模型实例：`stage\v06\v06a00\v06a00-a01..c20`（resource=0x1b8feb20 等）、`stage\m01d\m01a03d\m01a03d-k01` 等；
    均 `parent=0`、`joint_count=0`（stage 模型无骨骼，与猎人/武器模型不同）、resource 有效（+0x08 路径）；`stage_draw` 与
    `game.model.draw`（0xa94ff0）是独立命名点，BEFORE/AFTER 均真实触发。
  - 证据日志 `.work/p5-real/run64/log.txt`。
- M4 icon 追加（run65）：hook `f_c4fb58(element, rect)` 的 BEFORE，把等于 LS rect（196,324..224,352）的 rect 改成 GS
  rect（0,324..28,352），日志命中 `element=0xc3b84b0` 一次；但装备详情截图 `.work/p5-real/run65/icon.png` 可见图标仍为 LS →
  可见图标不是通过这条 `f_c4fb58`/rect 路径绘制（或另有缓存/元素）；图标替换仍未实机证明，下一步需定位装备详情图标绘制函数
  （文本/纹理/自定义 draw），探针 `scripts/real/mods/icon-test/`。**（以上为 run65 历史调查；后续 M4-3 已实现图标替换，当前状态见本文
  “可见图标替换”与“公会卡”章节。）**

---

## 8. Forge ↔ Runtime Mods 共享状态（opt-in，RM 侧/文件快照）

当前默认：**两个加载器独立、不桥接**。本文件描述按模组开发者反馈（`Relink_接口反馈_v1`）预留的
**自愿启用、宿主中介**的共享方式：**Forge 侧写快照、RM 侧只读**（不要两边各自推进蓄力/结算回槽）。

### 当前已实现（RM 侧）

- `rm.shared_set(key, value)` / `rm.shared_get(key)` / `rm.shared_delete(key)` / `rm.shared_exists(key)` / `rm.shared_keys()`（Lua；`key` 1..64 字符 `[A-Za-z0-9_.-]`，值 ≤64KiB；原子写临时文件+替换；文件位于 `runtime_mods/shared/<key>`）。
- 测试：`shared-test`（set/get/exists/keys/delete、非法 key、缺失值）→ `test-runtime-mod` **472 checks** 双后端。
- 语义：`shared_get` 缺失/非法时返回 `nil, err`；`shared_keys` 按名字排序；进程重启后保留；不跨网络同步。
- 辅助库：[`sdk/runtime-mod/lib/forge_snapshot.lua`](../sdk/runtime-mod/lib/forge_snapshot.lua)（RM 只读消费端）：`parse(raw)`、`read(rm, key)`、`is_current(snap, ctx)`；校验 `schema_version=1`、`quest_instance_id/seq/tick`、`end_reason`、旧 seq/旧 tick/换任务失效。`snapshot-test` 覆盖（488 checks）。
- 三后端：Lua `rm.shared_set/get/delete/exists/keys`；native ABI **v16** `api->shared_set/get/delete/exists`（`shared_get` 的缓冲用 `asset_free`）；WASM `rm_shared_set/get/delete/exists`（`rm_shared_get(key,kl,out,max)` 返回长度或 -1；`keys`/`count` 仅 Lua）。探针：`native_p4_mod`/`wasm_p4_mod` init 内校验（`native-p4`/`wasm-p4` 测试通过即覆盖）。
- 限制：**Forge 侧尚无写入适配器**；当前是通用 KV + k=v 约定，版本/失效规则由生产/消费双方按下面约定执行。

### 建议 schema（Forge 写 → RM 只读，ux 快照）

反馈期望字段：

```
schema_version      int      快照格式版本（不匹配则忽略）
quest_instance_id   u64      本任务实例（换任务/回标题即失效）
seq                 u64      生产端单调递增；RM 丢弃 <= 已见 seq
tick                u64      生产端逻辑时钟（同一任务内单调）
actor_id            u32      猎人/角色实例 ID（稳定，不同对象槽可区分）
move_instance_id    u64      一次出招实例（同招多段共享；重放为新 ID）
slot                u8       动作槽/段
local_frame         u16      招式中局部帧
charge_tier         u8       蓄力档位
amp_active          u8       增幅/强化状态
gauge               s32      回槽/能量（仅生产端推进；RM 只读）
end_reason          u8       0 进行中 / 1 完成 / 2 取消 / 3 被打断
```
- 写入：生产端（Forge 适配器）将 `key=value` 行（推荐，纯文本、Lua/WASM/Forge 都易解析）写入 `runtime_mods/shared/<key>`（原子替换；key 固定如 `forge.snapshot.v1`，必须含 `schema_version=1`）：
  ```
  schema_version=1
  quest_instance_id=77
  seq=5
  tick=100
  actor_id=3
  move_instance_id=9
  slot=2
  local_frame=12
  charge_tier=3
  amp_active=1
  gauge=42
  end_reason=0
  ```
  （也允许 JSON/二进制，但 `forge_snapshot.lua` 只解析 k=v。）
- 读取（RM 只读）：`local snap = assert(load(rm.asset_read('lib/forge_snapshot.lua')))(); local s, err = snap.read(rm); if s and snap.is_current(s, {quest_instance_id=myq, seq=last_seq, tick=now_tick}) then ... end`；**旧状态失效**：`end_reason != 0`、换任务、`seq` 不递增、`tick` 超过 `max_age_ticks`（默认 60）均返回 false；RM 不反写 gauge/结算。生产端停用/换区/任务结束应写 `end_reason != 0` 或停止更新。
- 生命周期：`seq` 单调（每快照 +1）；超过 1s（或 N 个逻辑 tick）未更新视为失效；`end_reason != 0` 后旧状态不可再用。
- 安全/独立：只共享显式数据（不共享指针/内部对象）；不启用时不产生任何共享；Forge 侧适配器可由 Forge 插件按上述 schema 写同一文件（若 Forge 写宿主文件受限，可改为 Forge 写 guest 共享块，RM 侧再读；需要双方约定并单独验证）。
- 状态：RM 侧 KV + 测试已完成（M3 部分）；Forge 适配器/实际联调由项目方/外部验证。

### 后续可做

- native/WASM `shared_*`；`schema_version` 校验辅助函数；guest 共享块（固定布局 + magic/version + 地址发布）供无法写宿主文件的 Forge 插件使用；真实 Forge 插件联调。

---

## 9. Optional Runtime Mods host exports: panel focus & scoped Forge companions

These two exports are independent of the frozen Native API v17 table (see
`RUNTIME-MODS-NATIVE-ABI-POLICY.md`). Resolve them by name at runtime (on Windows `GetProcAddress(GetModuleHandleW(NULL), ...)`;
on Linux `dlsym(RTLD_DEFAULT, ...)`). Types are in `runtime/mod_native_scoped.h`; a missing symbol means the capability is
unavailable and an older launcher can still load the mod. Nothing in `RmHostApi` changes.

### `rm_native_panel_focus_v1` (settigs/editor foreground)

`typedef int (*RmNativePanelFocusV1)(const RmHostApi *, int handle, int focus);`

- Add an interactive panel from a settings action, then call `focus(api, handle, 1)` to request foreground. The host checks
  ownership (handle belongs to the calling mod), that the panel is active and interactive (HUD panels are not focusable) and
  returns `1` on success, `0` otherwise. The most recent request wins.
- `focus(api, handle, 0)` queries liveness; it returns `1` while the panel is still open, including while temporarily hidden.
  Clear stale handles before opening a new panel.
- F1 alternates between the editor and the Settings page while preserving the current Settings submenu (the editor's state
  stays in memory). Escape or the panel window's close control dismisses the editor and returns to Settings.
- Hidden panels are not drawn; keep persistence and cleanup in `host.frame` / shutdown callbacks rather than in panel draw.
- The host-side hook for the overlay is `int runtime_mods_ui_panel_focus(uint64_t *seq)` (returns the visible index of the
  most recently focused live panel, or `-1` when none; `*seq` is its focus sequence). Panel accessors in `runtime_mod.h`
  (`runtime_mods_ui_panel_pos/size/input/page` and `runtime_mods_ui_draw_hud`) take visible indices; `45fc1de` fixes them to
  stay by visible index after another panel (for example a HUD) closes. Handles passed to the focused export are
  mod-facing handles (1-based), not visible indices.

### `rm_native_forge_v1` (scoped Forge companions)

`typedef const RmScopedForgeV1 *(*RmNativeForgeV1)(void);`

Call it and verify a non-null table with `abi == 1` and `size >= sizeof(RmScopedForgeV1)`. **Only use this service with trusted
guest plugins.** It is a compatibility feature for Forge-ecosystem companions (for example appearance-linked weapon effect
NROs); it is not a sandbox and it cannot roll back arbitrary game writes.

Lifecycle (all calls on the game thread; owner-bound handles):

1. **`stage(api, basename, bytes, size)`** during `rmod_init`: the host copies the NRO image, reserves Forge plugin space and
   returns a positive owner-bound handle (or negative `RM_SCOPE_*` error). No guest entry point runs yet. A globally loaded
   name has priority; separate staged packages may reuse the same basename without publishing symbols to each other.
   Stage only during `rmod_init`.
2. **`asset(api, handle, guest, utf8_path)`** in `host.frame` before the first `tick`: bind an exact `app:/nativeNX/...`
   (or `rom:/...`) guest path to a trusted UTF-8 host filename; the owner resolves the filename. Matching reads through the
   supported Forge file APIs use this package's copy; close guest file handles promptly.
3. **`views(api, handle, items, count)`** optionally in `host.frame`: replace up to 12 short reads (1–64 bytes each, disjoint
   ranges) of heap data for this plugin only; `count = 0` clears all aliases. Only interpreter loads fully contained in a
   range see the alias; writes, host functions and other plugins see real memory.
4. **`tick(api, handle, seconds)`** once per `host.frame` with elapsed seconds while equipped. The first call follows Forge
   initialization conventions; later calls reuse state. `0` means success; stop on a negative result.
5. **`stop(api, handle)`** when unequipped or during shutdown. Updates and GUI callbacks cease and managed Forge hooks forward
   to their predecessors. **Code, hook entries and guest globals remain resident until process exit**; there is no hot
   unload or automatic reversal of plugin effects. Provide a resource-only fallback when this export or a required feature is
   absent.

Supported subset: frame updates, managed Forge hooks, basic input and logging, read-only asset access, and supported ImGui
entry points. Unsupported imports, static initialization arrays, TLS and NVN callbacks are rejected. See `RM_SCOPE_*` in
`runtime/mod_native_scoped.h` (`INVALID`, `DUPLICATE`, `FULL`, `UNSUPPORTED`, `VERSION`, `HOOK`).

### Review / validation notes (2026-12-24)

- Ported to master from PR #14 (`45fc1de` + `effe62a`); the PR branch also carried older superseded ABI commits
  (`rm_native_guest_arena_stats`, `rm_native_query_interface`, old `rm_native_guest_call_ex` signature). Those are **not**
  part of this change: master already has the typed `rm_native_guest_call_ex`/`rm_native_guest_call_fp_ex` (PR #8/#9) and
  guest callbacks (PR #13), so dropping the stale commits avoids a name/signature collision and keeps the 24 existing
  exports. The export list is now 26: adds `rm_native_panel_focus_v1`, `rm_native_forge_v1`.
- Linux verification (maintainer, 2026-12-25): ported to master (`204f862`), `make -j8` build OK, `make ci` **730 checks** double
  backend, valgrind **650/0**, `tools/check_host_symbols.py` 30 exports. Panel focus tests are aligned with `c9e4193`:
  `tests/native_p4_mod.c::on_page` resolves `rm_native_panel_focus_v1` via `dlsym`/`GetProcAddress` and checks liveness +
  HUD rejection + page focus (printing `native page` only on success); `test_native_p4` checks the host focus index after
  drawing the page (no guest-memory pointer bridge). `rm_native_forge_v1` runtime execution is exercised by the Windows tests from the PR author (Hunter Wardrobe /
  Anime Toon / 10 weapon NROs / outfit fixture); Forge companion execution requires trusted guest NROs and is not exercised
  on Linux in headless tests; Android/multiplayer remain untested. F1 focus UI/Windows GUI behavior inherits the author's
  Windows validation, not re-captured on Linux. Stale branch commits (arena stats/query interface/old guest_call_ex) were
  dropped in the merge to keep master's typed guest_call_ex and 24 existing exports intact.

### Latest PR state (`c9e4193`)

Author's latest PR commit `c9e4193` ("Limit the pull request to panel focus and Forge companions") trims the branch to
exactly these two features and drops the older `rm_native_guest_arena_stats`/`rm_native_query_interface`/old
`rm_native_guest_call_ex` commits; our merge (`204f862` + alignment) already matches that scope. Tests are aligned with
its cleaner approach: `tests/native_p4_mod.c::on_page` resolves `rm_native_panel_focus_v1` via `dlsym`/`GetProcAddress` and
checks liveness + HUD rejection + page focus, printing `native page` only on success; `test_native_p4` checks the host
focus index after drawing the page (no guest-memory pointer exposure). Linux: `make ci` 730 checks, valgrind 650/0.

---

## 10. Runtime Mod 审核清单与 `rmod_audit.py`（P3）

> 信任模型：**运行 mod = 信任 mod**（类似 MC Java 版）；没有沙箱/权限门槛。本清单用于**发布前审核/仓库上架**，不是安全边界。
> 配套工具：`rmod_check.py`（静态正确性）、`rmod_audit.py`（风险/审核报告）、`rmod_pack.py`（sha256 + ed25519 签名 + index/install）。

### 1. 风险分级（审计自动扫描）

| 级别 | 能力 | 为什么需要人工看一眼 |
|---|---|---|
| **high** | `guest_*`（读写/调用/扫描客机内存）、`patch_add/remove`（托管字节补丁）、`hook_insn`/`insn_*`（指令级钩子）、`kind=native`（宿主 `.so/.dll` 进程内运行） | 可改客机代码/数据/任意内存；native 崩溃=进程退出码 25；需要作者说明用途/范围/回退方式 |
| **medium** | 入口钩子 `hook`/`hook_add`、事件 `event`/`event_add`、自定义 UI 面板、`game.*` 命名点 | 影响游戏逻辑/输入/性能；检查是否每帧重活、是否短路/覆盖他人写入；UI 回调是否异常 |
| **low** | F1 设置/配置/locale、日志/通知 | 一般安全；检查默认值/持久化/文本长度 |

`rmod_audit.py` 会扫描 Lua/C/Rust/WASM 源（以及 `.so`/`.wasm` 字符串）里的这些 API，输出 `risk`、命中位置（`file:line`）、`rmod_check` 结果和文件列表；只做提示，不阻止运行。

### 2. 发布前审核步骤

1. **静态检查**：`rmod_check.py MOD_DIR`（manifest/api/game/版本/依赖/locale/未知 API/事件/WASM/AOT magic）。
2. **风险审计**：`rmod_audit.py MOD_DIR [--json]`；high 项逐条确认：
   - `guest_*`：地址是否来自 `point_addr/game_base` 或受控扫描？是否有边界检查/回退？
   - 补丁：是否落在数据区？代码补丁是否同一函数内、是否自测？与别的 mod 重叠字节是否相同（相同合并/不同冲突）？
   - 指令钩子：是否必须？优先入口/命名点；钩子函数整函数解释，性能是否可接受？
   - native：崩溃归因；是否有 `rmod_last_error`；是否只在必要时用 native（低延迟回调/宿主能力）？
3. **打包/签名**：`rmod_pack.py keygen --out keys` → `pack MOD -o repo/id-ver.rmod --ed25519-key keys/ed25519.key` → `verify --ed25519-pub` → `index repo/ --ed25519-pub`。
   - 发布者公钥指纹随仓库/文档分发；私钥离线保存；HMAC `--key` 仅作离线/内部过渡。
4. **仓库索引/安装验证**：`rmod_pack.py install repo/index.json id --dest runtime_mods --ed25519-pub keys/ed25519.pub`（校验 index sha256、签名、逐文件 hash、`rmod_check`、安全路径；`--force` 才覆盖）。
5. **实机 smoke**：F1→模组→运行时模组 看 `Failed`/`kind=`/冲突页/最近错误；`log.txt` 查 `[rm:id]` 与 `conflict:`；多 mod 同场验证（见 `benchmarks/`、`docs/RUNTIME-MODS-GUIDE.md`）。
6. **版本/兼容**：`api=1`、`game=1.4.0`；依赖范围；`docs/EXIT-CODES.md`（native 崩溃 25）。
7. **变更日志/说明**：README 写明用途、风险 API、默认值、与 Forge 共存方式、卸载/关闭方法。

### 3. 冲突/合并语义审核要点

- **同点同参数/返回值的两个 mod**：
  - **读-改-写（RMW）自动合并**：A `set_arg(0, arg(0)+10)`，B `set_arg(0, arg(0)+100)` → `+110`（按顺序复合）。
  - **相同绝对写自动合并**：都写 7 → 7，无冲突。
  - **不同绝对写（覆盖）不会算术合并**：后写生效（last-wins），记录 `RM_CONFLICT_HOOK_WRITE`（`rm.manage.conflict.N`，详情含点/槽/双方值）——审核时要求作者改为 RMW 或约定优先级。
  - BEFORE/AROUND：priority 大者先、同 priority 先注册先；AFTER：priority 小者先、同 priority 后注册先（LIFO）；所以“最后写”由该顺序决定。
- **补丁**：不重叠都生效；重叠且字节相同合并；不同字节冲突（first-writer 保留，`RM_CONFLICT_PATCH_BYTES`）；移除按原始字节+剩余层重算。
- **REPLACE**：第二个 REPLACE 冲突拒绝（`RM_CONFLICT_REPLACE_MULTIPLE`）；覆盖 Forge/端口既有 detour 默认拒绝（`RM_CONFLICT_REPLACE_DETOUR`），`rm.OVERRIDE` 才允许并记录。
- **AROUND 短路**：未 `call_next` → `RM_CONFLICT_SHORT_CIRCUIT`（仍生效，审核需确认意图）。
- **事件**：所有订阅者都执行（各自独立，无共享写）；缓存/顺序审查即可。
- **指令钩子**：同 PC 多处理器按 priority 全部执行；参数写入遵循同一 RMW/覆盖规则与 `RM_CONFLICT_HOOK_WRITE`。

### 4. 自动化/CI 建议

```sh
make ci                         # scripts/ci.sh 等价：test-rmod-sdk + test-runtime-mod(LuaJIT) + RM_LUA=lua54 test-runtime-mod
make test-runtime-mods          # + settings-panel/locale 回归（342 checks/后端、极限/冲突/UI/AOT）
make test-rmod-sdk              # rmod_check + rmod_pack(7) + rmod_new(4) + rmod_audit(3) + 示例
make leak-runtime-mod           # valgrind（RM_TEST_SKIP_WASM=1）：285 checks、0 errors、0 bytes at exit
make bench-hooks-game           # 真实游戏 RM vs Forge 钩子基准
python3 sdk/runtime-mod/rmod_audit.py repo/mods/* --json > audit.json
```
- GitHub Actions：`.github/workflows/ci.yml`（ubuntu-24.04：clang/cmake/valgrind + `pip install cryptography` → `test-rmod-sdk` → 双后端 `test-runtime-mod` → `leak-runtime-mod`）。
- 每个发布 PR 跑：`rmod_check` + `rmod_audit` + `rmod_pack verify` + 实机 smoke；高风险 mod 要求双人 review + 作者说明。
- 长跑：`docs/archive/RUNTIME-MODS-VS-FORGE.md`/`RUNTIME-MODS-STATUS.md` 记录 32s 8 mod + ForgeBench 同场（0 失败、无错误/冲突；RSS 增长与无 mod 基线对比见状态表；更长/valgrind 泄漏归因仍待做）。


### 文档与证据同步（2026-12-25 起）

审查/合并 PR 或新增功能时，除代码/测试外还需检查：
- `docs/README.md` 索引与权威顺序；当前状态/计数以 `RUNTIME-MODS-STATUS.md` 顶部快照为准（测试数字/导出数/ABI 版本）。
- `python3 tools/check_docs_links.py`（已接入 `make test-docs-links` 与 CI）必须 0 断链。
- 平台/功能状态声明以代码/构建脚本/验证记录为准（例如 HarmonyOS PC：`PLATFORM=ohos-x86_64` + `ohos/ohos-x86_64.mk`；README/FAQ 多语言同步）。
- 历史阶段报告/一次性交接单放 `docs/archive/`；新实机证据放 `docs/evidence/` 并登记到 `docs/evidence/README.md`。
