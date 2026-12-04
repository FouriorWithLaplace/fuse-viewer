# Third-party notices

本仓库自身尚未选择项目级许可证；下列归属与许可适用于各自的第三方材料。Python 依赖通过包管理器安装，本仓库不复制其源码（Plotly.js 除外，见下）。

## Plotly.js

- 文件：`app/vendor/plotly-2.32.0.min.js`
- 版本：2.32.0
- 版权：Copyright 2012-2024, Plotly, Inc.
- 许可：MIT，全文见 `LICENSES/plotly-MIT.txt`。
- 说明：该发行文件打包了多个第三方前端库（如 d3、mapbox-gl 等），其许可清单在上游发行版的 `plotly.min.js.LICENSE.txt` 中随包提供；再分发时应一并保留。

## Python 运行时依赖

- NumPy（BSD-3-Clause）
- netCDF4（MIT）
- h5py（BSD-3-Clause）
- PyJWT（MIT）

以上软件包各自携带许可证；本仓库只声明依赖，不复制源码。

## 测试依赖

- pytest（MIT）
- Matplotlib（PSF-based，Matplotlib License）

## 平衡数据

真实的 G-EQDSK / VMEC `wout` 文件来自各装置的公开发布，不包含在本仓库中，其使用条件以原始发布方为准。
