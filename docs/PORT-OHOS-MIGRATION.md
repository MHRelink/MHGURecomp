# MHGUXX-Relink 鸿蒙移植（port/ohos 分支）— 从 MHGU-XX-Relink ohos/main 迁移

2026-12-21。MHRelink/MHGU-XX-Relink 已改名 **MHGUXX-Relink**（同一仓库）；本地旧工作区
`MHGU-XX-Relink-OHOS`（fork fengs2021/MHGU-XX-Relink，分支 ohos/main）上是真机验证过的 OHOS 移植。
本分支 = 新 master + 23 个 OHOS 提交 cherry-pick + 适配提交（7d90f7f）。

## 已验证（2026-12-21 实测）

- `make PLATFORM=ohos -j` 全链编译 → `build-ohos/lib/libmhgucore.so`（49.5MB）
- hvigor 出包 → `hap-build/mhgu-relink-ohos-unsigned.hap`（27MB，bundle `com.mhgu.relink.ohos`）
- `BUNDLE=com.mhgu.relink.ohos scripts/sign-offline.sh` 离线签名（profile 用 HoKit 现存的
  com.mhgu.relink.ohos_*.p7b，无需重新登录华为云）
- `hdc install -r` 装机成功；`aa start` 启动成功；启动探针 ark_probe.log：
  onCreate → onWindowStageCreate → loadContent → 停在游戏目录选择页（无 dump 的预期行为）

## 构建与出包

```
make PLATFORM=ohos -j$(nproc)      # libmhgucore.so（依赖全部预编译，路径见 ohos/scripts/deps.env）
bash /root/build/mhgu-ohos/build_hap_fast.sh   # 旧链（源指旧仓库）；新链见下
```

新仓库快链（ext4 + hvigor 缓存）：
```
SRC=<本仓库>/ohos/mhgu-hap → rsync 到 /root/mhgu-hap-fast2/proj
cp build-ohos/lib/libmhgucore.so → proj/entry/libs/arm64-v8a/
ln -s /root/mhgu-hap-cache/node_modules; link_ohmodules.sh
local.properties sdk.dir=/root/ohos-hms/sdk-hms-<hash>     # 版本目录的父目录！
env -u DEVECO_SDK_HOME HVIGOR_USER_HOME=/root/ohos-sdk-build/hvigor-home \
  OHOS_BASE_SDK_HOME=$SDK node node_modules/@ohos/hvigor/bin/hvigor.js \
  --mode module -p product=default -p module=entry@default assembleHap --no-daemon --no-parallel
```

签名装机：
```
BUNDLE=com.mhgu.relink.ohos scripts/sign-offline.sh hap-build/mhgu-relink-ohos-unsigned.hap \
  hap-build/mhgu-relink-ohos-signed.hap
tools/hdc-oh/hdc.exe -t <ip>:45957 install -r <signed.hap>
tools/hdc-oh/hdc.exe shell "aa start -b com.mhgu.relink.ohos -a EntryAbility"
```

## PC / 2in1（x86_64）

HarmonyOS PC（2in1）与 HarmonyOS IDE 的 PC 模拟器走同一套 HAP/NAPI 启动器，但运行时是 **x86_64 musl** 构建（提交
`c7bf137 ohos: add keyboard/mouse input, windowed 2in1 mode and an x86_64 build`）：

- 构建：`make PLATFORM=ohos-x86_64 -j$(nproc)`（`ohos/ohos-x86_64.mk`；`TARGET=--target=x86_64-linux-ohos --sysroot=$(SDK)/sysroot`，
  输出 `build-ohos-x86_64/lib/libmhgucore.so`）。依赖树/FFmpeg 与手机 arm64 分开（`obj-ohos-x86_64/...`）；sysroot 用
  `/root/ohos-hms/.../native`（见 `ohos/ohos-x86_64.mk` 顶部 `SDK ?=`）。
