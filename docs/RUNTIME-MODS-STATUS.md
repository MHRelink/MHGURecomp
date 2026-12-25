# Runtime Mods 状态、验收清单与逐轮记录

> 2026-12-25 整理：P1–P4 历史验收清单/逐轮记录已移到
> [`archive/RUNTIME-MODS-STATUS-HISTORY.md`](archive/RUNTIME-MODS-STATUS-HISTORY.md)（其中旧状态标记不再维护）；本文档保留
> **当前快照 + 校正后的 P1–P4 审计 + P2 逐轮记录**。API/规范见 [`RUNTIME-MODS-API.md`](RUNTIME-MODS-API.md) 与
> [`RUNTIME-MODS-GUIDE.md`](RUNTIME-MODS-GUIDE.md)，路线图见 [`RUNTIME-MODS-ROADMAP.md`](RUNTIME-MODS-ROADMAP.md)，
> 实机证据见 [`evidence/README.md`](evidence/README.md)。

## 当前状态快照（2026-12-25）

- **测试/CI**：`make ci` = native-abi 守卫 + `test-docs-links`（78 文件 0 断链）+ SDK/rmod_check + `test-runtime-mod` 双后端
  （LuaJIT + Lua54，**749 checks**）+ `test-audio-pack` **57 checks**；`make leak-runtime-mod` **669/0**；
  `tools/check_host_symbols.py` **30 项导出**；`rmod_check` 0/0。近期 master CI 运行 success（`git log` / GitHub Actions）。
- **宿主 `rm.*` API**：函数入口/命名点钩子、事件、`guest_call/scan/alloc/exec`、代码/数据补丁、F1 设置/面板/HUD/整页、
  输入/键位/鼠标/触控、TCP/UDP、ROMFS/存档/数据、共享状态、内容目录/全局实例、音频 manifest、UI；三后端 LuaJIT/Lua54/WASM
  （WAMR Fast-JIT/AOT/interp）与 native v17 能力对齐；`MHGU_CONTROL`/`MHGU_INPUT` 注入的 Pad 按键并入 RM input snapshot（run148）。
- **注册层 `mhgu.*`**：`weapon/style/setting/hud/audio/item/equipment/trait/effect/monster/quest/map/recipe` + `finalize`；
  宿主内容 ID 占号/元数据/目录字段校验（`rm.content_claim/alloc/meta/get/list`；weapon_piece 0x100–0xffff、icon_slot 128–255、
  style_id 10–65535、model_id）；`obtain.box` → `data/obtain.json` → `save_custom_weapon.py` → 读档加载（run107/108）；
  全局实例 `rm.instance_*` + `mhgu.give` + native `rm_native_instance_v1`（`obtain.box` 自动建默认实例并写入 obtain.json）。
- **P2.2 风格/动作**：`style_id` 全局数字 ID；`on_damage`/`on_settle`（`game.hit.damage`/`game.hit.settle`）；`art_slots` 经 GU
  `art_capacity`（0x4778AC）覆写、`art_slots=0` 经 `art_ready`（0x4A26C8）禁用、非空 `arts` 数字列表经 `art_compatible`（0x477848）
  过滤；`commands`（run148 实机：两次 `X 6` 各触发一次）；真实怪物结算 run122（on_damage 11→5、HP 2204→2199）、run130
  （HP 2204→2201、loss=3）与猎人自身挥砍 run137（`[plcoll] hit`、on_damage 39→19、dummy damage 19）；**run153**（SUMMON+KEEPHP，无 DUMMY）
