# VSC Web

VSC (Veloalpha System Code) · 多位形零维聚变系统设计平台的独立网页应用。前端是一个自包含的单页，后端是用 Python 标准库编写的 HTTP 服务，不需要 Velo-site 共享网关，也不依赖外部账号系统即可进行参数扫描与设计计算。

本仓库由 Velo-site 单体仓库的 `products/polyfusion-vsc` 拆出，保留原有的页面、API 与数据目录布局。

支持托卡马克、磁镜、场反位形（FRC）、偶极场、仿星器等多种位形的零维参数扫描与设计。

## 功能范围

- 五种位形的零维参数扫描与 PoPcon 图，热核聚变功率、轫致辐射、回旋辐射、杂质等模型。
- 交互式形状/几何预览、等离子体参数面板与扫描结果导出。
- G-EQDSK / VMEC `wout` 平衡文件导入（托卡马克、仿星器），按预设提供一键导入。
- 确定性工程分析报告与 Markdown 导出：只依赖本地计算，匿名可用。
- AI 助手：服务端配置 `VSC_AGENT_API_KEY` 后匿名可用（按 IP 限流）；未配置时接口返回 `missing_api_key`（HTTP 503）。
- 依赖账户数据库的功能（扫描历史、报告缓存、个人通知）在匿名独立部署中**不启用**：前端隐藏入口，接口分别返回 `history_disabled`、`report_cache_disabled` 或空通知列表。它们没有匿名共享桶，不会把不同访客的数据混在一起。
- 反馈按钮仍指向 Velo-site 的 `/hub/api/feedback`，独立部署下该接口不存在，属于已知限制。

## 目录结构

```text
vsc-web/
  app/                    server.py、index.html、Plotly 静态资源与平衡清单
  polyfusion/             计算核心（配置、几何、扫描、导入、报告）与测试
  scripts/                报告语料构建、账户管理等开发/运维脚本
  artifacts/              确定性报告参考语料（脚本与回归对照使用）
  deploy/run.sh           非 Docker 启动脚本
  Dockerfile
  docker-compose.yml
  requirements.txt
  requirements-test.txt
  .env.example            环境变量模板（不要提交填好的 .env）
  THIRD_PARTY_NOTICES.md
```

## Docker Compose（推荐）

```sh
docker compose up --build -d
docker compose logs -f vsc-web
curl -fsS http://127.0.0.1:8765/api/meta
```

打开 `http://127.0.0.1:8765/` 即为工作台。

容器以非 root 用户运行；导入的平衡文件位于命名卷 `vsc_data`（`/data/equilibria`）。容器不配置账号、历史、用量、报告缓存和积分库。需要改宿主端口时：`VSC_HOST_PORT=28876 docker compose up -d`。

构建使用 DaoCloud 加速的 `python:3.12-slim-bookworm`，apt 走华为云，pip 走阿里云 PyPI。

## 不使用 Docker

需要 Python 3.10 或更新版本。

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r requirements.txt
sh deploy/run.sh
```

入口为 `http://127.0.0.1:8765/`。运行时数据写入 `output/`（可用 `VSC_DATA_DIR` 覆盖）。

也可以直接运行 `python app/server.py`；不经过 `deploy/run.sh` 时，SQLite 路径与平衡目录使用 `.env` 或环境变量中的默认值。

## URL 布局

| 路径 | 内容 |
|---|---|
| `/` | 工作台页面（`index.html`） |
| `/api/meta` | 位形列表、是否要求登录、是否访客模式 |
| `/api/run`、`/api/scan` | 单点计算与二维扫描 |
| `/api/equilibrium/*` | 平衡文件清单与导入 |
| `/vendor/*` | Plotly 等前端静态资源 |
| `/assets/config-icons/*` | 位形图标 |

页面与 API 的路径区分由 `app/server.py` 直接处理；把它挂到反向代理的子路径时，需要同步改写前端的 API 前缀。

## 配置

通过环境变量或 `.env` 调整（模板见 `.env.example`），常用项：

| 变量 | 默认 | 说明 |
|---|---|---|
| `HOST` / `PORT` | `127.0.0.1` / `8765` | 监听地址与端口 |
| `REQUIRE_AUTH` | `1`（`deploy/run.sh` 与容器中为 `0`） | 设为 `0` 关闭登录门禁 |
| `GUEST_MODE` | `1` | 允许未登录调用计算接口 |
| `POLYFUSION_EQUILIBRIA_ROOT` | 外部 Velo-site-data 目录 | G-EQDSK / VMEC 平衡文件目录 |
| `POLYFUSION_LOCAL_AUTH_DB` | `~/.polyfusion/auth.sqlite3` | 本地账号库；容器不设置 |
| `POLYFUSION_HISTORY_DB` | `~/.polyfusion/history.sqlite3` | 计算历史；容器不设置 |
| `POLYFUSION_USAGE_DB` | `~/.polyfusion/usage.sqlite3` | 用量统计；容器不设置 |
| `POLYFUSION_REPORT_CACHE_DB` | `~/.polyfusion/report_cache.sqlite3` | 报告缓存；容器不设置 |
| `POLYFUSION_CREDITS_DB` | `~/.polyfusion/credits.sqlite3` | 积分库；容器不设置 |
| `POLYFUSION_TRUST_FORWARDED_FOR` | `0` | 仅在可信反向代理后设为 `1` |
| `CODEX_API_KEY` / `CODEX_BASE_URL` / `CODEX_MODEL` | 未设置 | AI 报告接口 |

平衡文件说明：仓库只包含 `app/equilibria/manifest.json` 清单，真实的 G-EQDSK / VMEC 文件体积较大且来自各装置公开发布，未纳入 Git。把文件放入 `POLYFUSION_EQUILIBRIA_ROOT` 对应目录后，清单中标记可用的预设即可一键导入；缺失时页面显示 `available: false` 并在导入时失败关闭，而不是伪造可运行状态。

## 测试

```sh
python -m pip install -r requirements-test.txt
python -m pytest -q polyfusion/tests
```

部分基准测试依赖外部平衡数据，目录不存在时会自动跳过；个别前端一致性测试需要本机安装 `node`。

## 来源与许可

- 应用代码与前端来自 Velo-site `products/polyfusion-vsc`。
- 页面内嵌的 Plotly.js 2.32.0（MIT，版权归 Plotly, Inc.）见 `app/vendor/` 与 `LICENSES/plotly-MIT.txt`。
- 主要贡献人 / Lead contributor: 王泽坤 / Zekun Wang
- 辅助 / Supporting contributor: 张峰 / Feng Zhang
- 指导 / Advisor: 谢华生 / Huasheng Xie
- 本仓库的项目级许可证尚未确定；第三方组件的许可与归属见 `THIRD_PARTY_NOTICES.md`。
