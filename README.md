# Jolt

> 用德语关键字编写的解释型编程语言。信号、事件、观察器、函数、循环和文本文件读写在同一个运行时里，解释器与原生浏览器全部由 C11 实现。

![Jolt 原生工作台](前端语言/文档/工作台截图.png)

## 目录

| 路径 | 内容 |
|---|---|
| [`后端语言/`](后端语言/README.md) | C11 解释器、终端工作台、HTTP 服务、示例说明与语法规则 |
| [`前端语言/`](前端语言/README.md) | Jolt 的专用原生浏览器 `Jolt.app`、图形界面源码与浏览器指南 |
| [`示例/`](示例/) | 四个 `.jlt` 示范程序与 `daten/zahlen.txt` |
| [`测试/`](测试/README.md) | 语言、终端、原生窗口、HTTP 与交互验收的 C 测试程序 |
| [`Makefile`](Makefile) | 从源码构建并运行测试 |

### 只有一门语言

Jolt 只有一门语言、一个解释器核心和一套语法。`前端语言/` 与 `后端语言/` 是本项目的组件边界，不是两套编程语言：

- **后端语言**：C 词法器、解析器、运行时、值系统、内建函数、终端工作台、HTTP API。解释器只提供 **C11 版**，没有 Python、Rust、JavaScript 等其它语言实现。
- **前端语言**：这门语言的专用原生浏览器（`Jolt Draht`）。它用 C 调用 AppKit、CoreGraphics、CoreText 创建窗口并绘制界面，没有 HTML/CSS/JavaScript、WebView 或网页资源。

两个目录共用后端语言目录里的同一个 C 解释器核心；浏览器不是另一个解释器，也没有复制核心源码。

## 快速开始

需要 macOS 11 或更新版本、Xcode Command Line Tools（`cc`、`make`）。在仓库根目录：

```bash
make                         # 构建解释器、终端启动器和原生浏览器
make test                    # 150 checks：CLI、管道、HTTP、离屏渲染等
make interaction-test        # 187 checks：额外运行真实 PTY、AppKit 事件、LaunchServices
make clean
```

构建使用 `-std=c11 -Wall -Wextra -Wpedantic -Werror`，必须零警告。

### 双击运行

| 入口 | 行为 |
|---|---|
| `前端语言/浏览器/Jolt.app` | 打开原生工作台窗口；在底部 `jolt>` 输入 `starte` 并回车即可运行当前示例。 |
| `后端语言/解释器/Jolt.command` | 用 Terminal 打开终端工作台。它是编译后的 Mach-O 可执行文件，不是 shell 脚本。 |

`Jolt.app` 与 `Jolt.command` 都保留了可执行权限。`Jolt.command` 在某些 macOS 设置下会先询问是否用 Terminal 打开，选择 Terminal 即可。

### 命令行

从仓库根目录：

```bash
后端语言/解释器/jolt ui                 # 终端工作台
后端语言/解释器/jolt ui --dump          # 输出一帧无色纯文本，默认 100×30
后端语言/解释器/jolt browser            # 打开原生窗口
后端语言/解释器/jolt render --out frame.ppm
后端语言/解释器/jolt run 示例/zaehler.jlt
后端语言/解释器/jolt eval 'sage 21 * 2'
后端语言/解释器/jolt serve              # HTTP 会话 API：127.0.0.1:8110
后端语言/解释器/jolt --help
```

不带子命令的 `jolt` 进入终端工作台。`run` / `eval` 的源码或运行时错误退出 1，参数用法错误退出 2。

## 语言示例

```jolt
Signal zähler = 0
Signal beschriftung = "leer"

bei start {
  sage "App gestartet"
  sende initialisierung
}

bei initialisierung {
  sage "Start-Ereignis"
}

bei erhöhen {
  zähler = zähler + 1
  beschriftung = "Zähler: " + zeichenkette(zähler)
  sage beschriftung
}

beobachte zähler {
  sage "beobachtet -> " + zeichenkette(zähler)
}

abschicken erhöhen
abschicken erhöhen
```

核心写法：

