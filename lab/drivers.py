"""Pluggable instrument driver interface and registry for ChemPilot.

Provides unified abstract interfaces for Auto-Titrator and UV-Vis Spectrophotometer
devices (aligned with PROJECT.md §5). Built-in physics simulators are registered as
default Test Drivers (`sim_titrator_v1`, `sim_uvvis_v1`), while real hardware
adapters can be registered via `register_titrator_driver` / `register_uvvis_driver`.
"""

from __future__ import annotations

from abc import ABC, abstractmethod
from dataclasses import dataclass


@dataclass(frozen=True)
class DriverInfo:
    id: str
    kind: str  # "titrator" | "uvvis"
    name: str
    vendor: str
    simulated: bool
    available: bool
    transport: str
    summary: str
    resolution: float = 0.001
    resolution_unit: str = "mL"
    sig_figs: int = 4

    def to_dict(self):
        return dict(
            id=self.id,
            kind=self.kind,
            name=self.name,
            vendor=self.vendor,
            simulated=self.simulated,
            available=self.available,
            transport=self.transport,
            summary=self.summary,
            resolution=self.resolution,
            resolutionUnit=self.resolution_unit,
            sigFigs=self.sig_figs,
        )


class InstrumentDriver(ABC):
    """Unified lifecycle & safety protocol shared by all ChemPilot instruments."""

    info: DriverInfo

    @abstractmethod
    def connect(self, address: str = "", **kwargs) -> dict: ...

    @abstractmethod
    def disconnect(self) -> dict: ...

    @abstractmethod
    def initialize(self) -> dict: ...

    @abstractmethod
    def get_status(self) -> dict: ...

    @abstractmethod
    def calibrate(self, standards: list[dict]) -> dict: ...

    @abstractmethod
    def execute(self, plan: dict) -> dict: ...

    def pause(self) -> dict:
        return {"ok": True, "state": "paused"}

    def resume(self) -> dict:
        return {"ok": True, "state": "running"}

    @abstractmethod
    def stop(self) -> dict: ...

    @abstractmethod
    def get_data(self) -> dict: ...


class TitratorDriver(InstrumentDriver):
    """Abstract interface for automated potentiometric / endpoint titrators."""

    @abstractmethod
    def rinse(self, cycles: int = 2) -> dict: ...

    @abstractmethod
    def dispense(self, volume_ml: float, rate_ml_min: float = 1.0) -> dict: ...

    @abstractmethod
    def titrate(self, config: dict) -> dict: ...


class UvVisDriver(InstrumentDriver):
    """Abstract interface for UV-Vis spectrophotometers."""

    @abstractmethod
    def set_wavelength(self, wavelength_nm: float) -> dict: ...

    @abstractmethod
    def read_absorbance(self, wavelength_nm: float) -> dict: ...

    @abstractmethod
    def scan(self, start_nm: float, end_nm: float, step_nm: float = 1.0) -> dict: ...


class SimulatedTitratorDriver(TitratorDriver):
    """Built-in test driver backed by ChemPilot's L2/L4 titration simulator."""

    info = DriverInfo(
        id="sim_titrator_v1",
        kind="titrator",
        name="内置测试驱动 · 虚拟自动电位滴定仪",
        vendor="ChemPilot Test Simulator",
        simulated=True,
        available=True,
        transport="in-process",
        summary="20 mL 虚拟滴定管（0.001 mL 最小增量，10 Hz 采样），用于离线开发、仿真验证与演示。",
        resolution=0.001,
        resolution_unit="mL",
        sig_figs=4,
    )

    def __init__(self):
        self._connected = False
        self._last_data = {}

    def connect(self, address: str = "", **kwargs) -> dict:
        self._connected = True
        return {"ok": True, "driver": self.info.id, "origin": "SIMULATED"}

    def disconnect(self) -> dict:
        self._connected = False
        return {"ok": True, "driver": self.info.id}

    def initialize(self) -> dict:
        return {"ok": True, "driver": self.info.id, "buretteMl": 20.0, "origin": "SIMULATED"}

    def get_status(self) -> dict:
        return {"ok": True, "connected": self._connected, "state": "ready", "origin": "SIMULATED"}

    def calibrate(self, standards: list[dict]) -> dict:
        return {"ok": True, "standards": len(standards), "slopePct": 99.8, "origin": "SIMULATED"}

    def rinse(self, cycles: int = 2) -> dict:
        return {"ok": True, "cycles": cycles, "origin": "SIMULATED"}

    def dispense(self, volume_ml: float, rate_ml_min: float = 1.0) -> dict:
        if volume_ml < 0 or volume_ml > 20.0:
            raise ValueError("单次加液量超出 0–20 mL 安全上限。")
        return {"ok": True, "dispensedMl": volume_ml, "rateMlMin": rate_ml_min, "origin": "SIMULATED"}

    def titrate(self, config: dict) -> dict:
        self._last_data = {"ok": True, "driver": self.info.id, "origin": "SIMULATED", "config": config}
        return self._last_data

    def execute(self, plan: dict) -> dict:
        return self.titrate(plan)

    def stop(self) -> dict:
        return {"ok": True, "state": "stopped", "idempotent": True}

    def get_data(self) -> dict:
        return dict(self._last_data)


