# Camera Studio 模块边界

Camera Studio 将轨迹和录制逻辑、界面交互、编辑器适配分开。核心逻辑可以在不创建窗口、不启动 CUDA 的测试程序中运行；现有预览仍通过主编辑器的串行渲染流程完成。

## 目录与职责

| 文件 | 职责 | 主要依赖 |
|---|---|---|
| `src/camera_studio/CameraPath.h` | 关键帧、路径时长、位置/FOV/四元数插值 | STL、GLM |
| `src/camera_studio/CameraSession.*` | 当前轨迹、输出设置、选中项、编辑命令、撤销/重做、播放时间轴 | CameraPath |
| `src/camera_studio/CameraPathIO.*` | v1 JSON 读取、完整校验、可靠保存 | CameraSession 的数据类型、JSON、文件系统 |
| `src/camera_studio/CameraRecordingJob.*` | 固定轨迹/输出快照、确定帧序、录像任务生命周期 | CameraPathIO 校验、MjpegAviWriter |
| `src/writer/MjpegAviWriter.h` | JPEG 编码与 AVI/MJPEG 写入、索引及封尾 | STL、已有 stb 编码器 |
| `src/camera_studio/CameraStudio.*` | ImGui 面板、轨迹地图、交互状态、任务协调 | Session、IO、RecordingJob、CameraStudioHost、ImGui/ImGuizmo |
| `src/camera_studio/CameraStudioHost.h` | 相机、输入、视口、场景采样、预览请求的宿主能力接口 | CameraPath、STL；无 CUDA/OpenGL 类型 |
| `src/camera_studio/EditorCameraStudioHost.*` | 连接 SplatEditor、全局相机/输入、GPU 渲染与读回 | 现有编辑器、CUDA、OpenGL |
| `tests/camera_studio/` | 无窗口核心回归测试及测试专用 stb 实现 | camera_studio_core |
| `cmake/camera_studio.cmake` | 核心库、宿主源文件和可选测试目标 | 现有 CMake 主工程 |

依赖方向为：`CameraStudio -> 核心模型 / CameraStudioHost <- EditorCameraStudioHost -> SplatEditor`。界面不直接访问 `SplatEditor`、`GLRenderer`、`Runtime` 或 CUDA/OpenGL；具体宿主访问集中在适配层。`camera_studio_core` 是独立静态库，不链接编辑器、ImGui 或 GPU 库。

## 状态与生命周期

- `CameraSession` 持有轨迹和输出参数。撤销/重做同时恢复两者；播放只接收显式 `dt`，不读取全局帧时间。界面自己的地图拖动、面板开关、控件手势仍属于 `CameraStudio`。
- `CameraRecordingJob::start` 保存轨迹与输出参数副本。随后每个成功提交的 RGB 帧推进一次帧序；渲染慢只影响实际耗时，不改变视频中的采样时刻。开路径包含终点，闭环不重复最后的起始姿态。
- 预览纹理、CUDA 像素/状态缓冲及概览相机快照由 `EditorCameraStudioHost` 管理。接口返回的是借用纹理句柄，调整预览尺寸或 `shutdown` 后旧句柄失效。
- `close()` 停止录制并封尾、结束交互、恢复概览相机，保留预览资源缓存以便重新打开。`CameraStudio::shutdown()` 在 `close()` 后释放宿主预览资源，进入终止状态；重复调用不重复释放，之后的公开入口不再调用宿主。主循环退出回调必须在图形上下文销毁前调用 `shutdown()`；未显式关闭时由析构补充清理。宿主适配层本身的资源释放是幂等操作，不表示已经终止的 CameraStudio 可以重开。

预览依然复用主编辑器的 staged renderer。适配层在一次预览中保存、临时调整并恢复编辑器渲染状态和 OpenGL 状态。它仍受主编辑器的资源所有权、当前图形上下文及串行调用顺序约束；这次拆分没有把渲染器变成可并行或可重入服务，也没有消除主工程原有的全局状态。

## 文件兼容与失败处理

路径文件保留 `splatshop-camera-path` / version 1，包含 `cameras`、`closed`、`smooth` 和输出分辨率/FPS/JPEG 质量。`overwriteVideo` 是运行时偏好，不新增到 v1 JSON。读取先构建并校验完整文档，成功后调用方再替换当前会话。

保存先校验数据，将完整 JSON 写入同一文件系统中的临时文件，关闭成功后才替换目标。替换失败保留原文件；临时内容通过作用域清理。录制取消会为已成功写入的帧补齐 AVI 长度与索引；没有完成的路径不会被描述为完整录制。

## 核心测试

从仓库根目录运行：

```powershell
cmake -S . -B build -DSPLATSHOP_BUILD_CAMERA_STUDIO_TESTS=ON
cmake --build build --config Release --target camera_studio_tests camera_studio_lifecycle_tests -- /m
ctest --test-dir build -C Release -R camera_studio_ --output-on-failure
```

测试执行不需要 GPU 或窗口；仓库级 CMake 配置仍检查主工程原有的构建依赖。测试单独编译 `stb_image_write_impl.cpp`，不链接主程序的编码实现，避免重复定义。

测试覆盖插值端点、闭环/重复位置、四元数最短弧，轨迹与输出参数历史、编辑命令、显式时钟播放，JSON 往返和非法输入拒绝，Windows 文件锁导致的保存替换失败，以及冻结录制快照、确定帧序、完整/取消录像的 RIFF 长度、帧数、JPEG 边界和 AVI 索引。检查使用显式失败返回，在 Release 中仍有效。

这些测试验证核心逻辑和输出文件，不替代编辑器 GUI 操作、真实场景预览画面或 GPU 资源恢复的运行验收。

`camera_studio_lifecycle_tests.cpp` 另外通过 Mock Host 和无后端 ImGui context 验证打开/关闭/重新打开、终止后禁止宿主调用、析构兜底，以及预览请求和宿主纹理传递。它不创建原生窗口、不调用 GPU；实际 CUDA/OpenGL 资源释放仍需编辑器启动/关闭的 smoke 验证。
