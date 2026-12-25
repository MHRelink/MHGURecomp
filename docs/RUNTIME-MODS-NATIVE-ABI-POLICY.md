# Runtime Mods Native API：后续 ABI 兼容方案（v17 → v18+）

面向：准备把「凌光盾斧」迁到 Runtime Mods、并新增通用 Native API 的贡献者；以及后续所有改
`runtime/mod_native.h` 的提交。**目标：新增能力不破坏已有原生插件**（Anime Toon 10.x、Eden Browser 0.6.x、
现有 v13/v17 原生模组），也不让贡献者被迫做 Anime Toon 那种“手工分段拷贝”。

## 现状与教训（v17）

- `RmHostApi` 是函数指针表：`{uint32_t size, version; void *ctx; ...}`；当前 `RM_NATIVE_API_VERSION=17`、
  `sizeof(RmHostApi)=992`；v13 为 944 B。
- v15/v16/v17 是**在表中间插入**字段（`hit_context`、`shared_*`×4、`guest_call_fp`），导致外部模组必须精确匹配
  `version`/`size` 并手工分段拷贝（Anime Toon 10.x 只接受 13 或 17，用 `sizeof rm`/`sizeof rm+6*ptr` 判断）。
  这种“中间插入”以后**禁止**再发生。
- 当前宿主只把完整 `g_native_api`（`version=17, size=992`）传给所有 `rmod_init`；没有 per-mod ABI 协商。
- 已有防护：`tests/test_native_abi.c`（`make ci`）锁定 v17 size/6 个偏移；`tools/check_host_symbols.py` 锁定
  COFF 符号与导出（含 `hle_lookup_impl`/`hle_register`、`ldn_scan_snapshot` 等）；`ldn_scan_snapshot` 自带
  `version/entry_size/capacity`。

## 规则（硬约束）

1. **v17 布局冻结**：字段顺序、类型、偏移、语义不变；`size=992` 不变。`RmHostApi` 只能在其**末尾追加**字段，
   且只在新版本号下追加；永远不在中间插入/删除/重排/改签名。
2. **新增优先走独立导出函数，而不是改表**：能通过 EXE 导出（`GetProcAddress`）提供的能力，就不进 `RmHostApi`。
   导出函数用带 `size/version` 的结构做参数/返回（如 `ldn_scan_snapshot`），可独立演进；`hle_lookup_impl`/
   `hle_register`、`rm_ui_bind`、`room_*` 等已有导出保持名字/语义不变。
3. **必须进表的扩展：只追加，并升 `RM_NATIVE_API_VERSION`**（如 18）。新增字段放在 v17 全部字段之后；v17 前缀
   就是完整的 v17 表。
4. **版本协商**：宿主不再默认把最新表交给所有 mod。
   - mod 可声明支持的 ABI 范围：`mod.ini` 的 `native_abi_min = 17` / `native_abi_max = 18`（或导出
     `rmod_abi_min`/`rmod_abi_max`；优先级：导出 > manifest > 缺省）。缺省时按 **v17**（当前公开稳定版）提供。
   - 宿主按 `[min,max]` 选最高可用视图；声明 `native_abi_min=18` 的 mod 才拿 v18 表；旧 mod 继续拿 v17；
     只接受 v13 的旧 mod 回退 v13 视图。**回退安全条件**：只有失败的 `rmod_init` 没留下任何宿主可见状态（hooks / events /
     settings / panels / patches / insns / conflicts / guest_alloc 块）时才会重试旧视图；若已注册回调/分配状态后失败，
     宿主直接报错并提示声明 ABI 范围，不再重试，避免重复注册。推荐显式声明范围（成功时一次选定，无需回退）。
   - 宿主日志打印 `[rm] <id>: native ABI vN (size=...)`。