class SimulatedUvVisDriver(UvVisDriver):
    """Built-in test driver backed by ChemPilot's UV-Vis optical simulator."""

    info = DriverInfo(
        id="sim_uvvis_v1",
        kind="uvvis",
        name="内置测试驱动 · 虚拟 UV-Vis 分光光度计",
        vendor="ChemPilot Test Simulator",
        simulated=True,
        available=True,
        transport="in-process",
        summary="190–1100 nm 虚拟双光束光度计（0.0001 Abs 分辨率，10 mm 光程），用于离线仿真与验证。",
        resolution=0.0001,
        resolution_unit="AU",
        sig_figs=3,
    )

    def __init__(self):
        self._connected = False
        self._wavelength = 510.0
        self._last_data = {}

    def connect(self, address: str = "", **kwargs) -> dict:
        self._connected = True
        return {"ok": True, "driver": self.info.id, "origin": "SIMULATED"}

    def disconnect(self) -> dict:
        self._connected = False
        return {"ok": True, "driver": self.info.id}

    def initialize(self) -> dict:
        return {"ok": True, "driver": self.info.id, "rangeNm": [190, 1100], "origin": "SIMULATED"}

    def get_status(self) -> dict:
        return {"ok": True, "connected": self._connected, "wavelengthNm": self._wavelength, "origin": "SIMULATED"}

    def calibrate(self, standards: list[dict]) -> dict:
        return {"ok": True, "standards": len(standards), "baselineZero": True, "origin": "SIMULATED"}

    def set_wavelength(self, wavelength_nm: float) -> dict:
        if not (190.0 <= wavelength_nm <= 1100.0):
            raise ValueError("波长超出 190–1100 nm 仪器范围。")
        self._wavelength = float(wavelength_nm)
        return {"ok": True, "wavelengthNm": self._wavelength, "origin": "SIMULATED"}

    def read_absorbance(self, wavelength_nm: float) -> dict:
        self.set_wavelength(wavelength_nm)
        return {"ok": True, "wavelengthNm": self._wavelength, "absorbance": 0.0, "origin": "SIMULATED"}

    def scan(self, start_nm: float, end_nm: float, step_nm: float = 1.0) -> dict:
        if start_nm < 190.0 or end_nm > 1100.0 or end_nm <= start_nm:
            raise ValueError("扫描波长范围无效（需在 190–1100 nm 内）。")
        self._last_data = {"ok": True, "startNm": start_nm, "endNm": end_nm, "stepNm": step_nm, "origin": "SIMULATED"}
        return self._last_data

    def execute(self, plan: dict) -> dict:
        return self.scan(plan.get("startNm", 350.0), plan.get("endNm", 750.0), plan.get("stepNm", 2.0))

    def stop(self) -> dict:
        return {"ok": True, "state": "stopped", "idempotent": True}

    def get_data(self) -> dict:
        return dict(self._last_data)


class HardwareStubTitrator(TitratorDriver):
    """Reference hardware adapter slot for RS-232 / USB / Ethernet auto-titrators."""

    info = DriverInfo(
        id="hw_titrator_serial",
        kind="titrator",
        name="真实滴定仪接口模板（RS-232 / SCPI · 待接入）",
        vendor="Metrohm / Mettler Toledo / 通用串口",
        simulated=False,
        available=False,
        transport="serial/tcp",
        summary="预留真机自动滴定仪驱动槽位，请参照 docs/drivers.md 接入厂商 SDK 或串口协议。",
    )

    def _missing(self):
        raise RuntimeError(
            "当前选择的是真实滴定仪接口模板（尚未绑定物理设备驱动）。"
            "请切回「内置测试驱动 · 虚拟自动电位滴定仪」，或按 docs/drivers.md 实现真机驱动。"
        )

    def connect(self, address: str = "", **kwargs) -> dict:
        return self._missing()

    def disconnect(self) -> dict:
        return {"ok": True}

    def initialize(self) -> dict:
        return self._missing()

    def get_status(self) -> dict:
        return {"ok": False, "connected": False, "reason": "hardware driver not implemented"}

    def calibrate(self, standards: list[dict]) -> dict:
        return self._missing()

    def rinse(self, cycles: int = 2) -> dict:
        return self._missing()

    def dispense(self, volume_ml: float, rate_ml_min: float = 1.0) -> dict:
        return self._missing()

    def titrate(self, config: dict) -> dict:
        return self._missing()

    def execute(self, plan: dict) -> dict:
        return self._missing()

    def stop(self) -> dict:
        return {"ok": True, "state": "stopped"}

    def get_data(self) -> dict:
        return {}


