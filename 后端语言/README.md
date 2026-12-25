# 后端语言 — Jolt C 解释器

这里是 Jolt 的语言实现与命令行后端：词法分析、解析、AST、值系统、响应式运行时、内建函数、终端工作台、HTTP 服务，以及唯一的 C11 解释器源码。浏览器前端在 [`../前端语言/`](../前端语言/README.md)，它使用这里的同一套运行时。

## 可执行程序

| 路径 | 用途 |
|---|---|
| [`jolt`](解释器/jolt) | 解释器主程序。无参数或 `ui` 进入终端工作台；也提供 `run`、`eval`、`render`、`browser`、`serve` |
| [`Jolt.command`](解释器/Jolt.command) | 与 `jolt` 相同的可执行体，带 macOS Terminal 可双击的 `.command` 扩展名；不是脚本 |

两者都是当前 macOS arm64 上的 Mach-O 可执行文件，带执行权限。发布其它架构时请根据 [`源代码/`](解释器/源代码/) 重新编译。

## 命令行用法

以下命令都从**仓库根目录**执行：

```bash
后端语言/解释器/jolt                       # 终端工作台
后端语言/解释器/jolt ui                    # 同上
后端语言/解释器/jolt ui --dump             # 无色纯文本帧，默认 100×30
后端语言/解释器/jolt ui --dump --width 80 --height 24
后端语言/解释器/jolt browser               # 打开原生窗口
后端语言/解释器/jolt browser --example 3   # 以示例 3 启动原生窗口
后端语言/解释器/jolt render --out frame.ppm
后端语言/解释器/jolt render --out after.ppm --width 900 --height 620 --keys 'starte\n'
后端语言/解释器/jolt run 示例/zaehler.jlt
后端语言/解释器/jolt eval 'Signal n = 2
sage n * 21'
后端语言/解释器/jolt serve                 # HTTP API：http://127.0.0.1:8110/
后端语言/解释器/jolt --help
```

`run` / `eval` 成功返回 0，源码或运行时错误返回 1，用法错误返回 2。

### `ui`、`--dump`

- `ui` 用固定字符网格绘制顶栏、源码/帮助、输出、信号、事件、示例、命令条与状态行。没有 ANSI 重绘时使用 `--dump`。
- `--dump` 输出每行宽度等于 `--width`、总行数为 `--height` 的纯文本帧，不含 ESC 序列。两个参数接受 1–1000 的整数，缺省 100×30。
- 交互状态支持：`starte`、`beispiel 1`…`beispiel 4`（或 `beispiel:3`）、`leeren`、`hilfe`、`bearbeiten`、`ende`。
- `bearbeiten` 逐行读入新源码，以 `:ende` 结束，整段替换当前源码；随后用 `starte` 执行。
- 无 TTY 时按行读取 stdin，适合管道自动化；有 TTY 时每轮清屏重绘并显示输入提示，但仍是行输入模式，不改变终端 raw mode。

### `render`

窗口的 `drawRect:`、`--keys` 回放与 `render` 共用同一套 `GuiSession` 键盘路由和绘制函数。选项：

| 选项 | 作用 |
|---|---|
| `--out PATH` | 必填；写入 P6 PPM 帧 |
| `--width N` / `--height N` | 64–4096，缺省 1040×700 |
| `--example N` | 启动时载入并执行示例 1–4 |
| `--keys TEXT` | 在绘制前回放输入；支持 `\n` `\t` `\b` `\e` `\\` `\uXXXX` `\u{...}` |

缺少 `--out`、未知选项或越界数字返回 2。示例：

```bash
后端语言/解释器/jolt render --out frame.ppm --width 900 --height 620
后端语言/解释器/jolt render --out after.ppm --keys 'starte\n'
```

### 浏览器命令

`jolt browser` 或 `Jolt.app` 打开 1040×700 的可缩放原生窗口（最小内容区 880×600），标题为 `Jolt — jolt://draht`。`Jolt.app` 在 [`前端语言/浏览器/`](../前端语言/浏览器/)；`jolt browser` 复用同一份 GUI 绘制源文件。窗口内容与快捷键见 [浏览器指南](../前端语言/文档/浏览器指南.md)。

## 终端命令

| 命令 | 作用 |
|---|---|
| `starte` | 重新执行当前源码，刷新输出、信号与事件 |
| `beispiel 1` … `beispiel 4`（也接受 `beispiel:3`） | 载入并执行对应示例 |
| `leeren` | 清空输出 |
| `hilfe` | 切换语法帮助；再次 `hilfe` 或 `starte` 返回程序视图 |
| `bearbeiten` | 进入逐行源码编辑，以 `:ende` 结束 |
| `ende` | 退出 |

初始载入示例 1 的源码，但不会自动执行；输入 `starte` 才会运行。默认真实 TTY 高度为 30 行时，15 行帮助能完整显示。源码面板显示开头若干行，超出时在末行提示剩余行数。