5. **兼容视图（宿主持有）**：
   - `v17 view`：v18 追加后的前 992 B 前缀（`version=17, size=992`）；之后每升一版，旧版本视图即对应前缀。
   - `v13 view`：显式结构/字段映射（去掉 v15–v17 的 6 个指针），保持 944 B；现有兼容逻辑见 Anime Toon
     `runtime.inc` 的 `bind_api()`，宿主侧做成同一套并加测试。
   - 新视图生成后必须过 `tests/test_native_abi.c` 扩展断言与 compat 测试。
6. **字段可用性宏**（给 mod 作者）：
   ```c
   #define RM_HOST_HAS_FIELD(api, field) \
       ((api)->version >= 17 && (api)->size >= offsetof(RmHostApi, field) + sizeof(((const RmHostApi *)0)->field))
   ```
   v13 并非 v17 的前缀，使用 v17 头文件时宏会拒绝 v13 视图。mod 先查 `version`/`size`/宏再调用；不要假设“当前最新”。
7. **废弃策略**：字段/导出只增不删；标 `deprecated` 的至少保留两个 ABI 版本；确需移除时只在大版本并用新入口
   （如 `rmod_init_v2`/新导出），旧入口继续工作或返回明确错误。
8. **回调结构**：`RmHookFn`/`RmEventFn`/`RmActionFn` 签名不变；需要传递新数据时通过 `RmCallHandle` 查询函数或
   `RmHostApi` 末尾新字段/导出，不改回调参数。
9. **UI/HUD**：`RmUiOps`、`rm_ui_bind` 现有布局冻结；新 HUD/控件用 **新导出**（`rm_ui_bind_v2` / 新 ops 结构
   带 size/version）或 `RmHostApi` 末尾追加 `ui_*` 字段；不改 `RmUiOps` 已有成员。
10. **COFF/符号面**（Eden Browser 等）：`found/nfound/scan_rows/S/g_ops/g_ui_ops/...` 名字与最小布局保持；
    查询走版本化快照（`ldn_scan_snapshot`，`version/entry_size/capacity`；旧 mod 在 `nfound>32` 回退原生列表已
    验证）；`S` 保持 432B 前缀（Ryu 扩展放追加区，已实现 64→128）；改布局前先跑
    `tools/check_host_symbols.py` 并通知作者。

## 对「凌光盾斧」迁移所需 4 项能力的落点建议

这些都应走 **v18 追加 / 新导出**，不改 v17 现有字段：

1. **Hook 调用来源查询**：新增 `call_origin(const RmHostApi*, RmCallHandle*, RmCallOrigin*)`（或导出
   `rm_native_call_origin`），返回调用点 `lr`/`pc`、调用者地址、是否嵌套/`call_next` 重入等；语义在 hook 进入时
   捕获（即 guest 调用该函数时的 LR；`AROUND` 二次进入保持不变），不要改 `RmHookFn` 签名。
2. **浮点参数/返回值读写**：当前 `call_arg/call_set_arg/call_result/call_set_result` 只覆盖整数寄存器/栈；
   AAPCS 浮点走 `s0–s15`/`d0–d7`。新增 `call_arg_f32/f64`、`call_set_arg_f32/f64`、`call_result_f32/f64`、
   `call_set_result_f32/f64`（单值读写；索引按该函数签名里的浮点参数序）；保留旧函数行为。
3. **>8 参数 `guest_call`**：新增 `guest_call_ex`（整数/浮点混合参数数组，长度可到 32+；按 AAPCS 打包
   r0–r3 + s0–s15 + 栈）；旧 `guest_call`/`guest_call_fp` 保持。
4. **多浮点返回值**：新增 `guest_call_fp_ex` 或 `guest_call_ex` 的输出数组（`r0/f0..fN/d0..dN`）；旧
   `guest_call_fp` 的单 `out_r0/out_f0/out_d0` 不动。