- HAP：`ohos/mhgu-hap/entry/build-profile.json5` 的 `abiFilters` 含 `x86_64`；`module.json5` 的 `deviceTypes` 含 `2in1`；NAPI
  模块按 `OHOS_ARCH_ABI` 选择 `libs/<abi>/libmhgucore.so`。把 x86_64 的 `libmhgucore.so` 放进 HAP 对应 `libs/x86_64/`（按现有
  hvigor 流程），phone 仍用 `libs/arm64-v8a/`。
- 行为：`deviceType=2in1` 时保留窗口装饰、尺寸限制 960x540..3840x2160、默认 1600x900，不进入沉浸全屏；ArkTS 把
  `KeyEvent`/`MouseEvent`/`AxisEvent` 转给运行时（键鼠输入、滚轮/相机），物理键盘经 `imeInput` 输入文本。
- 可移植性：`libqos.so`/`libnative_display_soloist.so` 改为 `dlopen` 可选（2in1 模拟器没有它们，硬依赖会导致 core 加载失败）；
  `gamelib.c` 跳过 `__builtin_cpu_supports`，`sampler.c` 用 x86_64 musl 的 `ucontext` gregs；`NULL_GPU=1` 构建可链接。
- 验证边界：`c7bf137` 记录了 2in1 窗口/键鼠/PC 模拟器可用与上述适配；仓库内没有单独的“物理 HarmonyOS PC 真机”验证报告（手机
  `ohos/docs/PORT-VALIDATION.md` 是 arm64 记录）。README/FAQ 多语言已同步声明 PC（x86_64/2in1）支持与“从源码构建、无 PC 预编译产物”。

## 功耗优化 / 性能（PR #15，2026-12-25 合并，`74bd3d6`）

来自 `fengs2021:port/ohos` 的 OHOS 功耗优化（28 文件 +822/-50；桌面/Android 改动均在 `MHGU_OHOS`/`__OHOS__` 或移动端守卫内）：

- **系统调度**：主线程 QoS `OHOS_QOS_USER_INTERACTIVE`；GamePerformance scene heartbeat（`ohos_perf_tick`）保持帧率与 CPU/GPU/DDR 档位；
  ArkTS 侧用 `displaySync.setExpectedFrameRateRange` 上报 ini FPS（min 45 / expected fps / max fps，低于 60 时下限 24），不注册帧回调，
  后台停止；DisplaySoloist rate hint（`ohos_rate_hint_set`）。空闲档降帧时同一 `idle` 标志同时告知系统画面变轻（关闭阴影/粒子），
  档位/标志变化时重发 ConfigInfo。
- **轮询 → 推送**：runtime 的 cloud/ui 写入方调用 `ohos_request_notify_hook()`，shell 通过 napi `setWakeup` 获得一次 JS 回调并按真实请求
  排空；`setWakeup()` 仅在 core 未安装 hook 时返回 false，旧 core 才保留 200ms 安全网定时器。系统键盘跟随 `textinput_begin/end/update`
  事件（去掉 100ms watch 线程）；后台 `pollsCtl` 清理 request/error/thermal 定时器并撤回帧率上报，回前台重建；`ShowTemperature` 与
  `ShowPower` 均 Off 时跳过 1s 设备轮询；`onAreaChange` 突发（旋转/全屏动画）120ms 防抖（避免重建 swapchain）。
- **空闲帧率档**（`runtime/power_tier.c`）：菜单静默 `MHGU_IDLE_FPS`(30) 帧/`MHGU_MENU_QUIET`(2s) 或游戏世界 `MHGU_IDLE_TIMEOUT`(8s)
  后降 cap，真实输入当帧恢复 ini FPS（`MHGU_IDLE_FPS=0` 关闭）；档位变化经 `setPowerTierNotify` 通知 shell 重报 LTPO 帧率。