class HardwareStubUvVis(UvVisDriver):
    """Reference hardware adapter slot for USB / VISA / Ethernet UV-Vis instruments."""

    info = DriverInfo(
        id="hw_uvvis_visa",
        kind="uvvis",
        name="真实 UV-Vis 接口模板（USB / VISA · 待接入）",
        vendor="Shimadzu / Agilent / Ocean Insight",
        simulated=False,
        available=False,
        transport="usb/visa",
        summary="预留真机 UV-Vis 光度计驱动槽位，请参照 docs/drivers.md 接入厂商 SDK 或 PyVISA。",
    )

    def _missing(self):
        raise RuntimeError(
            "当前选择的是真实 UV-Vis 接口模板（尚未绑定物理设备驱动）。"
            "请切回「内置测试驱动 · 虚拟 UV-Vis 分光光度计」，或按 docs/drivers.md 实现真机驱动。"
        )

    def connect(self, address: str = "", **kwargs) -> dict:
        return self._missing()

    def disconnect(self) -> dict:
        return {"ok": True}

    def initialize(self) -> dict:
        return self._missing()

    def get_status(self) -> dict:
        return {"ok": False, "connected": False, "reason": "hardware driver not implemented"}

    def calibrate(self, standards: list[dict]) -> dict:
        return self._missing()

    def set_wavelength(self, wavelength_nm: float) -> dict:
        return self._missing()

    def read_absorbance(self, wavelength_nm: float) -> dict:
        return self._missing()

    def scan(self, start_nm: float, end_nm: float, step_nm: float = 1.0) -> dict:
        return self._missing()

    def execute(self, plan: dict) -> dict:
        return self._missing()

    def stop(self) -> dict:
        return {"ok": True, "state": "stopped"}

    def get_data(self) -> dict:
        return {}


_TITRATOR_REGISTRY: dict[str, type[TitratorDriver]] = {
    SimulatedTitratorDriver.info.id: SimulatedTitratorDriver,
    HardwareStubTitrator.info.id: HardwareStubTitrator,
}
_UVVIS_REGISTRY: dict[str, type[UvVisDriver]] = {
    SimulatedUvVisDriver.info.id: SimulatedUvVisDriver,
    HardwareStubUvVis.info.id: HardwareStubUvVis,
}


def register_titrator_driver(cls: type[TitratorDriver]) -> None:
    _TITRATOR_REGISTRY[cls.info.id] = cls


def register_uvvis_driver(cls: type[UvVisDriver]) -> None:
    _UVVIS_REGISTRY[cls.info.id] = cls


def list_drivers() -> dict:
    return {
        "titrator": [cls.info.to_dict() for cls in _TITRATOR_REGISTRY.values()],
        "uvvis": [cls.info.to_dict() for cls in _UVVIS_REGISTRY.values()],
        "defaults": {"titrator": SimulatedTitratorDriver.info.id, "uvvis": SimulatedUvVisDriver.info.id},
    }


def create_driver(kind: str, driver_id: str | None = None) -> InstrumentDriver:
    reg = _TITRATOR_REGISTRY if kind == "titrator" else _UVVIS_REGISTRY
    default_id = SimulatedTitratorDriver.info.id if kind == "titrator" else SimulatedUvVisDriver.info.id
    key = driver_id or default_id
    if key not in reg:
        raise ValueError(f"未知的 {kind} 驱动编号：{key}")
    return reg[key]()


def driver_metrology(kind: str, driver_id: str | None = None) -> dict:
    """Return instrument metrological resolution & effective significant figures from the active driver."""
    drv = create_driver(kind, driver_id)
    info = drv.info
    return {
        "driverId": info.id,
        "kind": info.kind,
        "resolution": info.resolution,
        "resolutionUnit": info.resolution_unit,
        "sigFigs": info.sig_figs,
    }