5. **虚表 Hook / HUD**：先逐项核实现有 `hook_add_addr` 对虚表槽（读 vtable 指针 + 槽偏移）是否可行；不足则加
   `hook_add_vtable`（追加/导出）；HUD 用新导出或 v18 末尾字段，不动 `RmUiOps` 旧成员。实现前先在 issue/PR 里列
   出精确签名与测试用例，避免边写边改 ABI。

### Native 浮点 Hook 独立导出 v1

```c
int rm_native_call_f32_get(const RmHostApi *, RmCallHandle *, RmF32 *);
int rm_native_call_f32_set(const RmHostApi *, RmCallHandle *, const RmF32 *);
int rm_native_call_f64_get(const RmHostApi *, RmCallHandle *, RmF64 *);
int rm_native_call_f64_set(const RmHostApi *, RmCallHandle *, const RmF64 *);
```

按名称从宿主动态解析。传入当前函数 Hook 的 api 和 call，结构填写 size、version=1、target、index。
成功返回 0，非法版本、短结构、无效阶段或索引返回 -1。指令 Hook 不在范围内。

- RM_FP_ARGUMENT 使用物理槽 s0–s15 或 d0–d7。两种视图重叠，混合签名由插件按 AAPCS-VFP 计算槽位。
  在 BEFORE、REPLACE 和 AROUND 调用 next 之前可读写。该接口不访问栈或软浮点参数。
- RM_FP_RESULT 使用索引 0。在 AFTER 和 next 后读写。REPLACE 或省略 next 的 AROUND 可直接写结果。
  next 的重复调用恢复首次返回的 d0（包含 s0 和 s1），不会再次执行原函数。修改结果应在最后一次 next 后进行。
- 测试见 tests/native_test_mod.c。覆盖负零位模式、浮点槽别名、阶段和边界、短路及重复 next。

## 落地顺序（建议 PR 拆分）

1. **先落 ABI 基础设施（独立 PR）**：v17 冻结文档 + `mod.ini native_abi_min/max`/导出声明 + 宿主 v17/v13 视图 +
   协商/回退 + 日志；扩展 `tests/test_native_abi.c`（v13/v17 视图 size/偏移/字段映射）与一个 native 夹具测试
   （声明 v17 / v18 各一）+ `tools/check_host_symbols.py` 导出守卫；此时 v18 可以只追加 1 个字段或先空表占位，
   验证旧 Anime Toon 仍走 v17。**合并前**：`make ci`、valgrind、Windows CI。
2. **再逐项加能力**（每项一个小 PR）：`call_origin` → 浮点 call 读写 → `guest_call_ex`（>8 参数）→ 多浮点返回 →
   虚表/HUD；每项带 native 无头夹具 + 文档 + `mod_native.h` 注释；旧函数回归测试。
3. **通知外部作者**：Anime Toon 10.x（v13/v17 精确 size）、Eden Browser 0.6.x（COFF/导出）、其它原生插件；
   发布说明写清 `native_abi_min/max` 用法与 v18 新字段表；宿主保持 v17 默认视图，旧 DLL 无需重编。
4. **每版检查清单**（写进 CONTRIBUTING/README）：
   - [ ] 不插入/不重排 `RmHostApi`；只追加或导出；`RM_NATIVE_API_VERSION` 递增
   - [ ] 更新 `tests/test_native_abi.c`（新偏移/大小）与旧视图断言；compat/协商测试通过
   - [ ] `tools/check_host_symbols.py`（COFF/导出）通过；`make ci`、valgrind、SDK、Windows CI 通过
   - [ ] 文档/头文件/导出清单/发布说明同步；外部模组作者可提前拿到测试 build

## 已落地的基础设施（2026-12-24，提交紧随本政策）

- `runtime/mod_native.h`：新增 `RM_NATIVE_ABI_MIN 13` / `RM_NATIVE_ABI_MAX` / `RM_HOST_HAS_FIELD(api, field)` 宏与
  `rmod_abi_min/rmod_abi_max` 导出约定说明（v17 布局未变，`tests/test_native_abi.c` 仍通过）。
