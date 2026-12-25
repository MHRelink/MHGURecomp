import { UIAbility, AbilityConstant, Want } from '@kit.AbilityKit';
import { window } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import mhgu from 'libmhgu.so';
import { fileIo as fs } from '@kit.CoreFileKit';
import { deviceInfo } from '@kit.BasicServicesKit';


export default class EntryAbility extends UIAbility {
  // 前后台 -> SDL 生命周期事件（runtime 在 WILL_ENTER_BACKGROUND 重置触屏按键、停震动；Android 的 SDL Activity 同款）
  onBackground(): void {
    AppStorage.setOrCreate<boolean>('inForeground', false);  // (云存档提示：后台不弹，回来再弹)
    AppStorage.setOrCreate<number>('pollsCtl', (AppStorage.get<number>('pollsCtl') ?? 0) + 1);
    try { mhgu.appEvent(1); } catch (e) { /* core not loaded yet */ }
  }
  onForeground(): void {
    AppStorage.setOrCreate<boolean>('inForeground', true);
    AppStorage.setOrCreate<number>('pollsCtl', (AppStorage.get<number>('pollsCtl') ?? 0) + 1);
    try { mhgu.appEvent(0); } catch (e) { /* ignore */ }
  }
  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
  }
  onWindowStageCreate(windowStage: window.WindowStage): void {
    // loading 页 = startWindow（module.json5 的 startWindowIcon / startWindowBackground），
    // 原生核心起来之前屏幕上就是它，这里不另做 ArkTS loading 页面。
    windowStage.loadContent('pages/Index', (err) => {
        if (err.code) hilog.error(0x4D4755, 'MHGUShell', 'loadContent failed: %{public}d', err.code);
      // 手机上沉浸式全屏（画面铺到状态栏/导航栏底下）；2in1（PC/PC 模拟器）上是窗口化：
      // 保留标题栏与最小化/最大化，给一个默认窗口尺寸和一个最小尺寸，缩放/最大化由系统窗口管理器管。
      try {
        const win: window.Window = windowStage.getMainWindowSync();
        const devType: string = deviceInfo.deviceType;
        const is2in1: boolean = devType === '2in1';
        if (is2in1) {
          // 窗口化：不占满屏、保留装饰、可缩放。1920x1080 是 3D 渲染的默认分辨率，窗口就按它开。
          win.setWindowDecorVisible(true);
          win.setWindowLimits({ minWidth: 960, minHeight: 540, maxWidth: 3840, maxHeight: 2160 });
          try { win.resize(1600, 900); } catch (e1) { /* 有些版本不允许未激活时 resize */ }
          win.setWindowKeepScreenOn(true);
        } else {
          win.setWindowLayoutFullScreen(true);
          win.setWindowSystemBarEnable([]);
          win.setWindowKeepScreenOn(true);
        }
      } catch (e) {
        hilog.warn(0x4D4755, 'MHGUShell', 'window setup failed: %{public}s', JSON.stringify(e));
      }
    });
  }
}