| 写法 | 含义 |
|---|---|
| `Signal name = ausdruck` | 声明全局可观察状态 |
| `sei name = ausdruck` | 声明当前块的局部变量 |
| `funktion name(a, b) { ... }` | 定义函数；`gib ausdruck` 返回 |
| `bei ereignis { ... }` | 注册事件处理器，可以同名多个 |
| `beobachte ausdruck { ... }` | 观察表达式读取的信号，重新执行表达式或观察器体 |
| `sende ereignis` / `abschicken ereignis` | 事件入 FIFO / 立即同步派发 |
| `wenn c { ... } sonst wenn d { ... } sonst { ... }` | 条件语句 |
| `wenn c dann a sonst b` | 条件表达式（必须有 `dann` 与 `sonst`） |
| `wiederhole N { ... }` / `solange c { ... }` | 计数循环 / 条件循环 |
| `stopp` / `gib ausdruck` | 跳出最近循环 / 从函数返回 |
| `sage ausdruck` | 输出一行 |
| `wahr` `falsch` `nichts` | 布尔与空值 |

内建函数：`zeichenkette`、`ganzzahl`、`länge`、`betrag`、`abrunden`、`wurzel`、`minimum`、`maximum`、`typ`、`lies`、`zeilen`。

从零开始学习请直接阅读 **[语法规则](后端语言/文档/语法规则.md)**；它包含词法、EBNF、优先级、类型、作用域、初始化顺序、观察器与事件调度算法、内建函数边界、限制以及常见错误自测。

## 文档导航

| 文档 | 用途 |
|---|---|
| [`后端语言/README.md`](后端语言/README.md) | 解释器、终端工作台、HTTP API、C 源文件与构建入口 |
| [`后端语言/文档/语法规则.md`](后端语言/文档/语法规则.md) | 可指导学习的完整语法与语义规则 |
| [`后端语言/文档/解释器架构.md`](后端语言/文档/解释器架构.md) | 模块分层、数据结构、求值/调度流程与构建依赖 |
| [`后端语言/文档/测试与验收.md`](后端语言/文档/测试与验收.md) | 150 项基础测试与 37 项交互验收内容 |
| [`前端语言/README.md`](前端语言/README.md) | `Jolt Draht` 的定位、外观与启动方式 |
| [`前端语言/文档/浏览器指南.md`](前端语言/文档/浏览器指南.md) | 浏览器操作、命令、输入规则、渲染与资源查找 |
| [`测试/README.md`](测试/README.md) | 各测试程序、运行方式和覆盖范围 |

## 四个示例

| 示例 | 讲解内容 |
|---|---|
| [`zaehler.jlt`](示例/zaehler.jlt) | 信号、`start`、事件队列、观察器与两次计数 |
| [`startkette.jlt`](示例/startkette.jlt) | `start → bereit` 的启动链与 `sende` |
| [`ampel.jlt`](示例/ampel.jlt) | `wenn / sonst wenn / sonst` 与事件切换状态 |
| [`funktionen.jlt`](示例/funktionen.jlt) | 递归函数、`solange`、局部变量、`lies` / `zeilen` |

四个示例也内嵌在解释器和工作台中，命令 `beispiel 1` 到 `beispiel 4` 可直接载入并执行。`funktionen.jlt` 读取 [`示例/daten/zahlen.txt`](示例/daten/zahlen.txt)。

## 实现边界

- 不借用宿主语言执行 Jolt：没有 Python/Node/Java/Rust 解释层、没有嵌入脚本引擎、没有网页运行时、没有 WebView、没有 HTML/CSS/JS 资源。
- 原生浏览器只使用 C 和 macOS 系统框架：通过 `<objc/runtime.h>` 的 C 接口使用 AppKit，用 CoreGraphics/CoreText 绘制窗口；没有 `.m` / `.mm`、Storyboard、XIB 或界面描述文件。
- 语言只有 C11 一个解释器实现。`后端语言/解释器/源代码/` 中的 C 文件就是唯一事实来源；`前端语言/浏览器/源代码/` 只放浏览器入口与绘制层。
- 只提供当前 macOS / arm64 的已构建可执行物。其他平台可移植核心 C 代码；原生窗口层依赖 macOS 系统框架。
- 仓库按顶层文件夹组织，每个目录（含其子目录）都少于 100 个文件。

实现细节、数据结构和每一步求值顺序见 [解释器架构](后端语言/文档/解释器架构.md)；交互验收和可复现命令见 [测试与验收](后端语言/文档/测试与验收.md)。

## 许可证

本项目采用 [MIT License](LICENSE)。