- **电池功耗读数**（`runtime/perfstats.c`）：`[Performance] ShowPower = Off|WithFPS|ByItself` 在 FPS 下或独立框（`TOUCH_DISPLAY_POWER`，可拖动）
  显示瓦数，充电中显示 `chg`；shell 读取 `batteryInfo.voltage/nowCurrent/chargingStatus` → `mhgu.setDeviceStats()`，模块 5 样本中位数 +
  EMA 0.3 平滑、非法读数过滤（连续 6 次清历史）、`chg` 锁定 30s；`MHGU_PWR_LOG=1` 记录 `power.csv`（2MB 轮转 `power.csv.1`）。
- **修复**：`s_display_keys` 增加 `display_power`（修复启动时 `strcmp(name, NULL)` SIGSEGV）并加 `_Static_assert` 保持每 key 对应；
  崩溃报告打印 lr 模块偏移；新模块不写 `rt_log`（避免单线程 FILE*/状态竞态）。
- **验证**：作者在 HarmonyOS 手机 SGT-AL10（aarch64）实机启动运行；`PLATFORM=ohos` arm64/x86_64、`linux`、`android arm64-v8a` 构建通过；
  合并前本地（Linux）验证 `make -j8`、`make ci`（749 checks + audio-pack 38 + docs-links）、`test-settings`/`test-settings-panel`/`test-touch`/
  `test-touch-hud`（touch 7005 checks）均通过；OHOS 运行时行为（LTPO/rate hint/空闲档/电池读数）未在本地 OHOS 真机复测。

## 迁移冲突要点（重做时直接看这里）

1. `runtime/haptics.c` master 已删（震动并进 host_input.c 的 SDL_Haptic 路线）：cherry-pick 时
   **保留 OHOS 版文件**（OH_Vibrator 实现）+ haptics.h；其引用的
   config_live_touch_vibration/phone_rumble 在 master 已删 → 恒真（7d90f7f）。
2. `runtime/settings_panel.cpp` master 已长出 TOUCH_PAGE（PAGES=11）：合并成
   `(__ANDROID__||MHGU_OHOS)` 12 页（+DB_PAGE 图鉴 tab）；c83332c 的手机式绿色开关分支保留、
   值渲染统一走 master 的 value_text 路径。
3. 行尾地雷：master 的 runtime/main.c 是 CRLF、旧分支 LF → 全文件假冲突；`git diff
   --ignore-cr-at-eol` 看真实差异（fe02d0f 对 main.c 只是改名+STAGE 诊断，整体弃用取 master）。
4. Makefile 的 bundled FFmpeg 规则套 `ifneq ($(FFMPEG),system)`；**make 变量赋值行尾注释的
   空格会进值**（`FFMPEG := system   # ...` → "system   " ≠ "system"），注释必须换行。
5. FFmpeg 用本仓 musl 预编译树 `obj-ohos/arm64-v8a/ffmpeg-9.0.2`（第一次 make PLATFORM=ohos 时
   bundled 路径构建的产物）；旧 relink/deps 的 FFmpeg 是 bionic 编的（file 协议用 `__errno`），
   musl 链接 undefined，不可用。
6. ohos.mk 的 `O/B` 必须 `:=`（master 的 `O ?= obj` 先定义，`?=` 不覆盖）。

## 游戏代码（libmhgugame.so）

需要玩家自己的 Switch dump：`make gen GAME=<exefs/romfs 目录>` 后再 `make PLATFORM=ohos`。
旧 dump 产物在旧工作区 `MHGU-XX-Relink-OHOS/generated/`（298MB），但其 GAMELIB_ID 与本树
GENFLAGS 绑定，master 的 tools 变过则拒载——重跑 `make gen` 最稳。

## 未做 / 备选路线

- **SDL 3.5.2 官方 OpenHarmony 后端路线**（非本分支主形态）：SDL 3.4 线没有 OHOS 后端（2026-09
  上游才合入），分支 `port/ohos-solo` 是完整探索：SDL 3.5.2 官方后端（Vulkan VK_OHOS_surface +
  OHAudio + 触摸）构建通过、出过 19.9MB HAP。旧路线（自写 napi 壳 + 打补丁的 SDL 3.4.18
  OHOS 驱动）是真机验证过的，故迁移它；solo 路线留作后续升级。