- `runtime/runtime_mod.c`：
  - 宿主持有 **v17 视图（992B）** 与 **v13 视图（944B，按字段语义分段复制，带 offset static assert）**；
  - ABI 声明来源：导出 `uint32_t rmod_abi_min(void)`/`rmod_abi_max(void)`（优先）或 `mod.ini` 的 `native_abi_min/max`；
    两者都没有 = 未声明 → 依次尝试 **v17 → v13**；只有失败的 v17 尝试没有新增宿主状态时才回退 v13（否则报
    `init failed after registering host state; not retrying older ABI`，防重复注册/重复 guest_alloc；日志记录实际视图）；
  - 声明范围与宿主无交集（如只支持 v18）→ 明确报错 `no compatible native ABI: mod needs v18..v18, host supports v13 and v17`；
  - 日志：`[rm] <id>: native ABI v17 (size=992)` / `(size=944 declared)`；`close_native` 释放所选视图。
- 实机验证（run78/79，Linux 原生 `.so` 夹具 `tests/native_abi_mod.c`）：
  - 声明 13..13（导出 / manifest 各一）→ `native ABI v13 (size=944 declared)`，加载成功；
  - 声明 17..17 → `v17 (size=992 declared)`；未声明 → `v17 (size=992)`；
  - 未声明但只接受 v13 的旧式 mod → 先试 v17 失败，回退 `v13 (size=944)` 加载成功；
  - 只支持 v18 → 拒绝并给明确错误；`Runtime Mods: 5 loaded, 1 failed`。
  - `make ci`（native-abi 守卫、730 checks 双后端）与 valgrind（650/0）通过。
- 说明：v18 表尚未存在；本次先把「旧视图 + 声明/协商/回退 + 错误」基础设施落地，后续贡献者 PR 可按上文规则
  **末尾追加 v18 字段**（v17 视图即前 992B 前缀），无需再改旧视图；`tests/test_native_abi.c` 需同步补充 v18 偏移断言。

## 独立导出 rm_native_guest_call_ex v1

```c
int rm_native_guest_call_ex(const RmHostApi *api, RmGuestCall *call);
```

从宿主动态解析为 RmGuestCallExFn。仅在游戏线程的 native 回调中使用当前 api。
调用方将结构清零，设置 size、version=1、addr、argc 和 args，所有 reserved 保持 0。
args 按函数声明顺序传入 0–32 个 RM_GUEST_U32、RM_GUEST_F32 或 RM_GUEST_F64。
指针必须是 guest 地址。仅支持有原型、非可变参数的 AAPCS-VFP 标量签名。结构体、64 位整数和软浮点不在范围内。

整数使用 r0–r3，浮点使用 s0–s15 / d0–d7，支持双精度对齐和单精度回填。
剩余参数按顺序放到临时 guest 栈上，双精度占对齐的两个字。要求调用方 SP 向下 32 KiB 的临时区已映射。
宿主使用 CPU 副本并恢复被参数覆盖的栈字，函数本身的游戏内存写入仍然生效。
成功返回 0 并填写 r0，参数、目标或栈无效返回 -1 且不调用目标。旧 guest_call 和 guest_call_fp 仍限制为 8 个整数字。

## 独立导出 rm_native_guest_call_fp_ex v1

```c
int rm_native_guest_call_fp_ex(const RmHostApi *, RmGuestCall *, RmGuestFpResult *);
```

沿用 rm_native_guest_call_ex 的输入和调用约束。调用方设置第三个参数的 size、version=1、
kind=RM_GUEST_F32 或 RM_GUEST_F64，count=1 至 4，按实际标量或同构浮点聚合返回类型选取。
成功时从同一次调用返回 r0 和 s0 起连续 count 个 float 或 d0 起连续 count 个 double。
仅写请求的元素。无效输出描述返回 -1，不执行目标。该接口不推断类型，不处理隐藏结构返回指针或混合类型结构。