## HTTP 会话 API

`jolt serve` 在 `127.0.0.1:8110` 监听，单线程、单会话、只绑定回环地址。只用 C 的 POSIX socket 实现；没有认证、TLS、并发会话或持久连接。仅支持 `Content-Length` 请求体（上限约 16 MiB）。

| 方法与路径 | 说明 |
|---|---|
| `GET /` | 纯文本提示，不是网页 |
| `GET /api/health` | `ok` |
| `GET /api/ui` | 终端界面的纯文本摘要 |
| `POST /api/run` | 请求体是源码；新建会话并返回完整输出。失败时清空会话并返回错误文本 |
| `POST /api/event` | 请求体是事件名（去除首尾空白）；派发到当前会话，只返回本次新增输出。无会话返回 400 `no active session` |
| `GET /api/state` | `{"ready":...,"events":[...],"signals":{...}}`；无会话 `ready:false` |
| `POST /api/reset` | 清空会话并返回 `ok` |

`POST /api/run` 成功/失败响应带有 `X-Lang-Status: ok` / `error`；`POST /api/event` 的运行错误也返回错误文本和 `X-Lang-Status: error`，会话保留。

```bash
后端语言/解释器/jolt serve &
curl -s -X POST --data-binary @示例/zaehler.jlt http://127.0.0.1:8110/api/run | tail -2
curl -s -X POST --data 'erhöhen' http://127.0.0.1:8110/api/event | tail -2
curl -s http://127.0.0.1:8110/api/state
curl -s -X POST http://127.0.0.1:8110/api/reset
```

信号名与事件名允许德语变音字符。JSON 的键和值由 `value_json()` 转义；非有限数字写成 `null`；信号按声明顺序输出，事件名按处理器首次出现顺序去重。

## C 源码

全部后端源码在 [`解释器/源代码/`](解释器/源代码/)。构建配置在根目录 [`Makefile`](../Makefile)。

| 文件 | 职责 |
|---|---|
| `main.c` | 命令行入口、`run`/`eval`、一级命令分发 |
| `parser.c` + `syntax.h` | UTF-8 词法器、递归下降解析器与 Pratt 表达式解析、AST 所有权 |
| `runtime.c` | 求值器、环境作用域、信号、观察器、事件 FIFO、内建函数、错误 |
| `value.c` + `jolt.h` | 值类型、显示格式、JSON、结果对象 |
| `examples.c` / `examples.h` | 内嵌四个示例、命令帮助文本 |
| `workbench.c` / `workbench.h` | 交互会话的命令、源码、输出与状态 |
| `tui.c` / `tui.h` | 字符网格、布局、ANSI 绘制、终端输入循环 |
| `http.c` / `http.h` | HTTP/1.1 单会话服务 |
| `util.c` / `util.h` | Buf、UTF-8、文件读取与回退路径 |
| [`gui.c`](../前端语言/浏览器/源代码/gui.c)（前端） | 原生窗口与图形绘制层，放在 [`前端语言/浏览器/源代码/`](../前端语言/浏览器/源代码/) |

编译依赖：后端核心只需要 C11 和 libm；链接进 `jolt` / `Jolt.app` 时还要 macOS 的 AppKit、CoreGraphics、CoreText、Foundation 以及 Objective-C 运行时的 C 接口。构建命令：

```bash
make all        # 后端编译器、command 启动器、前端 Jolt.app
make test       # 150 项基础检查
make interaction-test  # 187 项（需普通终端可用的 PTY）
make clean
```

## 文档

- [语法规则](文档/语法规则.md)：词法、EBNF、优先级、类型、作用域、初始化顺序、响应式算法、内建函数、上限与学习要点。
- [解释器架构](文档/解释器架构.md)：模块、核心数据结构、求值与事件流程。
- [测试与验收](文档/测试与验收.md)：187 项检查的范围、结果和边界。
- [浏览器指南](../前端语言/文档/浏览器指南.md)：原生窗口、键盘与离线渲染。

## 已知边界

- 语言没有模块、导入、类型声明、类、异常、函数一等值、闭包、协程或可变列表/记录。完整语言边界见语法规则 §4–§5。
- 终端工作台固定字符网格，没有鼠标、滚动条、光标移动、撤销或选区；命令是整行输入。编辑模式会整段替换源码。
- HTTP 服务是阻塞单线程实现，不支持 chunked、Keep-Alive、`Expect: 100-continue`、鉴权或 TLS。
- `lies()` 一次读入整份 UTF-8 文本，不含 NUL；只读，没有写文件、流或二进制 IO。
- 提供的是 macOS 构建产物。核心 C 代码可移植；`tui.c` 使用 POSIX 终端接口，`http.c` 使用 POSIX socket，原生窗口仅面向 macOS。
