"""Stable virtual instrument API; all inputs and outputs are plain records."""

from optics import fit, optics
from simulation import fault, noise_scale, prepare, stream
from titration import Endpoint, acid_ph, complexation, manual_titration, sensor, titrate

__all__ = [
    "fault",
    "stream",
    "noise_scale",
    "prepare",
    "acid_ph",
    "complexation",
    "sensor",
    "Endpoint",
    "titrate",
    "manual_titration",
    "fit",
    "optics",
]