## Optional rm_native_guest_callback_add v1

Resolve RmGuestCallbackAddFn at runtime. Supply the owning native API, a
{size, version, original, fn, user} descriptor and a guest address output.
Register from init or the owning callback on the game thread. On success (0)
the returned address is callable from guest ARM. The callback borrows a
snapshot of r0..r3, SP, LR and its entry. RM_GUEST_RETURN publishes only r0.
RM_GUEST_ORIGINAL invokes the prevalidated recompiled original with the live
CPU, bypassing the hook chain. Use call_next for ordinary AROUND chaining.
An unset original, invalid return mode or expired slot yields zero.
Quiesce guest callers before unloading. Slots are detached on failed init and
shutdown and not reused (4096 per process). No v17 layout change.

## 立即可用（不改 v17 的过渡做法）

在 v18 基础设施落地前，本次 4 项能力也可先做 **纯导出 + 版本化结构**（不动 `RmHostApi`）：
`rm_native_call_origin`、`rm_native_call_f32_get/set`、`rm_native_guest_call_ex` 等由 EXE 导出，mod 用
`GetProcAddress` 解析（宿主已有 `--export-all-symbols`）；这样 v17 完全不动，Anime Toon/Eden/旧 mod 零风险，
后续再把稳定签名收进 v18 表。推荐作为「凌光盾斧」迁移的首个 PR 形态。

## 回退安全决定（回应 PR #5 的问题）

- 不新增强制拒绝码：显式声明 `rmod_abi_min/max` 是首选（成功时一次选中正确视图，根本不触发回退）。
- 未声明旧 mod 的 v17→v13 回退保留，但增加**注册状态守卫**：`rmod_init` 失败后若新增了 hooks/events/settings/panels/
  patches/insns/conflicts/guest_alloc（`native_registration_count` 变化），宿主**不重试 v13**，返回明确错误并让现有
  `rollback_mod` 清理；只有“干净失败”才重试。这样既不破坏只支持 v13 的旧 mod，也不会重复注册/重复分配。
- 约定：失败的 `rmod_init` 应尽量无副作用；若可能已有副作用，请显式声明 ABI 范围。
- 测试：`tests/native_abi_mod.c` 新增 `-DREGISTER_BEFORE_FAIL` 夹具（mode 113：未声明、在 v17 上先注册 event 再失败），
  `test_native_views` 断言加载失败且无回调触发；PR #5 的 13/17/117/118 等用例全部保留。

## 独立导出 rm_native_call_origin（版本 1）

```c
int rm_native_call_origin(const RmHostApi *api, RmCallHandle *call, RmCallOrigin *out);
```

插件通过 GetProcAddress 或 dlsym 获取 RmCallOriginFn。旧宿主缺少导出时禁用依赖来源的功能。
在当前 native Hook 回调内传入原始 api 和 call，并初始化 out->size = sizeof *out 及
out->version = RM_CALL_ORIGIN_VERSION。成功返回 0。短结构、未知版本、空参数和非当前调用返回 -1，
不修改输出。不得缓存句柄供后续回调使用。

- entry_pc 为目标函数入口地址，指令 Hook 中为指令地址。entry_lr 是进入时的原始 guest r14。
  它可能是 0、带 Thumb 位或由跳板写入，不能保证是源代码调用点，不能固定减 4 推导调用位置。
- depth 为当前受管 Hook 栈深度，最外层为 0。flags 的 RM_ORIGIN_IN_CALL_NEXT 表示进入时已有
  外层 call_next 正在执行。同一调用的 BEFORE、AROUND、AFTER 共享入口快照，call_next 不会更新它。
- make test-runtime-mod 的 origin 动态库夹具验证嵌套、不同 LR、原函数覆盖 LR、重复 next、
  空值、版本与长度拒绝。Windows 另用 tools/check_host_symbols.py 验证导出。

