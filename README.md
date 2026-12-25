# Be My Eyes

Skyrim SE / AE 的 SKSE 第一人称固定摄像机插件（C++23 / CommonLibSSE-NG）。

## 功能

| 需求 | 实现 |
|---|---|
| 固定第一人称摄像机、防抖 | 每个相机帧在 `PlayerCamera::Update` 内部（`TESCamera::Update` 调用点之后）接管相机：位置固定在角色胶囊中轴上，不再叠加原版第一人称的弹簧位移、俯仰偏移、坐姿旋转分量与自动闲逛镜头 |
| 防视角穿透 | ① 水平位置取角色碰撞胶囊中心轴，贴墙时相机不会伸出胶囊半径而穿进墙体；② 第一人称显示身体时隐藏身体模型的头部节点，避免在眼位看到头颅内侧；③ 低头时动态收紧近裁剪面（`fNear` 从 15 收到 4），防止近裁剪切穿身体/地面 |
| 身高 / 跳跃 / 蹲下等高度变量 | 眼高 = `Actor::GetHeight()`（含种族身高、角色缩放、`setscale`）× `fEyeHeightRatio`，再乘姿态倍率：潜行 `fSneakEyeRatio`、游泳 `fSwimEyeRatio`、坐姿 `fSitEyeRatio`；腾空（`bhkCharacterController::kJumping`）时用更快平滑速率跟随 Z 并叠加 `fJumpEyeOffset`；最终高度做指数平滑，过滤台阶/姿态切换抖动 |
| 现实中能看见自己身体 | 第一人称解除原版对第三人称模型（`Get3D(false)`）的 `kHidden`，隐藏其头部与第三人称上臂（保留原版第一人称手臂/武器模型，避免双份手臂）；退出第一人称自动恢复原始缩放 |
| Unity 式 FOV 模型（环境光暗 + 人眼限制） | `FOV = clamp(种族FOV + fLightFOVRange × (2×黑暗度 − 1), fMinFOV, fMaxFOV)`。室内用 `INTERIOR_DATA::ambient` 亮度；室外用 `Sky::currentGameHour` 昼夜曲线并按雨雪折减；用指数平滑模拟人眼明暗适应（`fAdaptSpeed`）。默认 115° ± 4° → 暗处 119°、亮处 111° |
| 不同种族不同 FOV | `[RaceFOV]` 节按种族 EditorID 独立配置（`NordRace`、`KhajiitRace`…，去掉 `Race` 后缀也识别），未列出的种族回落到 `fBaseFOV` |
| 视野固定 115° 扇形 | `fBaseFOV=115.0`，`fMinFOV`/`fMaxFOV`/种族值都夹在该范围内；同时写入 `PlayerCamera::worldFOV` 与 `firstPersonFOV` |
| 原处景深与第一人称无关 | 不触碰任何 ImageSpace / DOF 数据，远景景深保持原版行为 |
| 彻底停用原版第一人称相机行为 | 每帧覆盖 `cameraRoot` 的局部旋转/位移并调用 `Update`；清零 `sittingRotation`、`currentPitchOffset`、`targetPitchOffset`、`dampeningOffset`、`lastFrameSpringVelocity`；关闭 `allowAutoVanityMode` |
| 热键仍是游戏内设置 | 不注册任何热键、不拦截输入；视角切换仍走游戏原生的 Toggle POV（控制设置里改键照常生效） |
| 无 MCM / 无 SKSE 菜单 | 纯 INI 配置：`SKSE/Plugins/BeMyEyes.ini` |
| 与其他第一人称相机模组冲突时自动关闭 | 启动时用 `GetModuleHandleW` 检测已加载模块（`ImprovedCameraSE.dll`、`FirstPersonPlugin.dll`/`IFPV`、`EnhancedCamera` 等，可配置）。命中则完全不挂钩相机，进游戏弹出提示并写日志 |

> SmoothCam 是第三人称镜头模组，不在冲突名单内。本插件通过 SmoothCam 公开 Mod API（`SmoothCamAPI.h`，V3）在 `kPostPostLoad` 申请接口：进入第一人称时调用 `RequestCameraControl` 接管相机控制并让 SmoothCam 的第三人称插值器保持后台更新，退出第一人称时 `ReleaseCameraControl` 交还，因此可共存且切换回第三人称无跳变。

## 安装