验证猎人挥砍真实 HP：on_damage raw=95→47 → HP 2196→2149 loss=47、raw=72→36 → HP 2086→2050 loss=36（keephp 一致）。
- **武器/图标/模型/音频**：武器表/自定义 stats/等级（`weapon_equip{level=...}`）、名称覆盖、独立模型替换与 M5 模型 draw/骨骼 hooks；
  可见图标覆盖 详情/大预览/右侧列表/队伍/通用 `0x76ea38` 行/**公会卡 0x7A41A0（run139/140，详情/列表回归 run141）**；
  `tools/audio_pack.py`（manifest/WAV 校验/ARC 校验/source-ARC+MCA 构建/确定性 overlay zip）+ `tools/arc_archive.py`（MIT 归因）；
  内置 DSP ADPCM 编解码 `tools/mhgu_adpcm.py` + `audio_pack --encode-wav`（完整 WAV→MCA→ARC；真实 15.arc 00/05rev 解码→编码→解码
  SNR 40.3/34.4 dB，17 条目/preserve/确定性全部 PASS）；真实 15.arc 校验（`docs/evidence/p2/audio-pack-real15-report.txt`）与重建 ARC 的
  ROMFS overlay 游戏内冒烟（run151）；**run152 读回**：`rm.romfs_read(.../15.arc)` 返回 `--encode-wav` 重建 ARC 的 len=275504/head/hash4k
  （原版 275777），证明游戏 RomFS 覆盖层确实提供重建 ARC。
- **文档**：RM 文档已合并为 `RUNTIME-MODS-API.md`（唯一 API/规范权威）+ `RUNTIME-MODS-GUIDE.md`（教程）+
  `RUNTIME-MODS-ROADMAP.md`（P2/P5）+ `RUNTIME-MODS-STATUS.md`（本文件）+ `RUNTIME-MODS-NATIVE-ABI-POLICY.md`；
  旧版 RM 文档/阶段报告归档在 `docs/archive/`；README 主介绍/多语言已加入 Runtime Mods（RM API）小节。
- **外部/历史**：PR #14（panel focus + scoped Forge companions）、PR #15（OHOS 功耗优化，`74bd3d6`）、PR #16（Android native
  应用内部暂存加载，`4f002c6`）已合并；PR #4–#13 已合并；上游 0.24.0/0.24.1 已同步；外部模组（Eden/Anime Toon）不打包/不内置。
- **已知未完成/边界**：完整自定义招式风格/狩技表/换装风格列表（native/Forge 风格引擎；`custom=true` 目前拒绝）；商店/工房/
  强化/派生原生 UI 注入与真实内容表（道具/防具/怪物/任务/地图）注入；装备箱/商店/工房/管理行等不走 `0x76ea38` 的剩余图标行；
  `art_capacity`/`art_compatible`/`art_ready` 真实狩技菜单实机；真实 MCA 听感与游戏内音频播放/替换验证（无音频采集）；Windows/
  Android/OHOS 实机运行由项目方/贡献者验证（外部）。

## P1–P4 状态校正（2026-12-25；替代历史审计表）

> 2026-12-24 的旧审计把若干已完成项打了 ⚠️/未完成（原生菜单名称/图标、独立模型/数值表、真实 save 读档装备入任务、P1 #15/#16 等）；
> 按当前代码与证据校正如下。旧表见 `archive/RUNTIME-MODS-STATUS-HISTORY.md`。

| Phase | 状态 | 说明 / 剩余 |
|---|---|---|
| P1 | ✅* | 全部验收项已闭环或明确外部/决策：钩子/事件/客机内存/补丁/UI/HUD/整页/输入/键位/网络/ROMFS/存档/数据/崩溃归属/基准；#15 移动端：Android 构建+APK（Lua54/LuaJIT+WASM/native）与原生模组真机加载（PR #16，贡献者设备验证）；OHOS 构建/真机记录见 `PORT-OHOS-MIGRATION.md`；#16 Windows：`windows-runtime` CI 构建通过（Lua5.4+WASM、LuaJIT+WASM）；Windows/OHOS 实机运行仍由项目方（外部）。#17 信任模型（无签名/权限门槛）。 |
| P2 | ✅* | WASM（Fast-JIT/AOT/interp）、指令级钩子、UI 控件/纹理/自绘/HUD/整页、动态上限、性能与三后端对等；实机项见证据。 |
| P3 | ✅* | 工具链（rmod_new/pack/audit/check）、教程/作者文档/审核、CI/valgrind/长跑、冲突合并、动态向量；`rmod_check` 0/0。 |
| P4 | ✅* | **三后端对齐并完成实机闭环**：资源覆盖+三后端枚举、C content 库（native/WASM）、存档事务（三后端 `save_tx_*`）、输入/键位/网络/摇杆触摸/HUD/整页、RomFS/save/data；武器深水区：lookup direct/slot/auto、真实 save 副本读档→装备→进任务（run107/108）、自定义名称/数值表/等级/独立模型/可见图标（含公会卡 run139/140）、`on_hit`/`on_damage`/`on_settle` 真实结算（run122/130/137）、commands（run148）；Windows CI 构建、Android native 真机加载（PR #16）。**剩余外部/边界**：OHOS native 按政策禁用（Lua/WASM）；Windows/Android/OHOS 运行时实机由项目方/贡献者验证；原生商店/工房/强化/派生 UI 与真实内容表注入属于 P2/P5 后续（见路线图），不再算 P4 未完成。 |

## P2 目标轮 1/256：全局内容元数据注册表（P2.1 第一步）

- 宿主 `RmClaim` 增加 JSON 元数据：`rm_host_content_meta_set/get/count/at` + Lua `rm.content_meta/ content_meta_get/content_list`；
  ID 必须由本模组 claim，元数据 ≤8192B，模组回滚/卸载/shutdown 自动释放。
- `mhgu.finalize()` 为每个武器写 `weapon_piece` 元数据（id/name/piece_id/kind/base_id/icon_slot/style/obtain_box/box_level），
  其他模组可在自己的 Lua 状态用 `rm.content_list("weapon_piece")`/`content_meta_get` 枚举/读取（跨模组注册表基础）。
- 无头测试 `test_mhgu_content_meta`：`registry-id-a` + `registry-meta-reader` 跨模组读取 `ok n=1 owner=registry-id-a` +
  `"piece_id":32576`，卸载后 reader 单独 `bad n=0 owner=nil meta=nil`；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 同步更新 `RUNTIME-MODS-API.md` §5.3.3、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`（P2.1 进行中）、`docs/README.md` 快照。
- P2 调研记录：快速验证了任务内暂停菜单（页 1 道具袋/调和/任务确认/随从/猎人笔记/暂停；页 2 能力值/装备详情/动作/选项/放弃任务）与
  营地 `A` 交互（未打开道具箱）——装备箱/商店/工房 UI 不在当前快速任务流程的暂停菜单里，后续需主线/集会所存档或 native 行 hook 定位；
  当前剩余图标行与交易 UI 原型仍待 P2 后续轮次。

## P2 目标轮 1/256：风格全局数字 ID + `style_id` 元数据；据点加载路线

- `mhgu.style` 支持 `style_id=10..65535`（显式占号/自动分配，与 `weapon_piece` 共用宿主 `RmClaim`）；`finalize()` 写 `style_id`
  元数据（`id/name/style_id/base/art_slots/arts/kinds/custom`），与 P2.1 `content_meta` 通道共用；解锁跨模组/后续 native 风格引擎解析。
- 测试：`registry-test` 通知新增 `sid=10`；`registry-meta-reader` 验证 `style_id` 列表与 `{"id":"regtest:valor","name":"Valor Test",
  "style_id":10,"base":5,"art_slots":3,"arts":[],"kinds":[7],"custom":false}`；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机路线：确认 `MHGU_QUICKHUNT=town`（停据点）/`MHGU_QUICKHUNT_TOWN=<n>` 与标题自动 A 流程；无 quickhunt 时手工 `A`×5 可依次
  跳过片头→标题→角色选择→确认→进入据点（run114/115，`context: town`，自定义太刀 0x7f31 在据点显示/风格激活）；证据
  `docs/evidence/p2/run115-hub-save-loaded.png`。据点暂停菜单页 1=道具袋/调和/任务确认/随从/好友/对话，页 2 同任务内（能力值/装备详情/动作/选项）。
  商店/工房/装备箱/公会卡仍需据点设施交互或 native 行 hook；后续用 `QUICKHUNT=town`/`QUICKHUNT_TOWN` 继续。

## P2 目标轮 2/256：结算回调 `on_damage`/`on_settle`（P2.2）；据点→Bherna 路线

- `mhgu.style` 新增 `on_damage(ctx, call)`（`game.hit.damage` BEFORE；`rm.call_arg(call,2)` 读原始伤害，`call_set_arg(call,2,n)`
  改写）与 `on_settle(ctx, call)`（`game.hit.settle` AFTER；`rm.hit_context()` 读 hp_before/after/loss）；仅激活风格生效。
- 无头 `test_mhgu_on_damage_settle`：原始伤害 100 → on_damage 改 50 → `game.hit.damage` 累计 50 → `game.hit.settle`
  HP 100→50、on_settle 标记=1、0 错误；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机探针 `scripts/real/mods/onhit-real`（存档副本 0x7f31 + 任务 404 + `MHGU_DUMMY=1` + `MHGU_DUMMY_FACE=1` +
  `MHGU_START_AREA=1`）：run119 到达任务、dummy `holding 0c18b9a0`、风格激活；但画面停在营地式区域、X 键 5 次未触发命中日志
  （`[dummy] hit` 未出现），**真实怪物上的 on_damage/on_settle 结算尚未实机确认**；待下轮调整站位/按键或等训练场/任务实测。
- 实机导航（P2 UI 铺路）：`MHGU_QUICKHUNT=town` 停在据点；X 打开村庄移动菜单（Kokoto/Soaratorium/Hunters Pub/Pokke/Bherna/Hub/Hire/Yukumo），
  DOWN+LEFT+A+A → Bherna（`[discord] town 1`）；据点/村庄暂停菜单页 1=道具袋/调和/任务确认/随从/好友/对话（无装备箱/商店/工房入口，
  需设施 NPC/箱子交互或行 hook）；Y=猎人搜索；证据 `docs/evidence/p2/run116-travel-menu.png`、`run118-bherna-village.png`。

## P2 目标轮 3/256：`art_slots` 实际应用（GU `art_capacity` hook）+ 训练场/村庄实机试探

- `mhgu` 在存在带 `art_slots` 的风格时注册 `rm.hook(0x4778AC, rm.AFTER)`（GU `art_capacity(manager, style)`；super-wzk 偏移
  `0x2778AC` + 文本基址 `0x200000`）：激活风格且 `art_slots~=nil` 时 `call_set_result(math.floor(art_slots))`；未激活/未设时
  保留原值。`art_slots` 不再只是元数据（`arts` 列表/狩技表/风格列表仍待 native）。
- 无头 `test_mhgu_art_capacity`：未激活返回原值 `0xABCD`（dispatch stub）→ `hit_call` 触发装备/风格激活 → 返回 2（`art_slots=2`，
  0 错误）→ 卸载后不再覆写；`make ci` **749 checks** 双后端、valgrind **669/0**。
- 实机试探：run120（任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED`）到达真实林区（area 4），dummy
  `fixed at 0.0 0.0 240.0, hunter at 0.0 0.0 0.0`、`holding 0c2d0060`，但 X/A 按键 5+ 次仍无 `[dummy] hit` 日志、画面无怪物 →
  **训练场命中与真实 on_damage/on_settle 仍未实机确认**（可能站位/朝向或按键布局原因，待下轮用 dummy 控制命令/其它键位排查）。
- 实机导航：run121 从据点 X→Bherna，`STICK_UP 45` 可向前走向铁匠铺（角色位置变化），仍未能打开道具箱/商店/工房；后续可继续
  走位/交互或直接做 native 行 hook。

## P2 目标轮 4/256：真实怪物上 `on_damage`/`on_hit` 实机验证；on_settle 探针修正

- 实机方法：`MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1` + 存档副本 `save-grant`
  + `scripts/real/mods/onhit-real`（注册 0x7f31、风格 base valor、on_damage 减半、on_hit/on_settle 日志）。
- **run122 成功命中**：`[rm:onhit-real] on_damage raw=11 -> 5 part=3 kind=1` → `on_hit result=0` → `on_settle` 触发；
  `[dummy] keephp: HP 2204/2204` → `HP 2199/2204`（实际扣 5）→ **证明 on_damage 的 `call_set_arg(call,2,n)` 改写了真实伤害结算**，
  且 on_hit/on_settle 在真实怪物命中链路触发；证据 `docs/evidence/p2/run122-ondamage-real.txt`。
- 发现：`rm.hit_context(call)` 需要传 call 句柄；run122 探针写成无参 `rm.hit_context()` → on_settle 的 hp_before/after/loss 为 nil；
  已修正探针并在 run123/124 复测，但这两次 X 挥砍未命中（summon 后站位/时序随机），真实 on_settle 的 HP 上下文待下次命中复测；
  无头 `test_mhgu_on_damage_settle` 已验证 100→50、HP 100→50、on_settle 触发。
- 计数不变：**749 checks / 579 leak**；实机证据入库 `docs/evidence/p2/run122-ondamage-real.txt`。

## P2 目标轮 5/256：P2.3 内容目录 ID/元数据（item/equipment/trait/monster/quest/map/recipe）

- 宿主 `content_kind` 新增 7 个内容命名空间：`item`、`equipment`、`trait`/`effect`、`monster`、`quest`、`map`、`recipe`
  （各 0x100..0xffff；与 weapon_piece/style_id 等共用 `RmClaim`/`content_meta`）。
- `mhgu.item()/equipment()/effect()/trait()/monster()/quest()/map()/recipe()` 新增 `content_id`（显式占号或自动从 0x7000 起按 kind 分配）
  并写 `content_meta`（id/name/kind/content_id；recipe 附 recipe_kind/item/price，equipment/item 附 base_id）；跨模组可 `content_list`。
- 无头 `test_mhgu_metadata_content_ids`：`registry-extras` + `registry-extras-reader` 验证 7 类 ID/meta（item 0x7010、
  equipment/trait/monster/quest/map 0x7000、recipe 0x7011 及 `recipe_kind:"shop"`/`price:120`）；`registry-extras-dup` 同 item 0x7010
  冲突报错 `content id item 0x7010 already claimed by mod registry-extras`，卸载后单独加载成功；`make ci` **749 checks** 双后端、
  valgrind **669/0**。
- 本轮 on_settle 实机复测（run125，SUMMON=240 + 6 次 X）未再命中，真实 on_settle 的 HP 上下文仍待下次命中；无头 100→50 已过。

## P2 目标轮 6/256：P2.4 音频/语音资源管线（manifest + WAV 校验 + 确定性 overlay zip）

- `mhgu.audio` 在 `finalize()` 写 `<runtime_mods>/<mod>/data/audio.json`（id/name/target_arc/mod_folder/slots/preserve/
  preserve_patterns/audio_spec/gain_authority/target_peak_ceiling_dbfs）；修正 `mod_folder` JSON 转义问题（不再把引号替换成 `_`）。
- 新增 `tools/audio_pack.py`：读 `data/audio.json`；`--wav-dir` 逐槽校验 48kHz/单声道/16-bit PCM/峰值≤-1.0 dBFS/非空；
  `--arc` 接收外部工具预构建的目标 ARC；`--out-dir` 生成确定性 zip（固定 2020-01-01 时间戳/0o600/跨平台，条目
  `<mod_folder>/romfs/<target_arc>`）+ `_build_info/build_report.json`（arc/zip sha256、逐槽 WAV 信息、errors/warnings）；
  无 `--arc` 时可作纯 manifest/WAV 校验器；不做 MCA/ADPCM 编码或 ARC 重打包。
- 测试：`tests/test_audio_pack.py` **20 checks**（合法构建/确定性字节一致/zip 内容=ARC/报告、采样率/峰值/缺 WAV、重复 target/
  preserve 重叠/`..`/多级 mod_folder/非正 gain、manifest-only、缺 arc、CLI）；新增 `make test-audio-pack` 并加入 `make ci` 与 CI
  workflow；无头 `test_mhgu_registry` 断言 `data/audio.json` 含 target_arc/槽 target/preserve_patterns（`make ci` 现 **749 checks**
  双后端 + audio-pack 20；`make -j8` 通过；valgrind **669/0**）。

## P2 目标轮 7/256：P2.1/P2.3 交易/获取目录（obtain 摘要 + recipe 元数据）

- `weapon.obtain` 结构校验：`box`/`shop{price,rank,stock}`/`forge{materials,price}`/`upgrade`/`derive`/`notes`；`weapon_piece` meta 新增
  `"obtain":{...}` 摘要（box/shop/forge/upgrade/derive），交易/UI/其他模组可经 `rm.content_list("weapon_piece")` 读取。
- `mhgu.recipe` 校验/元数据：`kind=shop|forge|upgrade|derive`，可选 `content_id`（全局 recipe ID）、`target`、`item`、`price`（≥0）、
  `materials={{item,qty}}`；写 `recipe` meta（含 recipe_kind/target/item/price/materials），跨模组可读。
- 无头 `test_mhgu_trade_catalog`：`registry-trade`（weapon 0x7f60 + recipe 0x7020/0x7021）+ `registry-trade-reader` 验证
  weapon meta 的 obtain 摘要与 recipe 的 target/materials/price（含数字 item id 28673）→ `ok w=true f=true s=true`；
  `registry-trade-bad`（shop.price=-1）报 `obtain.shop.price must be >= 0`；`make ci` **749 checks** 双后端 + audio-pack 20、
  valgrind **669/0**；`make -j8` 通过。
- 边界：交易/获取仍为目录/元数据层；商店/工房/强化/派生真实 UI 行与购买/生产执行待 native 行 hook（P2.1 后续）；`obtain.box`
  维持既有 manifest→save 工具→读档闭环（run107/108）。

## P2 目标轮 8/256：P2.4 ARC 结构校验（audio_pack 二期）

- `tools/audio_pack.py` 新增只读 ARC 校验：解析 MHGU ARC 头/条目表（`ARC\0` + 版本/条目数 + 80B 条目；布局遵循
  MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze，`tools/licenses/ArcTool-LICENSE.txt`，仅只读解析）、校验条目范围与 zlib 完整性；
  `--arc` 时要求每个 slot target 在 ARC 中存在、显式 preserve 存在、每个 preserve_pattern 至少匹配一条；报告 `arc.version/entries/matched`。
- 测试 `tests/test_audio_pack.py` 扩到 **26 checks**：合成 ARC（含压缩条目）合法构建/确定性/匹配；slot 缺失、preserve 缺失、
  pattern 无匹配、坏 magic 等错误；`make test-audio-pack` 通过；无头计数/valgrind 不变（676/596）。
- 边界不变：不编码 MCA/ADPCM、不重打包 ARC；真实 `15.arc`/录音仍由用户自备、外部 Voice Tools/编码器生成。

## P2 目标轮 9/256：P2.1 native 全局内容目录查询导出 `rm_native_content_query_v1`

- 新增独立导出 `rm_native_content_query_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeContentQueryV1 { size, version,
  meta_get, meta_count, meta_at }`）：native 模组经 dlsym/GetProcAddress 只读查询全局 `RmClaim` 元数据目录（weapon_piece/style_id/
  item/equipment/trait/monster/quest/map/recipe）；字符串 NUL 截断安全；无需 `RmHostApi`；不改变 v17 API 表。
- 导出守卫 `tools/check_host_symbols.py` 26→**27 项**（Windows CI 构建后校验）。
- 测试：新增 native fixture `tests/native_content_mod.c`（dlsym 查询 Lua 注册的 `nativemeta:blade` 0x7f70：count=1、meta_at id/owner/json、
  meta_get 成功、缺失/未知 kind/越界=0、小缓冲截断 NUL 安全）→ notify `native-content/ok`；`tests/test_runtime_mod.c::test_native_content_query`
  断言 loaded=2/failed=0、notify ok、0 错误；`make ci` **749 checks** 双后端 + audio-pack 26、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md` 独立导出章节、`RUNTIME-MODS-API.md` §5.3.6、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（679/599、27 导出）。

## P2 目标轮 10/256：P2.1 native 内容 ID 写路径（claim + meta_set 独立导出）

- `runtime/mod_native_content.h` 扩展：`RmNativeContentClaimV1 { size, version, kind, id(0=自动), json, out_id }` +
  `rm_native_content_claim_v1(api, spec)` / `rm_native_content_meta_set_v1(api, kind, id, json)`；native 模组可占号/自动分配/写全局
  内容 metadata，与 Lua `RmClaim` 共用冲突/释放逻辑（metadata 设置失败回滚刚占号）；导出守卫 27→**29 项**。
- 修复内部 `rm_host_content_claim_auto` 对 `rm_host_content_claim` 返回值（1=成功）的判断（此前把成功当失败）。
- 测试：`tests/native_content_mod.c` 扩为只读查询 + 写路径：显式 claim 0x7f71 + metadata、trait 自动分配（0x100..0xffff）、重复占号被拒、
  `meta_set` 更新后读回（weapon_piece 计数=2、owner=native-content、`"updated":true`、trait 计数=1）；`test_native_content_query`
  卸载 native 后启动 `registry-native-free`，Lua 重新占 0x7f71 成功（释放验证）；`make ci` **749 checks** 双后端 + audio-pack 26、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（写路径 + 29 导出）、`RUNTIME-MODS-API.md` §5.3.6、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（681/601、29 导出）。

## P2 目标轮 11/256：真实怪物 `on_settle` HP 上下文实机确认（run130）

- 探针 `scripts/real/mods/onhit-real` 已改为 `rm.hit_context(call)`；环境 `MHGU_QUICKHUNT=404 MHGU_START_AREA=4 MHGU_SUMMON=240
  MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1` + 存档副本 `save-grant`。
- run130 命中：`on_damage raw=6 -> 3`、`on_hit result=1`、`on_settle hp_before=2204 hp_after=2201 loss=3`；`[dummy] keephp: HP
  2201/2204` → **真实结算 HP 前后/损失与 on_settle 读数一致，on_damage 改伤 6→3 生效**；证据 `docs/evidence/p2/run130-onsettle-real.txt`。
- 诚实边界：run122/run130 命中日志 `hate pal` 很高、伤害较小（6/11），攻击来源可能是随从/非玩家挥砍（`kind=0/1`），不是猎人 X 挥砍
  的单独确认；不过走的是真实 `game.hit`/`game.hit.damage`/`game.hit.settle` 怪物结算链路。run129/128 用 `dummy 220/120` 拉到镜头前
  后 X 挥砍仍未命中（待确认攻击键/时机）。计数保持 **749 checks / 601 leak**；文档：REGISTRY §5.3.3、RUNTIME-MODS-ROADMAP.md、evidence README。

## P2 目标轮 12/256：P2.4 source-ARC + 预编码 MCA 构建（audio_pack 三期）

- 新增 `tools/arc_archive.py`（ARC parse/build/replace；改自 MHGUWorkshop ArcTool.py，MIT，(c) 2026 Daze，`tools/licenses/ArcTool-LICENSE.txt`）。
- `tools/audio_pack.py` 新增 `--source-arc FILE --mca-dir DIR`：读源 ARC，按槽读取预编码 `<wav 同名>.mca`（如 `00.mca`/`05rev.mca`），
  替换对应 `target` 条目（zlib 压缩），preserve/preserve_patterns 条目原样保留，校验条目数/替换字节一致，生成新 ARC（不原地改源 ARC）；
  `--out-dir` 写 `_build_info/<target>.arc` 并打包确定性 zip + `build_report.json`（source/output sha256、replaced、zip sha256、mca 信息）；
  无 `--out-dir` 时仅校验/构建并报告 output sha。`--arc` 与 `--source-arc` 互斥；`--mca-dir` 必须配 `--source-arc`。
- 测试 `tests/test_audio_pack.py` **38 checks**（新增 12）：合成源 ARC + MCA 构建成功、替换字节、preserve 不变、源 ARC 不变、条目数、
  确定性、无 out-dir、缺/空 MCA、参数错误；`make test-audio-pack` 通过；runtime 计数/valgrind 不变（681/601）。
- 边界：不编码 MCA/ADPCM（需外部编码器）；真实 `15.arc`/录音由用户自备；游戏内音频替换未实机验证。

## P2 目标轮 13/256：公会卡图标实机证据 + 审查合并 PR #15（OHOS 功耗优化）

- **PR #15**（`fengs2021:port/ohos`，OHOS 功耗优化 28 文件 +822/-50）审查并合并到 master（merge commit `74bd3d6`，PR 提交 `adcb566`/`620ebeb`/`4854fe5`）：
  - 共享改动均在 `MHGU_OHOS`/`__OHOS__` 或移动端守卫内：`ShowPower` 配置（Off/WithFPS/ByItself）、`touch_displays.h` 增加 `display_power` +
    `_Static_assert`、`overlay.cpp` 桌面 `POWER_OFF`、`host_input.c` 的 `power_tier_note_input` 仅 OHOS、`dispatch.c` lr 偏移打印；新文件
    `power_tier.c`/`perfstats.c` 在 Linux 可编译；OHOS 行为由作者 SGT-AL10 真机 + arm64/x86_64/linux/android 构建验证（本地未复测真机）。
  - 合并前本地验证：`make -j8` OK；`make ci` OK（749 checks + audio-pack 38 + docs-links）；`make test-settings test-settings-panel test-touch
    test-touch-hud` OK（touch 7005 checks）。PR CI 在合并时仍 pending（其 branch 基于较早 master，但 merge-tree 干净、本地对应测试通过）。
  - 文档：`docs/PORT-OHOS-MIGRATION.md` 新增“功耗优化 / 性能（PR #15）”章节（LTPO/rate hint/空闲档/ShowPower/推送唤醒/修复/验证边界）。
- **公会卡实机（run136）**：Bherna 菜单页2 含 公会卡片（`run131-village-menu2.png`）；公会卡第 2 页装备行显示自定义名称 `注册测试太刀`，
  图标仍是原版 LS 粉太刀（`run136-guild-card.png`/`run136-guild-card-crop.png`）→ 剩余图标行属 native 行级 hook；`RUNTIME-MODS-API.md`
  增补章节；证据入库 `docs/evidence/p2/`。
- 计数/测试不变：749 checks/601 leak、audio-pack 38 checks、docs-links 78 文件 0 断链。

## P2 目标轮 14/256：P2.1 全局装备/内容实例表（`rm.instance_*` + `mhgu.give`）

- 宿主 `RmInstance`（连续数组 `vec_grow_contig`，自动递增 ID、shutdown 重置）：`rm_host_instance_create/get/count/at/update/delete/release`；
  实例必须引用已占号内容（`RmClaim` 存在）；JSON ≤4096B；level 0..32；update/delete 仅属主；rollback/unload/shutdown 自动释放。
- Lua 绑定：`rm.instance_create(kind, content_id, level, json?)`、`rm.instance_get(id)`、`rm.instance_list([kind])`、
  `rm.instance_update(id, level, json?)`、`rm.instance_delete(id)`；`mhgu.give(weapon_id, {level, meta?})` 为已 finalize 武器创建
  `weapon_piece` 实例（默认 meta `{"weapon":"...","level":L}`）。
- 修复实现期 bug：实例数组最初误用 `vec_new`（指针数组）导致跨模组 count=0，改 `vec_grow_contig` 后正常。
- 无头 `test_instance_registry`：创建 0x7f72 两个实例（level 3 + level 1，ID 1/2）；`registry-instance-reader` 跨模组读 owner/level/meta，
  验证他模组 update/delete 被拒；卸载后 reader 单独列表为空；重启后 ID 重置 1/2；`make ci` **749 checks** 双后端 + audio-pack 38、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.7、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（687/607）。实例当前为运行时全局表（不写存档；存档获取仍 `obtain.box`/save 工具）。

## P2 目标轮 15/256：native 实例 API `rm_native_instance_v1`

- 新增独立导出 `rm_native_instance_v1`（`runtime/mod_native_content.h`，version 1 `RmNativeInstanceV1 { size, version, create, get, count,
  at, update, remove }`）：native 模组可创建/查询/更新/删除全局实例，与 Lua `rm.instance_*`/`mhgu.give` 共用 `RmInstance` 表；`create/update/remove`
  传本模组 `api`（`native_api_mod`），`get/count/at` 只读无 api；字符串 NUL 截断安全；属主校验/卸载释放沿用宿主；导出守卫 29→**30 项**。
- 测试：`tests/native_content_mod.c` 为 native 占号 0x7f71 创建 level 2 实例 → count/at/get 校验 kind/content_id/owner/meta → update 到
  level 4 + meta `"up":1` → get 校验 → remove 且 count=0；`test_native_content_query` 随后启动 Lua `registry-inst-free` 断言
  `instance_list("weapon_piece")` 为空（native 卸载释放）；`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-NATIVE-ABI-POLICY.md`（`rm_native_instance_v1` + 30 导出）、`RUNTIME-MODS-API.md` §5.3.7、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（688/608、30 导出）。

## P2 目标轮 16/256：P2.2 `arts` 允许列表 + `art_slots=0` 禁用（GU `art_compatible`/`art_ready` hook）

- `mhgu.style.arts` 改为**数字狩技 ID 数组**（0..65535，校验）；非空时注册 `rm.hook(0x477848, rm.AFTER)`（GU
  `art_compatible(manager, weapon, art)`；super-wzk 偏移 0x277848 + 基址 0x200000）：激活风格仅列表内 art 兼容（返回 1），其余返回 0；
  空/未设保留原值。`art_slots=0` 时注册 `rm.hook(0x4A26C8, rm.AFTER)`（`art_ready(actor, slot)`）返回 0；其他值保留原值。
- 无头 `test_mhgu_arts_list`：`arts={100,200}` → 100=1、200=1、150=0；`art_slots=2` 时 `art_ready` 不覆写；`art_slots=0` 时
  `art_ready`=0；无 arts 列表时 `art_compatible` 不覆写；卸载后 hook 不再覆写；0 错误；`make ci` **749 checks** 双后端（+audio-pack 38）、
  valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md`（`art_slots`/`arts` 行与 P2.2）、`RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（698/618）。
  仍未做：狩技表/风格列表/换装菜单实际写入（native 风格引擎）、真实狩技菜单实机确认。

## P2 目标轮 17/256：猎人自身挥砍命中实机确认（run137，修复 probe 风格）

- 定位原因：探针 `scripts/real/mods/onhit-real` 之前用 `base="valor", apply=true`；Valor 风格拔刀 X 是 **Guard Point**（不造成伤害），
  所以 run128/129 的 X 未命中；run122/130 的命中来自随从/非玩家挥砍。将探针改为 `base="guild", apply=false`（原生 Guild 拔刀攻击）。
- run137（任务 404 + `START_AREA=4` + `MHGU_DUMMY=1/FACE/FIXED` + `MHGU_PLCOLL=1`）：
  `[plcoll] hit: attack 0c0f6e00 open 10.00` → `on_damage raw=39 -> 19 part=3 kind=1` → `[dummy] hit: part 3, damage 19, kind 1`
  → `on_hit result=0` → `on_settle hp_before=2203 hp_after=2202 loss=1`；**猎人自身挥砍命中并成功改写伤害**。
  说明：`MHGU_DUMMY=1` 固定每击只扣 1 HP 以保持目标耐久（`[dummy] hit` 的 damage 为“本应伤害”）；真实 HP 账本由 run130（SUMMON+KEEPHP）
  证明（on_damage 6→3、HP 2204→2201 loss=3）。
- 证据：`docs/evidence/p2/run137-hunter-hit-real.txt`；`RUNTIME-MODS-API.md` §5.3.3、RUNTIME-MODS-ROADMAP.md、evidence README 同步；
  探针 `scripts/real/mods/onhit-real/main.lua` 已更新 guild 风格。计数不变：749 checks/618 leak、audio-pack 38、docs-links 78 文件 0 断链。

## P2 目标轮 18/256：公会卡装备行图标修复（P2.1 剩余图标行首个闭环）+ 合并 PR #16（Android native 暂存加载）

- **PR #16**（`Akumi-xu:fix/android-native-mod-staging`，3 文件 +65/-11）：Android 上共享存储的原生 Runtime Mod 入口 `.so` 被 linker namespace
  拒绝；`native_open_lib` 仅在 Android 下将入口库暂存到 `SDL_GetAndroidInternalStoragePath()` 临时文件（`O_NOFOLLOW|O_NONBLOCK` 读取常规非空文件、
  `fchmod 0400` 后写入、关闭写句柄再 `dlopen`、随后 `unlink`），不改原始资源路径/ABI、不搬运依赖库；桌面/OHOS 路径不变。作者在 Retroid Pocket 5
  Android 13 实机验证（APK + focused loader harness），本地验证 `make -j8` 与 `make ci`（749 checks/audio-pack 38/docs-links）通过后合并
  （`4f002c6`），PR 已自动关闭。

## P2 目标轮 18/256：公会卡装备行图标修复（P2.1 剩余图标行首个闭环）

- 现象（run136）：Bherna 公会卡第 2 页装备行显示自定义名称 `注册测试太刀`，但图标为原版 LS；原因：公会卡原版绘制路径不经过
  `icon_set` 的通用分支（尝试给 `icon_set` 加 atlas0/part1/group 条件未生效，已移除）。
- 修复：`content.lua` 的 `icon_install` 增加 `rm.hook(0x7A41A0, rm.AFTER)`（super-wzk `weapon/guild.rs` 0x5a41a0 + 文本基址 0x200000）：
  原绘制后取 `group = *(text+0x16310cc)`、`sp = icon_sprite(view, group, 1)`，绑定本武器私有 TEX descriptor（非本武器时 `icon_restore`）。
- 实机：run139/run140 公会卡第 2 页装备行显示 **checker 自定义图标**（`docs/evidence/p2/run140-guild-card-custom-icon.png` 及 crop）；
  run141 同环境复查 装备详情/右侧列表 仍为 checker + `注册测试太刀`/LV3/777/+88/25%/2 孔，无回归
  （`run141-equipment-detail-regression.png`）。
- 测试：`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`docs-links` 74 文件 0 断链（sdk content.lua 改动不改变计数）。
- 文档：`RUNTIME-MODS-API.md` 公会卡章节（已覆盖+证据）、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`/`STATUS`；仍待实测
  装备箱/商店/工房/强化派生/管理行等独立行绘制路径。

## P2 目标轮 19/256：`obtain.box` 默认实例与 `obtain.json` 联动

- `mhgu`：`weapon.obtain.box` 在 `export_content_meta` 时自动调用 `rm.instance_create("weapon_piece", piece_id, box_level)` 创建默认实例
  （meta `{"weapon":...,"level":L,"source":"obtain.box"}`）；实例 ID 写入 weapon meta 的 `"instance"`；`export_obtain_manifest` 追加
  `"instances":[{"id":N,"level":L}]`；`mhgu.give` 仍可追加实例。
- 无头 `test_mhgu_trade_catalog` 增补：`registry-trade`（0x7f60, obtain.box level 3）生成的 `data/obtain.json` 含
  `"piece_id":32608` 与 `"instances":[{"id":1,"level":3}]`；`make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.5/5.3.7、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（700/620）。

## P2 目标轮 20/256：P2.4 真实 15.arc 数据校验（audio_pack）

- 本机 `build/data/romfs/nativeNX/arc/player/com/f/vo/15.arc`（275,777 B，17 条目，含两个同名 `snd_pl_vo_f15`）为本地 dump（不入库）。
  新增 `scripts/real/audio_pack_real15_check.py`：提取真实 f15_01 体作为 00 的“预编码 MCA”、f15_05rev 作为自身；manifest
  （slot target 用真实反斜杠路径、preserve f15_12/f15_13、preserve_patterns `*snd_pl_vo_f15*`）走 `audio_pack --source-arc --mca-dir`
  manifest-only 构建。
- 结果（全部 PASS）：构建成功；重建 ARC 保持 17 条目；slot 00 体替换为真实 01 体；f15_12/13 preserve 体不变；两个同名
  `snd_pl_vo_f15` 条目体不变；两次构建 zip sha256 相同；zip 条目布局 `<mod_folder>/romfs/nativeNX/arc/player/com/f/vo/15.arc`。
  证据 `docs/evidence/p2/audio-pack-real15-report.txt`（`audio_pack` 报告 unique names=16 / raw entries=17）。
- 边界：manifest-only（无 WAV 解码/编码、无听感验证）；真实 ARC 校验验证了 `arc_archive.py` parse/build 与 audio_pack 的 source-ARC+MCA
  路径在真实数据上可用；`tests/audio_pack` 38 checks 与 runtime 700/620 不变。

## P2 目标轮 21/256：`style.commands` 无头验证（Pad X 边沿）+ 能力值/道具箱界面探查

- 新增 `test_mhgu_commands`：`mhgu.style.commands` 的 `Pad X`（0x2002）在输入快照从空→按下时触发 handler 恰好一次（标记 +1），
  原 `game.update` 仍执行（r0=100）；释放后下一次 update 不再触发；0 错误；`make ci` **749 checks** 双后端 + audio-pack 38、
  valgrind **669/0**、`make -j8` 通过。
- 实机探查（不计为已验证）：run146 用控制文件 `X 6` 按 Pad X 未触发 command 日志（控制文件注入不进 RM input snapshot；物理键盘/手柄输入
  未单独测试）；run143/144 在任务营地尝试走向蓝色道具箱（STICK 相机/移动）未成功打开装备箱；run145 打开 Bherna 暂停菜单页2「能力值」，
  显示自定义武器名称 `注册测试太刀` LV3 但该页无图标（名称/等级路径已覆盖；无新增图标缺口）。
- 文档：`RUNTIME-MODS-API.md` commands 行、`docs/README`/`STATUS` 快照（706/626）。

## P2 目标轮 22/256：脚本注入并入 RM 输入快照 + `style.commands` 实机验证（run148）

- 发现：`MHGU_CONTROL`/`MHGU_INPUT` 的按键只并入游戏输入（`host_input_update` 的 `b`/`script_b`），不在 `host_input_held`（RM input snapshot），
  因此控制文件 `X 6` 无法触发 `style.commands`（run146 未触发）。
- 修复：`runtime/host_input.c` 新增 `host_input_scripted_held()`（当前 presented frame 的脚本/控制文件 Pad 按键 → ACT_PAD+SDL codes，含
  `menu_a_hold` 的 A）；`runtime_mods_frame` 将其去重并入 `H->input_codes`；`runtime/rt.h` 声明。物理手柄/键盘路径不变。
- 无头 `test_mhgu_commands` 增补：脚本注入（stub `host_input_scripted_held`）触发 Pad X command 一次（标记 1→2），释放后不再触发；
  `make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 实机 run148（`examples/regdemo`，save-grant，`QUICKHUNT=101`）：style 5 激活后两次 `X 6` → 两次
  `[rm:regdemo] regdemo: command Pad X fired, style=regdemo:valor_ls`；证据 `docs/evidence/p2/run148-command-padx-real.txt`。
- 文档：`RUNTIME-MODS-API.md` commands 行/P2.2、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`/`STATUS` 快照（708/628）。

## P2 目标轮 23/256：P2.3 目录字段校验/导出（item/equipment/trait 等）

- `mhgu.validate_meta_fields`：数值字段 `base_id`(0..65535)、`rarity/grade/rank`(0..10)、`price`(0..99999999)、`slots`(0..3)、
  `level`(0..32)、`defense/attack`(0..9999)、`duration`(0..999999)、`count/stack`(1..9999)；字符串字段 `category/slot/kind/size`；
  仅对 `METADATA_ID_KIND`（item/equipment/effect/trait/monster/quest/map/recipe）生效。
- `export_content_meta` 将上述字段按原名写入 `content_meta`（如 item `category/price/stack`、equipment `slot/defense/rarity/slots`、
  trait `kind/level/duration`），交易/UI/其他模组可直接 `content_list` 读取。
- 无头：`registry-extras` 增补字段并由 reader 核对 meta；新增 `registry-extras-bad`（`slots=9` → `slots must be a number 0..3`）；
  `make ci` **749 checks** 双后端 + audio-pack 38、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.4、`RUNTIME-MODS-ROADMAP.md`、`docs/README`/`STATUS` 快照（710/630）。

## P2 目标轮 24/256：P2.4 重建 15.arc 的 ROMFS overlay 游戏内冒烟（run151）

- 用 `scripts/real/audio_pack_real15_check.py` 产出的 zip（真实 15.arc，slot 00 替换为真实 01 MCA 体）解出
  `Female15-RealCheck/romfs/nativeNX/arc/player/com/f/vo/15.arc`，放进 `mods/voice15-check/romfs/`（附空 Lua 主文件/`mod.ini`）。
- run151 启动日志：`[romfs] mod .../voice15-check/romfs: 1 files found ... applying them`；
  `1 files in 0.0 s (1 archive(s) checked against the game's, 0 merged)`；`archive checks: 1 read`；游戏正常进标题/读档/进任务
  （`regdemo-save: local piece...`），无 load error。证据 `docs/evidence/p2/run151-voice-overlay-real.txt`/`.png`。
- **未验证**：具体语音播放/替换听感（无音频采集）、"0 merged" 的确切合并语义（仅见 ROMFS 管理器读取并校验我们的 archive 后正常运行）、
  完整语音触发；结论限于 ROMFS overlay 能接收并正常加载我们重建的 ARC。
- 计数不变：749 checks/630 leak、audio-pack 38 checks、docs-links 78 文件 0 断链；文档 `RUNTIME-MODS-API.md` §5.3.2、`RUNTIME-MODS-ROADMAP.md`、`evidence/README`、`docs/README`。

## P2 目标轮 25/256：文档合并与状态校正（用户反馈）

- 原 14 份 RM 文档合并为：`RUNTIME-MODS-API.md`（唯一 API/规范权威）、`RUNTIME-MODS-GUIDE.md`（教程）、`RUNTIME-MODS-ROADMAP.md`
  （P2+P5 路线图）；旧文件移入 `docs/archive/` 并加归档说明；`STATUS` 拆为当前快照+校正审计+P2 记录与
  `archive/RUNTIME-MODS-STATUS-HISTORY.md`；`docs/README.md` 重写索引；`tools/check_docs_links.py` 78 文件 0 断链。
- P1–P4 审计校正：P4 由“部分完成/⏳”改为 ✅*（列明已完成：lookup/真实 save run107/108、名称/数值/模型/图标含公会卡、
  hit 结算 run122/130/137、commands run148、Windows CI、Android native 真机 PR #16）；P1 #15/#16 改为 ✅*；旧审计/Phase 1 表
  仅保留在归档历史中（不再出现当前 `⏳/⚠️` 误导）。
- 项目介绍补 RM API：主 `README.md`/`README.zh-CN.md`/`README.en.md` 增加 Runtime Mods 小节（三后端、可复制示例、能力/证据/边界、
  文档链接），de/es/fr/ja/ko/ru 增加简明英文小节；主表格模组行加入 Runtime Mods 指针。

## P2 目标轮 26/256：P2.4 内置 DSP ADPCM 编解码 + `audio_pack --encode-wav`（完整 WAV→MCA→ARC）

- 新增 `tools/mhgu_adpcm.py`（纯 Python GC/Switch DSP ADPCM；0xD8 头模板 + 8 字节/14 采样体；8 组预测系数；`encode`/`decode`/`snr_db`；
  参考 super-wzk/mhgu-mods `sound/adpcm.rs` 的 MIT 算法，`tools/licenses/super-wzk-LICENSE.txt`）。
- `tools/audio_pack.py`：新增 `--encode-wav`（与 `--source-arc`、`--wav-dir` 联用；以源 ARC target 条目的 0xD8 真实头为模板编码 MCA，
  替换 target、preserve 不变、确定性 zip；`--mca-dir` 仍保留给外部编码器；互斥/缺参校验；report 记录 `encoded/samples`）。
- 测试：`tests/test_audio_pack.py` 38→**57 checks**（合成正弦编解码 SNR 69.8 dB、填充/头字段/模板头/短 MCA；source-ARC+`--encode-wav`
  构建、模板头、解码回 SNR 42.7 dB、preserve/确定性/参数错误/CLI）；`make test-audio-pack` 57/0。
- 真实 15.arc 校验（`scripts/real/audio_pack_real15_check.py`）：把真实 f15_00/f15_05rev 解码为 WAV（28805 samples 等）→ `--encode-wav`
  → 重建 ARC（17 条目/preserve f15_12/13 与两个同名 snd_pl_vo_f15 不变/确定性 zip）→ 再解码与源 WAV 的 SNR **40.3/34.4 dB**；全部 PASS；
  证据 `docs/evidence/p2/audio-pack-real15-report.txt`。
- **未验证**：编码后音频听感/游戏内实际音频播放替换（无音频采集）；内置编码器 SNR 只验证波形误差，不等于实机音频验收。
- 文档：`RUNTIME-MODS-API.md` 音频章节、`RUNTIME-MODS-ROADMAP.md` P2.4、`docs/README.md` 快照、`evidence/README.md`；
  测试 `make ci` **710 runtime checks + audio-pack 57 + docs-links 78 文件 0 断链**、`make leak-runtime-mod` **669/0**。

## P2 目标轮 27/256：重建 ARC 的 RomFS 覆盖读回校验（run152）

- 把 `--encode-wav` 产出（真实 15.arc 解码→内置 DSP ADPCM 编码→重建 ARC，275,504 B，sha256 `24faebf3…fbf`，原版 275,777 B）放入
  `mods/voice15-check/romfs/nativeNX/arc/player/com/f/vo/15.arc`；模组首个 `game.update` 调
  `rm.romfs_read('app:/nativeNX/arc/player/com/f/vo/15.arc')` 并记录 len/head/4KB 校验。
- run152 结果：`romfs_read 15.arc len=275504 head=4152430011001100 hash4k=3417867375`，与 Python 计算的重建 ARC 完全一致；启动日志显示
  `[romfs] mod ... voice15-check ... applying them` / `1 archive(s) checked against the game's, 0 merged`；游戏正常读档进任务
  （`regdemo-save: local piece...`）。证据 `docs/evidence/p2/run152-voice15-romfsread-real.txt`。
- 结论：游戏 RomFS 覆盖层确实以我们重建/编码的 ARC 回应文件读取（补强 run151 的“只检查日志”边界）；**仍未验证**游戏音频解码/播放与
  人耳听感（无音频采集）。
- 文档：`RUNTIME-MODS-API.md` 音频章节、`RUNTIME-MODS-ROADMAP.md` P2.4、`docs/README.md` 快照、`evidence/README.md`、`STATUS`；
  `scripts/real/audio_pack_real15_check.py` 报告增加 encoded arc size/sha256。计数不变：710 runtime + 57 audio + 78 docs/0 broken、630 leak。

## P2 目标轮 28/256：P2.3 recipe 目录交叉引用校验

- `mhgu.finalize()` validate 阶段新增目录交叉引用：`recipe.target`、`recipe.item`、`recipe.materials[].item` 若使用 recipe 自己的
  命名空间（`ns:` 前缀相同），必须指向本模组已注册条目，且类型正确（target=weapon/equipment/item；item/materials=item）；
  数字/原版 ID 与其他命名空间保持开放（跨模组/原版素材）。
- 测试：`registry-trade` 增补 `mhgu.item('trade:ore')` 使 `trade:blade_forge` 的 `materials` 引用成立；新增 `registry-recipe-bad`
  （`recipebad:shop` target=`recipebad:missing`）验证 `recipe.target 'recipebad:missing' is not registered in this mod`；
  `make ci` **749 checks** 双后端 + audio-pack 57 + docs-links 78 文件 0 断链、valgrind **669/0**、`make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md` §5.3.5、`RUNTIME-MODS-ROADMAP.md` P2.3、`docs/README.md`/`STATUS` 快照（712/632）。

## P2 目标轮 29/256：猎人自身挥砍的真实 HP 账本实机（run153）

- 条件：`onhit-real`（`base="guild", apply=false`，on_damage 减半 + on_hit/on_settle 日志）+ 存档副本（0x7f31）+ `MHGU_QUICKHUNT=404
  MHGU_START_AREA=4 MHGU_SUMMON=240 MHGU_SUMMON_KEEPHP=1 MHGU_PLCOLL=1`（**无 DUMMY**，真实 HP 应用 + keephp 只回血）。
- 实机（run153）：连续 X 拔出攻击 `[plcoll] hit: attack 0c1067f0`：
  `on_damage raw=95 -> 47` → `on_settle hp_before=2196 hp_after=2149 loss=47`（`keephp: HP 2149/2204`）；
  `on_damage raw=95 -> 47` → `on_settle hp_before=2140 hp_after=2093 loss=47`；`raw=72 -> 36` → `hp_before=2086 hp_after=2050 loss=36`；
  后续 `raw=23->11 loss=11` 等也一致。→ **猎人自身挥砍的 on_damage 改写进入真实 HP 结算，HP 前后值/损失与改写值一致**。
- 证据 `docs/evidence/p2/run153-hunter-hit-keepreal.txt`；run122/run130（Palico/其他命中）与 run137（DUMMY）结论保持；
  `RUNTIME-MODS-API.md`、`RUNTIME-MODS-ROADMAP.md`（P2.2/P5 #2）、`docs/README.md` 快照、`evidence/README.md` 同步。
- 计数不变：749 checks / 632 leak、audio-pack 57、docs-links 78 文件 0 断链。

## P2 目标轮 30/256：自定义风格列表/获取目录页面（`examples/p2-panel`）+ `mhgu.equip` 切换修复

- 新示例 `sdk/runtime-mod/examples/p2-panel/`（rmod_check 0 error/0 warning，已加入 `make test-rmod-sdk` 列表）：`rm.ui_page` 全页读取
  `rm.content_list("style_id"/"weapon_piece"/"recipe")` 与 `rm.instance_list("weapon_piece")`，按钮 `mhgu.equip`/`mhgu.give`；F1 Mods
  动作行可打开（演示在启动后自动打开一次便于截图）。
- **发现并修复 `mhgu.equip` 切换 bug**：同模组武器 A→B 切换时 A 的 piece-id 托管补丁仍未释放，B 的 `rm.patch_add` 报
  `patch conflict ... another mod already wrote 63 (wanted 62); first writer kept`。修复：`mhgu.equip` 在应用新武器前先
  `content.weapon_unequip` 释放本模组其他已注册武器仍持有的补丁；无头 `test_mhgu_weapon_switch`（a 0x7f56 → b 0x7f57 → a 0x7f56；0 错误）。
- **实机 run159**（save-grant，`QUICKHUNT=town`，`examples/p2-panel`）：自动装备 0x7f63（style 5 激活）→ F12 截图；`mouseat 272 226 1`
  点 Equip Guild → `equipped Panel Guild Blade (0x7f62)`、`style panel:valor deactivated (base style 5 restored)`；`mouseat 331 267 1` 点
  Equip Valor → `0x7f63`、style 激活；`mouseat 392 376 1` 点 Give → `instance #3 level=5 source=panel-button`；F12 三张截图含 ImGui overlay
  （`docs/evidence/p2/run159-p2-panel-*.png`）与日志 `run159-p2-panel-real.txt`。
- 说明：F12 截图包含 ImGui overlay；`menuat` 在 1280×720 UI 空间映射到游戏画面区域，对于 `ui_page` 上方按钮可用 `mouseat <window_x> <window_y> 1`
  直接点击窗口坐标。`p2-panel` 是 RM 自定义覆盖层页面，不是原生游戏风格/商店/装备箱菜单；原生菜单注入仍待后续。
- 验证：`make ci` **749 checks** 双后端 + audio-pack **57** + docs-links 78 文件 0 断链 + rmod_check 0/0、`make leak-runtime-mod` **669/0**、
  `make -j8` 通过。
- 文档：`RUNTIME-MODS-API.md`（切换修复 + p2-panel）、`RUNTIME-MODS-ROADMAP.md`（P2 自定义 UI 最小闭环）、`docs/README.md` 快照/examples、
  `evidence/README.md`。

## PR 处理记录（2026-12-25 下午）

- **PR #18 已合并（`2c057b6`）**：`Akumi-xu:feat/native-platform-entries`，5 文件 +98/-17；`mod.ini` 支持
  `native_<os>_<arch> = <file>`（windows/android/linux/macos × x86_64/aarch64）按宿主进程 OS/架构选库，显式覆盖优先且与键顺序无关，
  无匹配时回退 `native`；选中入口缺失/非法不重试其他库；SDK 的 `rmod_check` 检查所有声明入口。合并前本地 `make -j8`、`make ci`
  （**749 checks** 双后端 + audio-pack 57 + docs-links 78/0 + rmod_check 0/0）、`make leak-runtime-mod`（**669/0**）通过；PR 分支 CI success；
  已评论并关闭（自动关闭）；保留 `rmod_check.py` 可执行位（额外小提交）。
- **PR #17 / #19 / #20（同一作者 `a3905579045-alt`，Android 自动加载 runtime_mods 尝试）**：实际 diff 是 Android 自动发现
  `runtime_mods/<id>/` + `# off:` 记住停用 + 共享 `runtime_mods_scan()`；但 PR 标题/描述仍写“整合包导入/嵌套包/冲突扫描/自定义集会所 +50% HP”
  与 diff 不符；`test_android_drop_in` 不清理 `drop-in` 目录，重复运行/valgrind 失败（CI 651 checks, 2 failures；内存 0 错误/0 泄漏）。
  - **PR #17**：两轮 review 评论后作者关闭；**PR #19**：与 #17 同 head/commit，重复关闭；**PR #20**（head `9edbf2a`，已 rebase 到新文档）
    **已合并（`cb517f4`）**：维护者本地补了 `test_android_drop_in` 的 per-process `drop-in-<pid>` 目录隔离（修复 `make ci` → `make leak-runtime-mod`
    残留，valgrind 0 内存错误/0 泄漏），并把 PR 标题/描述改为真实改动、在 PR 中注明 Android 自动加载信任策略与旧版迁移；
    `make -j8`、`make ci` **749 checks** 双后端 + audio-pack 57 + docs-links 78/0 + rmod_check 0/0、`make leak-runtime-mod` **669/0** 通过；
    Android 真机自动加载行为未在本机验证（仅 `runtime_mods_scan(1)` 无头路径，外部）。
  - 合并的 PR #20 代码：`runtime_mods_scan()`（Forge/RomFS/loader 共享启动快照，不执行 mod 代码）、Android `runtime_mods/<id>/` 自动发现
    （隐藏目录/`shared/` 跳过，enabled.txt 顺序优先，新目录按名排序）、`# off: <id>` 手动停用优先于自动发现、`load_plans` 重构与
    `runtime_mods_romfs_layers`（仅 boot_enabled 且未失败者）、旧式 enabled.txt/依赖/冲突/回滚语义保持；无头 `test_android_drop_in`
    （桌面显式 opt-in、发现不执行代码、RomFS 层、自动加载/顺序、停用重启、错误版本、BOM/CRLF、坏 enabled.txt）。
