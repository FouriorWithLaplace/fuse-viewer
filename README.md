# Fuse Viewer

Fuse Viewer 是一款基于 C++17、Dear ImGui 和 OpenGL 的桌面应用，用于编辑聚变系统模型。项目提供三维场景视口、节点图编辑器、可复用子图、参数计算和二维扫描结果可视化。模型计算由独立的本地 Python 工作进程执行，项目文件使用 `.fuse` 格式。

## 功能

- 创建立方体、三角锥和球体等场景对象，并在视口中检查场景。
- 在节点编辑器中添加、连接、配置和运行计算节点，创建子图及节点间映射。
- 运行单点计算和二维参数扫描，查看绘图节点生成的结果。
- 保存和打开 `.fuse` 项目，使用撤销和重做管理编辑历史。
- 使用内置 VSC 计算代码支持的磁约束配置和相关物理计算。

## 依赖

- Linux 环境、支持 OpenGL 3.3 的图形驱动和可用的显示会话。
- CMake 3.20 或更新版本、支持 C++17 的编译器。
- Boost（含 Boost.JSON，至少 1.75）、GLM、EnTT 3.12.2、Python 3.10 或更新版本。
- OpenGL 开发文件和 GLFW 3.3 或更新版本。
- Python 包 NumPy 1.26+、netCDF4 1.7.2+、h5py 3.11+。

Dear ImGui、ImPlot、ImGuizmo 和 imgui-node-editor 源码已包含在 `third_party/`。

## 构建

先安装系统依赖，以及 Python 运行时包。然后在项目根目录执行：

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install 'numpy>=1.26.0' 'netCDF4>=1.7.2' 'h5py>=3.11.0'

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DFUSE_VSC_PYTHON="$PWD/.venv/bin/python"
cmake --build build --parallel
```

EnTT 通过 CMake CONFIG 模式查找，配置时需要能找到 `EnTTConfig.cmake`。若安装在 `$HOME/.local`，CMake 会优先从该目录查找。

运行应用：

```sh
./build/fuse-viewer
```

也可以将 `FUSE_VSC_PYTHON` 设置为已有 Python 环境中的解释器路径。该环境需安装上述三个 Python 包。VSC 工作进程从项目的 `third_party/vsc/` 加载计算代码。

## 测试

```sh
ctest --test-dir build --output-on-failure
```

CMake 默认启用测试构建，包含编辑器工作流、节点交互、图工作流和 VSC 数值测试。数值测试与工作流测试使用 CMake 配置的 Python 解释器。

## 使用

启动后可新建项目或打开已有 `.fuse` 文件。通过 File 菜单保存项目，Edit 菜单执行撤销和重做。Project 面板管理场景对象，Node Editor 面板编辑计算图，Detail 面板查看或修改当前选择对象和节点的属性，Viewport 面板显示三维场景。

节点编辑器支持通过 `+ Node` 添加节点、拖动节点引脚创建连接，并运行计算节点或绘制结果节点。双击复合节点可进入子图，使用顶部的 Parent 返回上层图。`examples/mirror-window.fuse` 提供一个可打开的磁镜参数扫描示例。

项目文件使用 JSON 序列化并以 `.fuse` 为扩展名。应用内置文件浏览器用于打开和保存文件。

## 目录结构

```text
src/                 应用、模型、命令、持久化、渲染与 UI
src/VSC/             Python 计算工作进程和 C++ 通信封装
third_party/vsc/     内置的 VSC 计算模块
third_party/         Dear ImGui 及相关 UI 组件
examples/            示例项目
tests/               C++ 工作流与 Python 数值测试
shaders/             OpenGL 着色器
```

## 第三方许可

第三方组件的来源及许可信息见 `third_party/` 中的 `THIRD_PARTY_NOTICES.md` 文件。
