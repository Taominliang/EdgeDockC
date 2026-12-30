
<h1 align="center">EdgeDockC</h1>

<p align="center">下载即可运行的 Windows 桌面侧边栏 —— 常用程序一键唤出，随手收起。</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows%2011-0078D4?logo=windows&logoColor=white" alt="Platform">
  <img src="https://img.shields.io/badge/Language-C-A8B9CC?logo=c&logoColor=white" alt="Language">
  <img src="https://img.shields.io/badge/Build-gcc%20MinGW--w64-orange" alt="Build">
  <img src="https://img.shields.io/badge/License-none-lightgrey" alt="License">
</p>

## 🚀 下载即用

下载仓库中的 `EdgeDockC.exe`（或 Release 附件），双击即可运行：**免安装、免配置、无需任何运行时依赖**。

首次启动会在屏幕边缘自动生成侧边栏面板，`config.json`、`dbg.log` 与 `icons` 图标缓存目录也会自动创建在 exe 同目录。想换机器或备份，直接拷走整个文件夹即可；卸载只需删除该文件夹。

> **提示**：本程序未做代码签名，首次运行若被 Windows SmartScreen 拦截，点击“更多信息 → 仍要运行”即可。

## ⚡ 快速上手

1. 双击 `EdgeDockC.exe`，面板出现在屏幕边缘。
2. 右键面板 → 添加应用，选择程序、快捷方式或桌面图标。
3. 右键 → **添加系统默认应用**，搜索或勾选后批量导入常见工具。
4. 右键 → **添加文件夹**，可添加常用文件夹。
5. 按住图标拖动即可换位，松手自动保存顺序。
6. 双击空白处收起面板，`Ctrl+Alt+D` 随时唤出。
7. 需要调外观与行为时打开设置页，改动即时生效。

## ✨ 特性

- **边缘常驻**：停靠屏幕任意一边，尺寸与透明度可调。
- **收纳入口**：常用程序、快捷方式、桌面图标、文件夹统一收进圆角面板，支持自定义图标。
- **分组管理**：新建分组后原地命名，应用分组归置。
- **四向拖动**：面板内上下左右拖动交换位置，松手即写回 `config.json`。
- **批量增删**：右键批量添加系统默认应用（搜索过滤、全选可见项、跳过同名）；删除模式二次确认，确认文案显示条目名。
- **设置即时生效**：Win11 风格自绘控件，滑块默认居中可向两侧调整，改动实时预览、保存才持久化。
- **外观可换**：auto / light / dark 主题，毛玻璃亚克力背景，取当前壁纸模糊生成。
- **随时唤起**：全局热键 `Ctrl+Alt+D`、托盘图标、开机自启（写入 `HKCU` 的 `Run` 项）。
- **便签即输**：点击便签条目直接输入内容。
- **绿色单文件**：单个 exe 运行，数据全部留在 exe 同目录。

## ⌨️ 交互速查

| 操作 | 效果 |
| --- | --- |
| 单击图标 | 启动对应应用 |
| 双击空白 | 收起面板 |
| 按住拖动 | 交换位置，拖动期间不会被自动收起打断 |

## 📁 数据文件

所有数据都存放在 exe 同目录，随文件夹一起迁移：

| 名称 | 说明 |
| --- | --- |
| `config.json` | 面板参数、条目与分组、排序等配置 |
| `dbg.log` | 运行日志 |
| `icons` 目录 | 自定义图标缓存 |

## 🛠️ 从源码构建（可选）

<details>
<summary>展开查看编译方式（MinGW-w64）</summary>

一键编译：

```
build.cmd
```

手动编译：

```
windres -I. res.rc -o build\res.o
gcc -O2 -Wall -municode -mwindows -DUNICODE -D_UNICODE main.c draw.c config.c bg.c editdlg.c settings.c build\res.o -o build\EdgeDockC.exe -lgdi32 -luser32 -lcomctl32 -lshlwapi -lole32 -luuid -lshell32 -lcomdlg32 -lmsimg32 -ladvapi32 -lwinmm -lpdh -liphlpapi -lgdiplus -lwindowscodecs -luxtheme -ldwmapi -static-libgcc
```

`build\res.o` 不随仓库提供，首次编译由 `build.cmd` 从 `res.rc` 自动生成；产物为 `build\EdgeDockC.exe`。源码为纯 C + Win32 API，静态链接后即为单个 exe。

</details>

## 📄 许可证

> 本仓库未附带任何开源许可证，保留所有权利；未经作者书面许可，不得复制、修改、分发或商用。