### Optional native HUD

Resolve `rm_native_hud_add(api, &spec, &handle)` using RmHudAddFn. Pass
{sizeof(RmHudSpec), RM_HUD_VERSION, draw, user}. Returns 0 on success.
The callback receives a borrowed RmHudFrame for this overlay frame only.
Use its drawing functions instead of window widgets. Coordinates are absolute
display pixels, UVs normalized and colors 0xRRGGBBAA. Texture handles come
from ui_texture_file/raw. Keep textures alive through the last draw.
The HUD has no ImGui window, background or input capture. Remove it with
ui_panel_remove. The versioned callback leaves existing panel layouts intact.

## PR #9 最新分支补充：active native HLE 回调中的 typed guest call（2026-12-24）

- `native_guest_invoke` 现在允许在**已加载 native mod 的 game-thread HLE 回调**（`g_native_running == NULL` 时）调用
  `rm_native_guest_call_ex` / `rm_native_guest_call_fp_ex`：仅当 `api` 与某个 active native mod 的 `native_api` 精确匹配时放行；
  在 RM 回调分发过程中仍要求 `g_native_running->native_api == api`，不会用别的 mod 表替代。
- 多浮点返回 `rm_native_guest_call_fp_ex`（kind F32/F64、count 1..4）与 typed guest call 一同提供；旧 `guest_call`/
  `guest_call_fp` 不变；不改 v17。

### Optional native ARM detour

Resolve `int rm_native_call_arm(const RmHostApi *, RmCallHandle *, const RmArmEntry *)`
at runtime. Version 1 takes an aligned ARM entry in a live guest allocation.
Call only from the current native function AROUND callback. The interpreter
uses the live CPU, including VFP registers, stack and LR, with r0..r3 from
the current arguments. It restores PC/LR/SP and forwards r0 as the result.
Guest code must obey AAPCS and keep its allocation alive. As for any AROUND
callback, invoke call_next explicitly to continue or on failure (-1).
This does not change any host table. The headless fixture checks return,
stack, LR, invalid handles, alignment, version, size, overflow and freed blocks.

Hook context and native attribution are per-thread. Nested synchronous guest
calls descend from the executing guest CPU to avoid aliasing an outer scratch
stack. This does not make shared mod state or Lua runtimes thread-safe.


## 独立导出 `rm_native_content_query_v1`（P2.1，版本 1）

`runtime/mod_native_content.h`；native 模组经 `dlsym(RTLD_DEFAULT, "rm_native_content_query_v1")` / `GetProcAddress` 取得，无需 `RmHostApi`：

```c
typedef struct RmNativeContentQueryV1 {
    uint32_t size;    // sizeof(RmNativeContentQueryV1)
    uint32_t version; // 1
    int (*meta_get)(const char *kind, uint32_t id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
    int (*meta_count)(const char *kind);
    int (*meta_at)(const char *kind, uint32_t index, uint32_t *id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
} RmNativeContentQueryV1;
```

- 只读查询全局内容目录（`RmClaim` 元数据）：`weapon_piece`/`style_id`/`icon_slot`/`model_id`/`item`/`equipment`/`trait`/`monster`/`quest`/`map`/`recipe`；
  `meta_get`/`meta_at` 返回写入字节数（找不到/非法 ≤0），字符串 UTF-8 NUL 结尾并按调用方缓冲截断（安全）；`meta_count` 未知 kind 返回 0。
- 数据由 Lua `mhgu`/native 在 `finalize`/claim 时写入，模组回滚/卸载/shutdown 自动释放；信任模型下 mods 互信，仅提供只读视图。
- 守卫：`tools/check_host_symbols.py` 导出清单更新为 **30 项**（新增 `rm_native_content_query_v1`、`rm_native_content_claim_v1`、`rm_native_content_meta_set_v1`；Windows CI 构建后校验）。
- 测试：`tests/native_content_mod.c`（native fixture，dlsym 查询 Lua 注册的 0x7f70 weapon_piece 元数据、owner/json/截断/缺失/未知 kind）
  + `tests/test_runtime_mod.c::test_native_content_query`；`make ci` **730 checks** 双后端、leak **650/0**。

