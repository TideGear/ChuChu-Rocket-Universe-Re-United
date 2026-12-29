# Controls Reference

Desktop/PC builds (Windows, Mac, Linux, etc.) use the **original Mac controls** natively. Mobile builds (Android, etc.) use the **iOS controls** as the reference.

## Control Mapping

| Action | Desktop (Mac / Windows / Linux) | Mobile (iOS / Android) | Notes |
|---|---|---|---|
| **Place arrow** | Left-click + drag on a tile (`SourceMouse` button 0) | 1-finger swipe starting on a tile | Drag vector is projected into the camera plane (`dx * right + dy * up`) and matched to the closest tile exit via dot product (`GameFieldNode.GetExitIndexForDir`). |
| **Remove arrow** | Click an arrow tile (without dragging past swipe threshold) | Tap an arrow tile | Cleared when pointer ends within tap slop without triggering a swipe direction. |
| **Rotate camera (yaw / pitch)** | **W A S D** or **Arrow keys**; left-drag off the board; right-drag anywhere (`SourceMouse` button 1); gamepad **right stick** | 1-finger drag starting off the board, or 2-finger drag anywhere | Controlled by `CameraGameplayController`. Respects per-level `RotationLeftRightConstraints` and `RotationUpDownConstraints`. |
| **Zoom camera** | Mouse scroll wheel (`CameraZoom`); **`-` / `=`** (`CameraButtonZoomOut/In`) | 2-finger pinch / spread | Moves camera along its view vector within the level's `ZoomConstraints`. |
| **Play / Go** | Space / Enter (or click Play button); gamepad **RB** | Tap Play button | Launches simulation. |
| **Reset** | Click Reset button; gamepad **LB** | Tap Reset button | Restores initial board state. |
| **Pause / Back** | **Escape**; gamepad **Start / Back** (`JoyAny0`) | On-screen Back / Pause button; Android Back gesture | On Android, Back cancels an active drag/swipe first, otherwise navigates back / pauses. |
| **Menu navigation / select** | Mouse hover + click; **WASD / Arrow keys** + **Enter / Space**; gamepad **left stick / D-pad** + **A** (Select) / **B** (Back) | Tap / drag scroll | Desktop keeps mouse hover and keyboard/gamepad selection brackets mutually exclusive. |
| **Gamepad (MFi / XInput)** | XInput pads mapped to Apple extended gamepad profile in `src/plugins.cpp` | MFi / HID gamepads | Left stick / D-pad move the tile cursor and trigger face-following (`OnTargetChanged` / `OnTargetSnap`). |

## Internal Architecture

1. **`GameplayControllerManager` controller slots** (identical in both Mac 1.2.1 `common_scenes-1839269721` and iOS 1.3.0 `common_scenes-3517423676`):
   - `m_gameplayControllerMultiTouch` -> `GameplayTileSwipeController` (handles 1-finger tile swipes and delegates non-tile / multi-finger touches to the camera).
   - `m_gameplayControllerTile` -> `GameplayTileRadialMenuController` (alternative tile-selection mode).
   - `m_gameplayControllerCursor` -> `GameplayCursorController` (gamepad cursor across 3D cube/sphere faces).
2. **Mouse vs. Touch input sources**:
   - `SourceMouse` (`0xdf7ee0`) wraps mouse buttons `0` (left) and `1` (right) into the same `MultiTouch` touch list used by `SourceTouchScreen`.
   - `InputTypeResolver.ResolveTouchInput` (`0x40c120`) selects between them via `m_touchDevice`.
   - Because `GameplayTileSwipeController.ValidToInteract` (`0x5b7cd0`) only returns `true` for a single pointer hitting `"TileRoot"`, a 1-finger drag off the board or any 2-finger gesture automatically routes to `CameraGameplayController.OnPointerDown` (`0x3b10e0`).
3. **Camera rotation modes** (`CameraGameplayController.UpdateTransformFromDeltas`, `0x3af960`):
   - **`AxisAlignedToCamera = 0` (Euler orbit):** Accumulates clamped pitch (`m_anglesOffset.x`) and yaw (`m_anglesOffset.y`) and computes `Quaternion.Euler(m_anglesStart + m_anglesOffset)`. Keeps world-up upright.
   - **`AxisAlignedToCamera = 1` (Trackball tumble):** Applies incremental `Quaternion.AngleAxis` rotations around the camera's local right and up axes, avoiding gimbal lock at poles on free cubes and spheres.

## Extracted Tuning Constants (iOS 1.3.0 & Mac 1.2.1)

Values verified identically in both shipped `common_scenes` bundles:

| Field | Value | Component |
|---|---|---|
| `m_inputMovementMultiplier` | `10.0` | `CameraGameplayController` |
| `m_inputAngleMultiplier` | `80.0` | `CameraGameplayController` |
| `m_falloffTime` | `1.0` | `CameraGameplayController` |
| `m_zoomSensitivity` | `1.0` | `CameraGameplayController` |
| `m_rotationLeftRightTargetSensitivity` | `30.0` | `CameraGameplayController` |
| `m_rotationUpDownTargetSensitivity` | `30.0` | `CameraGameplayController` |
| `m_nodeSelectionMinAngle` | `30.0°` | `GameplayTileSwipeController` / `RadialMenu` / `Cursor` |
| `m_nodeToCameraMaxAngle` | `75.0°` | `GameplayTileSwipeController` / `RadialMenu` / `Cursor` |
| `m_controllerDeadZone` | `0.2` | `GameplayTileSwipeController` / `RadialMenu` / `Cursor` |
| `m_controllerSelectThreshold` | `0.5` | `GameplayTileSwipeController` / `RadialMenu` / `Cursor` |
| `m_arrowDisplayTime` | `0.1 s` | `GameplayTileSwipeController` / `RadialMenu` |
| `m_invalidArrowPlacementDelay` | `0.5 s` | `GameplayControllerManager` |
| `m_speedMultiplier` | `1500.0` | `GameplayCursorController` |
