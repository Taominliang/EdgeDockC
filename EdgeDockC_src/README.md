# EdgeDockC 源码包

EdgeDock 桌面侧边栏工具的纯 C（Win32 API）实现，t58 版本，与生产 exe `E:\EdgeDock\EdgeDockC.exe` 对应。

## 文件结构

| 文件 | 说明 |
| --- | --- |
| `main.c` | 主程序：窗口创建、消息循环、图标面板、拖动排序、自动收起、托盘/热区逻辑 |
| `draw.c` | 绘制：圆角面板、图标绘制、悬停高亮、分组框 |
| `config.c` | 配置读写：`config.json` 加载与保存 |
| `settings.c` | 设置窗口：外观参数、行为开关、图标管理等 |
| `bg.c` | 背景处理：壁纸抓取与模糊/毛玻璃背景 |
| `editdlg.c` | 编辑框对话框（重命名、路径输入） |
| `edock.h` | 全局头文件：数据结构、函数声明、宏定义 |
| `res.rc` | 资源脚本：`1 ICON "EdgeDockC.ico"` |
| `EdgeDockC.ico` | 多尺寸图标，含 16/20/24/32/40/48/64/128/256 共 9 帧 |
| `build\res.o` | 预编译资源目标文件，免 windres 直接编译 |
| `build.cmd` | 一键编译脚本 |

## 编译方法

方式一（推荐）：双击 `build.cmd`，或在本目录执行：

```
build.cmd
```

方式二：手动执行，环境为 MinGW-w64（本机 `D:\c-huanjing\mingw64\bin\gcc.exe`）：

```
windres -I. res.rc -o build\res.o

gcc -O2 -Wall -municode -mwindows -DUNICODE -D_UNICODE ^
  main.c draw.c config.c bg.c editdlg.c settings.c build\res.o ^
  -o build\EdgeDockC.exe ^
  -lgdi32 -luser32 -lcomctl32 -lshlwapi -lole32 -luuid -lshell32 ^
  -lcomdlg32 -lmsimg32 -ladvapi32 -lwinmm -lpdh -liphlpapi ^
  -lgdiplus -lwindowscodecs -luxtheme -ldwmapi -static-libgcc
```

产物为 `build\EdgeDockC.exe`。

## 说明

- 源码为 UTF-8 编码，含中文字符串字面量，编辑时请勿用会改动编码的工具（如 PowerShell 默认重定向）覆盖原文件。
- 图标在 `main.c` 中通过 `LoadIconW(hInst, MAKEINTRESOURCEW(1))` 加载，失败回退系统默认图标；`res.o` 必须与 `res.rc`／`EdgeDockC.ico` 保持一致，否则图标丢失。
- 运行时配置为 exe 同目录的 `config.json`，与本源码包无关，可独立覆盖升级。