- 真机完整玩法验证（选目录 → core 加载 → Vulkan 出画面）待用户手动过一遍。
- `mhgu-relink-v1-unsigned.hap` 是 solo 路线的早期产物，已无对应分支 HEAD，可删。

## 6. 闪退排查经验（2026-12-21 真机）

真机进游戏闪退，靠 stderr 双写到沙箱（`ohos_window.c` 的 `redirect_stderr` 固定写
`/data/storage/.../files/mhgu_stderr.log`，hdc 可读）才抓到崩溃点。先后修了 4 个：

1. **游戏代码库缺失**：HAP 里必须有 `libmhgugame.so`（109MB）。用 dump 走 `make gen` + 全量编译产出，
   GAMELIB_ID 必须与 core 一致（core 里 `strings | grep 16位hex` 看需要的 ID）。
2. **编译路径错乱**：Makefile 的 `O`/`B` 的 OHOS 分支必须在 `include ohos/ohos.mk` **之前**定义，
   否则 `GEN_OBJ`（早期变量）算成 `obj/gen/...`，而对象是 `obj-ohos/arm64-v8a/gen/...`，
   make gen 后找不到对象。
3. **VMA 断言**：`vma.o` 规则必须显式 `-std=c++17`，否则 `vma_aligned_alloc` 走 fallback 断言失败。
4. **ImGui Vulkan 断言**：OHOS 保持**原生 Vulkan 真实原型**（`VK_DEFS`/`IMGUI_VK`/`IMGUI_VK_INC` 三处全空），
   ImGui 后端 `g_FunctionsLoaded` 默认 true，不需要 LoadFunctions()。
   曾误改成 Android 式 `VK_NO_PROTOTYPES` 想让两边都对上，结果踩中 ohos.mk 注释警告的坑：
   vk_globals 全局表被两份副本覆盖，resolve_all 写进不属于它的库，第一次调用跳进 .bss → SIGSEGV。
   **OHOS 绝不能开 VK_NO_PROTOTYPES**，这是平台既定路线。

**最大的坑**：命令行宏（如 `VK_DEFS`）变化**不会触发 make 重编已有 .o**——曾出现 device.o（旧）+ imgui.o（新）
混合，产生各种隐蔽的断言/SIGSEGV。改这类配置后必须 `rm -rf obj-ohos/arm64-v8a` 全量重编。
**清 obj 前先备份 `obj-ohos/arm64-v8a/ffmpeg-9.0.2`**（头/lib/.built 都在里面，ohos.mk 的 stamp 规则只 touch
不重建），否则编译报 `touch .../ffmpeg-9.0.2/.built: No such file`。恢复：cp -a 备份回该目录 + touch .built。

**最终验证**：真机稳定存活 20s+，log 显示 shader prewarm 5582 programs 完成、存档/字体/UI 全加载。

## 7. 启动性能画像（2026-12-22 真机，暖启动）

| 阶段 | 耗时 | 说明 |
|---|---|---|
| core 初始化 + 游戏库加载/重定位 | ~1.2 s | libmhgugame 72695+28089 函数 |
| romfs 读取（35531 文件，12.3 GB 镜像） | 0.52 s | 已 8 线程并行 |
| 服务/音频/hid 初始化 | ~0.9 s | |
| Vulkan + shader prewarm | 0.4 s | **冷启动 18.6 s**（5582 程序翻译，GPU 绑定缓存无法预置，装后一次） |
| 存档挂载/字体测量 | ~1.3 s | |
| prompts 按钮图（19 个 arc 遍历） | 3.0 s → **2.2 s** | 本轮并行化（18 个每语言 arc 双线程读，sheets 表加锁去重） |
| 游戏静默 boot（guest 代码内部） | ~9.9 s | 无日志点，游戏固有行为，移植层无法优化 |
| 开场动画（movie06.mp4） | ~40 s | 游戏固有；触屏点击可跳过 |

结论：暖启动可优化空间已用尽；冷启动的大头是 shader 首次翻译（GPU 厂商缓存，无法预分发）。
