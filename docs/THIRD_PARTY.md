# 运行时与第三方材料

ChemPilot 的自写代码使用随附的 MIT 许可证。下列依赖和材料保留各自的许可和署名。

- 本地 Windows 测试包动态加载未修改的 Qt 6.11.1 库和插件，包括 Qt Core、Gui、Widgets、Sql、Network 与 Svg。Qt 项目版权所有。程序目录中的动态库可以替换。随包保留 LGPL v3 与 GPL v3 文本。参见 [Qt 许可说明](https://doc.qt.io/qt-6/licensing.html)、[Qt 开源许可说明](https://www.qt.io/licensing/open-source-lgpl-obligations)和 [Qt 6.11.1 源码](https://download.qt.io/archive/qt/6.11/6.11.1/single/)。
- MinGW-w64 与 GCC 运行库见包中的 `licenses/mingw-w64`、`licenses/gcc`，包括 GCC Runtime Library Exception。此脚本针对 Qt 的 MinGW 工具链。
- [CPython 3.14.7 Windows 嵌入式发行包](https://www.python.org/downloads/release/python-3147/)的条款见 `python/LICENSE.txt`。该包只服务于本地模拟子进程。
- PDF 文字读取使用 [pypdf](https://pypi.org/project/pypdf/)。本地打包脚本复制已安装版本的 Python 源码，许可和版本见 `lab/vendor/pypdf-LICENSE.txt`、`lab/vendor/pypdf-version.txt`。
- 题录与 DOI 用于核验出处。论文、指南和资料原文的权利归原权利人。项目仓库不分发这些全文。
- Windows 字体由本机提供。未在源代码或体验包中复制系统字体。

本地包用于本机测试。发布二进制前请按实际工具链和插件清单复核每项许可、源码提供方式与第三方声明。
