# ChemPilot 仪器驱动接入文档（自动滴定仪 & UV-Vis）

本文档说明 ChemPilot 0.8 预留的**可插拔仪器驱动接口**。当前内置的虚拟自动滴定仪与虚拟 UV-Vis 分光光度计均已作为**测试驱动（Test Driver）**注册到同一套驱动注册表中，并在桌面端提供下拉切换。

---

## 1. 内置驱动与注册表

驱动模块位于 [`lab/drivers.py`](../lab/drivers.py)，桌面端通过 `relay.py` 的 `list_drivers` 命令动态发现可用驱动，并在 **管理中心 → 模型与驱动设置** 以及 **预实验执行方式** 中供用户选择。

| 类别 | 驱动 ID | 名称 | 类型 | 状态 |
|---|---|---|---|---|
| 自动滴定仪 | `sim_titrator_v1` | 内置测试驱动 · 虚拟自动电位滴定仪 | `SIMULATED`（测试用） | 默认可用 |
| 自动滴定仪 | `hw_titrator_serial` | 真实滴定仪接口模板（RS-232 / SCPI） | 硬件槽位 | 待接入厂商协议 |
| UV-Vis | `sim_uvvis_v1` | 内置测试驱动 · 虚拟 UV-Vis 分光光度计 | `SIMULATED`（测试用） | 默认可用 |
| UV-Vis | `hw_uvvis_visa` | 真实 UV-Vis 接口模板（USB / VISA） | 硬件槽位 | 待接入厂商协议 |

---

## 2. 统一生命周期接口（`InstrumentDriver`）

所有真实仪器驱动与测试驱动必须实现以下统一方法（对应 `PROJECT.md` §5）：

| 方法 | 作用 | 安全与幂等要求 |
|---|---|---|
| `connect(address, **kwargs)` | 建立串口 / USB / VISA / TCP 连接 | 校验端口与设备 ID，不得在未初始化时自动加液 |
| `initialize()` | 复位滴定管或预热光源、自检 | 返回量程（如 `buretteMl` / `rangeNm`） |
| `get_status()` | 查询实时状态（温度、体积、波长、故障码） | 非阻塞、只读 |
| `calibrate(standards)` | 电极斜率校准或比色皿空白校零 | 记录原始校准系数与时间戳 |
| `execute(plan)` | 执行已由人工批准的结构化方法参数 | 严禁执行大模型生成的任意脚本文本 |
| `pause()` / `resume()` | 暂停或恢复运行 | 暂停时立即停泵/闭阀 |
| `stop()` | 急停 / 停止当前操作 | **必须幂等**；断线重连后严禁自动继续加液 |
| `get_data()` | 读取原始仪器数据 | 真实设备必须标注 `origin: "MEASURED"` |
| `disconnect()` | 安全释放硬件句柄 | 释放前确认阀门关闭 |

### 2.1 自动滴定仪专用扩展（`TitratorDriver`）
- `rinse(cycles=2)`：滴定管自动润洗与排气泡
- `dispense(volume_ml, rate_ml_min=1.0)`：定量加液（必须校验单次上限与废液安全边界）
- `titrate(config)`：按设定控制策略执行滴定，返回 `(time, volume_ml, potential_or_pH, temperature)` 轨迹

### 2.2 UV-Vis 专用扩展（`UvVisDriver`）
- `set_wavelength(wavelength_nm)`：设定测定波长（校验 `190–1100 nm` 合法范围）
- `read_absorbance(wavelength_nm)`：单波长吸光度采集
- `scan(start_nm, end_nm, step_nm=1.0)`：全谱扫描并返回波长-吸光度序列

---

## 3. 接入真实仪器驱动示例

以接入一台串口自动滴定仪（如 Metrohm / Mettler Toledo）为例，新建 `lab/my_titrator_driver.py` 并注册：

```python
from drivers import DriverInfo, TitratorDriver, register_titrator_driver

class MetrohmSerialTitrator(TitratorDriver):
    info = DriverInfo(
        id="metrohm_905_serial",
        kind="titrator",
        name="Metrohm 905 Titrando（COM3）",
        vendor="Metrohm",
        simulated=False,
        available=True,
        transport="serial",
        summary="RS-232 串口自动电位滴定仪真实驱动。",
    )

    def connect(self, address: str = "COM3", **kwargs) -> dict:
        # 使用 pyserial / 厂商 SDK 打开端口并握手
        return {"ok": True, "driver": self.info.id, "origin": "MEASURED"}

    def disconnect(self) -> dict: ...
    def initialize(self) -> dict: ...
    def get_status(self) -> dict: ...
    def calibrate(self, standards: list[dict]) -> dict: ...
    def rinse(self, cycles: int = 2) -> dict: ...
    def dispense(self, volume_ml: float, rate_ml_min: float = 1.0) -> dict: ...
    def titrate(self, config: dict) -> dict: ...
    def execute(self, plan: dict) -> dict: return self.titrate(plan)
    def stop(self) -> dict: return {"ok": True, "state": "stopped"}
    def get_data(self) -> dict: ...

register_titrator_driver(MetrohmSerialTitrator)
```

UV-Vis 真实驱动同理，继承 `UvVisDriver` 并调用 `register_uvvis_driver(...)` 即可。

---

## 4. 安全与数据溯源红线

1. **来源隔离**：测试驱动输出固定标记 `origin: "SIMULATED"`；真机驱动输出标记 `origin: "MEASURED"`，二者在数据库、图表和 PDF 报告中严格隔离。
2. **硬件急停**：软件 `stop()` 仅作为操作入口，真机部署时必须配合独立物理急停开关与体积/液位硬限位保护。
3. **人工审批门禁**：无论使用测试驱动还是真实驱动，均须经操作人在「SOP 与审批」页核对参数并人工勾选批准后方可执行。