### 写路径（同一独立导出，版本 1）

`runtime/mod_native_content.h` 另定义（需传 `mod` 的 `RmHostApi *`，用 `api->ctx` 识别归属模组）：

```c
typedef struct RmNativeContentClaimV1 {
    uint32_t size, version; // 1
    const char *kind;       // weapon_piece/icon_slot/style_id/model_id/item/equipment/trait/monster/quest/map/recipe
    uint32_t id;            // 显式 id，或 0 = 在该 kind 允许范围内分配最低空闲 id
    const char *json;       // 可选 metadata（NULL/空允许，<=8192B）
    uint32_t *out_id;       // 必填：输出占号/分配的 id
} RmNativeContentClaimV1;
int rm_native_content_claim_v1(const struct RmHostApi *api, const RmNativeContentClaimV1 *spec);
int rm_native_content_meta_set_v1(const struct RmHostApi *api, const char *kind, uint32_t id, const char *json);
```

- 占号/自动分配/冲突与 Lua `rm.content_claim/alloc` 共用 `RmClaim`；metadata 写入同一全局目录；初始化失败或卸载时自动释放
  （metadata 设置失败会回滚刚占的号）。测试 `tests/native_content_mod.c`：显式 0x7f71 + metadata、自动分配 trait、重复占号被拒、
  `meta_set` 更新、经 query 读回（`meta_count("weapon_piece")=2`、owner=`native-content`、`"updated":true`、trait 计数=1）；
  卸载后 `registry-native-free` 重新占 0x7f71 成功。
- 守卫：`tools/check_host_symbols.py` 导出清单更新为 **30 项**（新增 `rm_native_content_query_v1`、`rm_native_content_claim_v1`、
  `rm_native_content_meta_set_v1`；Windows CI 构建后校验）。


## 独立导出 `rm_native_instance_v1`（P2.1，版本 1）

`runtime/mod_native_content.h`；native 模组经 dlsym/GetProcAddress 获取 `RmNativeInstanceV1*`（无需 RmHostApi 读取；create/update/remove 传本模组 api）：

```c
typedef struct RmNativeInstanceV1 {
    uint32_t size, version; // 1
    int (*create)(const RmHostApi *api, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out_id);
    int (*get)(uint32_t id, char *kind, cap, uint32_t *content_id, uint32_t *level, char *owner, cap, char *json, cap);
    int (*count)(const char *kind);            // NULL/"" = all kinds
    int (*at)(uint32_t index, const char *kind, uint32_t *id, char *kind, cap, uint32_t *content_id, uint32_t *level,
              char *owner, cap, char *json, cap);
    int (*update)(const RmHostApi *api, uint32_t id, uint32_t level, const char *json);
    int (*remove)(const RmHostApi *api, uint32_t id);
} RmNativeInstanceV1;
```

- 与 Lua `rm.instance_*`/`mhgu.give` 共用宿主 `RmInstance` 表：引用已占号内容、自动递增 ID、跨模组可读/枚举、update/remove 仅属主、卸载自动释放；
  字符串 NUL 截断安全。测试 `tests/native_content_mod.c`：为 native 占号的 0x7f71 创建 level 2 实例、count/at/get、update 到 level 4 + meta 读回、
  remove + count=0；C 测试随后用 Lua `registry-inst-free` 确认 native 模组卸载后 `instance_list("weapon_piece")` 为空。
- 守卫：`tools/check_host_symbols.py` 导出清单更新为 **30 项**（新增 `rm_native_instance_v1`）。
- 验证：`make ci` **730 checks** 双后端、leak **650/0**。
