# ChemPilot · Analytical Workbench

面向分析化学方法开发的本地桌面研究项目，使用 C++17 和 Qt 6 Widgets。主分支处于开发期。

## 构建

需要 Qt 6.4 或更高版本、支持 C++17 的编译器和 CMake 3.21 或更高版本。在 Qt 开发终端执行以下命令。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

如果 CMake 没有自动发现 Qt，可将 `-DCMAKE_PREFIX_PATH=你的Qt套件目录` 加入配置命令。在 Windows 上使用与 Qt 套件匹配的 MinGW 或 MSVC 工具链，并将该套件的 bin 目录加入 PATH。

## 范围

图像工具支持拖框取色、空白校正、RGB 权重、回归和复测分流。两种理想模型分别生成强酸强碱滴定曲线与单峰吸收谱。可导出 CSV、PDF 草稿。模拟参数是研究假设，不能据此出具真实检测结论。

自写代码采用 [MIT 许可证](LICENSE)。Qt、其他依赖和引文材料遵循各自许可。