1. 将 `BeMyEyes.dll`、`BeMyEyes.ini`（可选 `BeMyEyes.pdb`）放到 `Data/SKSE/Plugins/`。
2. 需要 SKSE64 与 Address Library for SKSE Plugins（游戏版本 1.6.1170 对应 `versionlib-1-6-1170-0.bin`）。
3. 在 MO2 里启用本模组（不要手改 `modlist.txt`）。

## 配置

所有参数与中文说明见 `config/BeMyEyes.ini`。修改后读档/新开局生效。日志写入 DLL 同目录 `BeMyEyes.log`（`bDebugLog=1` 时每 120 帧输出一次相机位姿、眼高、FOV、环境黑暗度）。

## 构建

- 本机无 MSVC，走 GitHub Actions：`.github/workflows/build.yml`
- 子模块 `external/CommonLibSSE-NG` 钉在 v3.6.0（`d51fa09`，与目标机 `versionlib-1-6-1170-0.bin` 的 ID 集匹配）
- vcpkg 三元组 `x64-windows-static-md`（库静态 + CRT `/MD`），产物为单 DLL，无 spdlog/fmt 动态依赖
- 构建后自动跑 `scripts/check_plugin_dll.py` 与 `scripts/list_dependencies.py`，并发布到固定 Release 标签 `bemeyes-latest`

```bash
# 手动触发
gh workflow run build.yml --repo headoffundefined58-arch/BeMyEyes
# 取最新构建
curl -L -o BeMyEyes.zip https://github.com/headoffundefined58-arch/BeMyEyes/releases/download/bemeyes-latest/BeMyEyes-SE-AE.zip
```

## 实现要点（逆向依据）

- `PlayerCamera::Update`（AE 1.6.1170 RVA `0x8e29a0`，Address Library ID 50784；SE ID 49852）内 `+0x1A6` 处调用 `TESCamera::Update`，其后紧接目标相机目标逻辑。用 SKSE trampoline 以 5 字节 `call` 替换该调用点，先执行原调用，再执行 `CameraController::PostCameraUpdate`。
- 原版 `FirstPersonState::Update` 会朝 `cameraRoot->local` 写入带弹簧/摆动的旋转与位移并调用 `Update`；我们在其后用 `cameraRoot->local` 覆盖并再次 `Update(kDirty)`，因此原版第一人称的位移/旋转结果全部被丢弃。
- 旋转来自 `FirstPersonState` 虚表第 4 项 `GetRotation`（`[0]=dtor,[1]=Begin,[2]=End,[3]=Update,[4]=GetRotation`）返回的 `NiQuaternion(w,x,y,z)`，按引擎内联公式转 `NiMatrix3`。`bZeroAnimationSway=1` 时先临时把 `firstPersonCameraObj->world.rotate` 设为仅含偏航的 `SetEulerAnglesXYZ(0,0,GetAngleZ())` 再调用 `GetRotation`，从而去掉动画摇头分量，调用后立即恢复原值。
- 相机变换与 `cameraRoot->children[0]` 为 `NiCamera` 的层级关系参考 Improved Camera SE（MPL-2.0）的公开源码。

## 已知限制 / 待实机验证

- 本机无编译环境，DLL 由 GitHub Actions 编译；**尚未在游戏内实测**，首次进游戏请查看 `BeMyEyes.log`。
- 第三人称身体显示沿用 Improved Camera 的做法（解除 `kHidden` + 缩放头部/上臂节点）；如某些自定义骨骼节点名不同（找不到 `NPC Head [Head]` / `NPC L UpperArm [LUar]`），头部或手臂隐藏可能不生效，会在日志中体现。
- 近裁剪面写入 `NiCamera::viewFrustum.fNear`；若引擎在渲染前重算视锥，则该优化不生效（无副作用）。
- 仅支持第一人称相机状态（`kFirstPerson`）；家具、骑乘、狼人、吸血鬼领主等强制第三人称状态保持原版行为。
- 需要 Address Library 中存在上述 ID；未安装版本库时 CommonLib 会在加载期报错。

## 许可与致谢

- CommonLibSSE-NG（CharmedBaryon / alandtse，GPL-3.0 with modding exception）
- Improved Camera SE（ArranzCNL 等，MPL-2.0）：`PlayerCamera::Update` 调用点偏移与第一人称相机层级研究参考
- SKSE64 团队与 Address Library（meh321）
