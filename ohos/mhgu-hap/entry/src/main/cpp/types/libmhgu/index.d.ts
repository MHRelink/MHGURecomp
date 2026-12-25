export const setHome: (dir: string) => void;
export const setEnv: (name: string, value: string) => void;
export const start: (surfaceId: string, width: number, height: number) => number;
export const stop: () => void;
export const touch: (phase: number, id: number, x: number, y: number) => number;
export const key: (scancode: number, keycode: number, down: number) => number;
// 指针（2in1 鼠标）：action 0 按下 / 1 抬起 / -1 只移动；button 0 左 1 右 2 中；x/y 归一化到组件(0..1)
export const mouse: (action: number, button: number, x: number, y: number) => number;
// 滚轮：notches > 0 向前滚
export const wheel: (notches: number) => number;
export const pullError: () => string;
export const appEvent: (state: number) => number;
export const takeCloudRequest: () => string;
export const setWakeup: (cb: () => void) => boolean;
export const cloudSnapshot: () => ArrayBuffer;
export const iniGet: (section: string, key: string) => string;
export const iniSet: (section: string, key: string, value: string) => number;
export const takeUiRequest: () => string;
export const finishUiRequest: (result: number) => void;
export const pickFolder: (what: number, path: string) => void;
// ArkTS 系统输入法 -> native：kind 0=插入 text，1=退格，2=回车
export const imeInput: (text: string, kind: number) => void;
export const getEnv: (key: string) => string;

// ArkTS 每 2 秒推送电池温度(0.1°C)与 thermal level（overlay 温度显示）
export const thermal: (tempTenths: number, level: number) => void;
export const setDeviceStats: (uv: number, ma: number, chargeState: number) => void;
export const setPowerTierNotify: (cb: () => void) => void;
export const getPowerTier: () => number;
export const setPowerTierEnabled: (on: number) => void;
export const zipInflate: (data: ArrayBuffer, maxOut?: number) => ArrayBuffer;
