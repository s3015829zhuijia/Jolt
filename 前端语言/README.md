# 前端语言 — Jolt Draht 专用浏览器

这里是 Jolt 的原生图形浏览器 **Jolt Draht**：Jolt 程序的专用工作台，不是通用网页浏览器，也不是另一门编程语言。它和 [`../后端语言/`](../后端语言/README.md) 的解释器使用同一套语法、运行时、示例与命令模型。

## 直接运行

双击或通过命令打开：

```bash
open 前端语言/浏览器/Jolt.app
```

应用是标准的 macOS `.app` 包：`Jolt.app/Contents/MacOS/Jolt` 是编译后的 arm64 可执行文件，`Info.plist` 是应用元数据。窗口标题为 `Jolt — jolt://draht`，缺省内容区 1040×700，可缩放，最小内容区 880×600，支持 Retina 屏幕。

打开后已经载入示例 1 的源码。在底部 `jolt>` 输入：

```text
starte
```

按 Enter 即可运行；窗口会刷新输出、信号值和事件节点。常用命令：

| 命令 | 作用 |
|---|---|
| `starte` | 从头执行当前源码 |
| `beispiel 1` … `beispiel 4`（也接受 `beispiel:3`） | 载入并执行示例 |
| `leeren` | 清空输出 |
| `hilfe` | 打开/关闭语法帮助浮层 |
| `bearbeiten` | 进入源码编辑；Esc 提交并返回 |
| `ende` | 退出应用（Ctrl-Q 或 Cmd-Q 也可） |

完整键盘规则、界面说明与限制见 [浏览器指南](文档/浏览器指南.md)。

## 目录

```text
前端语言/
├── README.md
├── 文档/
│   ├── 浏览器指南.md
│   └── 工作台截图.png
└── 浏览器/
    ├── Jolt.app/
    │   ├── Contents/Info.plist
    │   ├── Contents/MacOS/Jolt
    │   └── Contents/Resources/示例/daten/zahlen.txt
    └── 源代码/
        ├── gui.c      窗口、事件、CoreGraphics/CoreText 绘制
        ├── gui.h
        ├── gui_main.c Jolt.app 入口
        └── Info.plist  包元数据的源文件
```

[`浏览器/源代码/`](浏览器/源代码/) 不含解释器核心：词法、语法、运行时、Workbench 与示例仍在后端语言目录。根目录 `Makefile` 将它们一起编译到 `.app` 中。

![Jolt Draht 工作台](文档/工作台截图.png)

## 界面与交互

界面从上到下分为：

1. **顶栏**：`JOLT` 标记、`DRAHT · reaktive Ereignissprache` 说明、`jolt://draht` 地址和状态灯。
2. **工具与命令条**：`starte`、`beispiel 1`、`leeren`、`hilfe`、`bearbeiten`、`ende` 仅作为可用命令的提示，没有鼠标点击热区。
3. **左列**：示例 1–4 列表（当前示例高亮）和 `SPRACHE` 语法卡片。
4. **中列**：带行号的源码面板，以及 `EREIGNIS-AUSGABE` 输出面板。
5. **右列**：`SIGNALBEREICH`、`EREIGNISKNOTEN`、`BAUSTEINE`。
6. **底部**：`jolt>` 输入（或编辑模式下的 `bearbeiten>`）和状态行。

`hilfe` 在内容区中央显示双栏帮助浮层，Esc 关闭；`bearbeiten` 将源码载入编辑状态，Enter 换行，Tab 插入两个空格，Backspace 删除最后一个 Unicode 码点，Esc 提交并返回；再次 `starte` 即可运行修改后的源码。

界面不提供鼠标导航、方向键光标、选区、撤销、滚动条或输入法组合编辑；它是键盘命令行式工作台。源码在普通视图只显示开头若干行，编辑视图显示末尾若干行，长输出只显示末尾若干行；需要完整查看时请用 `render` 生成的图像或终端 `bearbeiten` 重新输入。

## 图形层如何工作

`gui.c` 用 C 写全部绘制：

- 用 CGBitmapContext 创建 RGBA 帧缓冲；`paint_gui()` 在其中画圆角面板、分隔线、卡片和文字；
- 用 CoreText 的 `CTLineCreateWithAttributedString` / `CTLineDraw` 绘制 Helvetica Neue 与 Menlo 文本，包含德文变音字母回退；
- `native_draw_rect()` 把同一帧缓冲转成 `CGImage` 显示到 `NSView`；Retina 屏按 `backingScaleFactor` 以 2× 像素渲染；
- 用 `<objc/runtime.h>` / `<objc/message.h>` 的 C 接口创建 `NSApplication`、`NSWindow`、`NSView` 子类和 delegate，不写 `.m`/`.mm`、不使用 XIB/Storyboard/WebView；
- `native_key_down()` 把键码、修饰键和字符交给 `gui_handle_key_event()`；`render --keys` 和测试也调用同一个函数；
- `render` 离屏导出 P6 PPM，不创建窗口；窗口 `drawRect:` 与离屏导出共用 `paint_gui()`。

应用包不复制一份解释器；`gui_main.c` / `gui.c` 链接 `后端语言/解释器/源代码/` 中的全部核心文件。`Info.plist` 源文件在 [`浏览器/源代码/Info.plist`](浏览器/源代码/Info.plist)，由根 `Makefile` 复制进包。

## 构建

在仓库根目录：

```bash
make all     # 生成 前端语言/浏览器/Jolt.app
make test    # 150 项基础测试（含 GUI 键盘路由与离屏渲染）
make interaction-test  # 含 AppKit 事件队列与 LaunchServices 窗口验收
```

构建需 macOS 11+ 和 Xcode Command Line Tools。当前发布产物只包含 macOS / arm64 架构；重新构建需在目标架构上执行。

## 边界

- 只有一个 Jolt 语言解释器核心（C11）；这里没有第二门“前端语言”或另一套语法。前后端的区分只是组件边界：解释器/运行时/终端属于后端语言，原生浏览器界面属于前端语言。
- 没有 HTML、CSS、JavaScript、WebView、网页资源、`.m`/`.mm` 文件或外部进程；窗口内容全部由 C 绘制。
- 没有可点击的按钮或鼠标交互；键盘事件与输入回退见 [浏览器指南](文档/浏览器指南.md)。

测试与验收详情见 [测试与验收](../后端语言/文档/测试与验收.md)。
