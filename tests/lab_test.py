"""Numerical, data lineage and fault checks for the synthetic laboratory."""

import inspect
import json
import math
import sys
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE / "lab"))
from benchmark import benchmark, select_policy, upper
from instruments import Endpoint, acid_ph, complexation, fit, manual_titration, prepare
from intake import document, interpret
from measurement import campaign, run, summarize
from protocol import BRANCHES, CA, CACO3, MG, checked, kit, plan
from relay import dispatch
from review import PROBES, diagnose, gain, graph, impact, propose


class Chemistry(unittest.TestCase):
    def test_strong_acid_electroneutrality(self):
        for base in (0, 1, 7.99999, 8, 8.00001, 10, 20):
            ph = acid_ph(40, 20, 100, base)
            h = 10**-ph
            self.assertAlmostEqual(h - 1e-14 / h, (800 - 100 * base) / (20 + base) / 1000, places=13)
        self.assertAlmostEqual(acid_ph(40, 20, 100, 8), 7, places=11)

    def test_multimetal_conservation(self):
        for y in (0, 1e-9, 0.001, 0.0015, 0.002, 0.01, 0.02):
            ca, mg, free, res = complexation(0.001, 0.0005, y)
            self.assertAlmostEqual(y, free + 0.001 - ca + 0.0005 - mg, places=12)
            self.assertLess(abs(res), 1e-12)
            self.assertGreaterEqual(min(ca, mg, free), 0.0)

    def test_single_metal_against_quadratic(self):
        k = 1.5e10
        for m, y in ((0.001, 0.0001), (0.001, 0.001), (0.001, 0.003)):
            ca, mg, _, _ = complexation(m, 0, y)
            b = 1 + k * (y - m)
            self.assertAlmostEqual(ca, (-b + math.sqrt(b * b + 4 * k * m)) / (2 * k), places=12)
            self.assertEqual(mg, 0)

    def test_endpoint_uses_measured_data(self):
        self.assertEqual(list(inspect.signature(Endpoint.update).parameters), ["self", "v", "signal"])
        e = Endpoint(checked({}), "acid")
        for v, ph in [(0, 2), (8.1, 6), (8.12, 8)]:
            e.update(v, ph)
        self.assertAlmostEqual(e.crossing, 8.11)
        self.assertLess(e.update(8.15, 9), 0.001)

    def test_calibration(self):
        a, b, r, res = fit([(0, 0.01), (1, 0.31), (2, 0.61), (4, 1.21)])
        self.assertAlmostEqual(a, 0.3)
        self.assertAlmostEqual(b, 0.01)
        self.assertAlmostEqual(r, 1)
        self.assertRaises(ValueError, fit, [(1, 1), (2, 1)])

    def test_working_solutions(self):
        for profile in BRANCHES:
            c = checked(dict(profile=profile))
            for row in kit(c)[0]:
                self.assertAlmostEqual(
                    row["transfer"] * row["strength"], row["target"] * row["final"], places=5
                )
            self.assertTrue(plan(c)["ok"])
            self.assertFalse(plan(c | dict(sampleMl=1))["ok"])

    def test_range_guards(self):
        self.assertFalse(plan(checked(dict(profile="iron", fe=100)))["ok"])
        self.assertTrue(plan(checked(dict(profile="iron", fe=100, dilution=2)))["ok"])
        self.assertFalse(plan(checked(dict(profile="acid", acid=95)))["ok"])
        self.assertRaises(ValueError, checked, {"n": 1.2})
        self.assertRaises(ValueError, checked, {"seed": float("nan")})

    def test_actual_values_drive_calculation(self):
        c = checked(dict(profile="acid", titMode="manual", prepMode="manual"))
        data = kit(c)[0][0]
        manual = {"naoh": dict(transfer=data["transfer"], final=data["final"], standard=100.5)}
        p = prepare(c, "pre", manual)
        readings = {
            f"acid_{k}": dict(start=0.1, end=v + 0.11, blank=0.01)
            for k, v in zip(("sample", "reference", "spike"), (10, 8, 12), strict=True)
        }
        r = run(c, "pre", 0, p, readings)
        self.assertAlmostEqual(r["observations"][0]["value"], 40.2, places=6)
        self.assertEqual(r["origin"], "MIXED_UNVERIFIED")
        self.assertEqual(r["traces"], [])
        manual["naoh"]["standard"] = 120.0
        self.assertFalse(prepare(c, "pre", manual)["ok"])

    def test_invalid_entries(self):
        c = checked(dict(profile="acid", titMode="manual"))
        self.assertRaises(ValueError, manual_titration, {}, "acid_sample")
        self.assertRaises(ValueError, manual_titration, {"x": dict(start=1, end=0.5, blank=0.1)}, "x")
        self.assertRaises(ValueError, run, c, "pre", 0, prepare(c, "pre"))
        self.assertRaises(ValueError, prepare, c, "pre", {})
        self.assertRaises(ValueError, dispatch, {"command": "prepare", "config": {"prepMode": "manual"}})
        self.assertRaises(ValueError, dispatch, {"command": "execute_shell"})

    def test_catalog_templates(self):
        for profile in BRANCHES:
            c = checked(dict(profile=profile))
            p = prepare(c, "pre")
            for phase in ("forecast", "pre", "verify"):
                s = campaign(c, phase, p)
                self.assertTrue(s["summary"]["ok"], (profile, phase, s["summary"]["failures"]))
            r = run(c, "batch", 0, p)
            self.assertEqual(r, run(c, "batch", 0, p))
            self.assertNotEqual(r["observations"], run(c, "batch", 1, p)["observations"])
            json.dumps(r, allow_nan=False)

    def test_four_modes(self):
        for prep in ("manual", "auto"):
            for tit in ("manual", "auto"):
                c = checked(dict(profile="acid", prepMode=prep, titMode=tit))
                data = kit(c)[0][0]
                m = {"naoh": dict(transfer=data["transfer"], final=data["final"], standard=100.0)}
                p = dispatch(dict(command="prepare", config=c, manual=m if prep == "manual" else None))
                inputs = {
                    f"acid_{x}": dict(start=0.0, end=v, blank=0.0)
                    for x, v in zip(("sample", "reference", "spike"), (10, 8, 12), strict=True)
                }
                r = dispatch(
                    dict(
                        command="batch",
                        config=c,
                        prep=p,
                        index=0,
                        manual=inputs if tit == "manual" else None,
                    )
                )
                self.assertTrue(r["ok"])
                self.assertEqual(bool(r["traces"]), tit == "auto")
                self.assertEqual(r["origin"] == "SIMULATED", prep == tit == "auto")

    def test_paired_difference(self):
        c = checked({})
        p = prepare(c, "pre")
        runs = [run(c, "batch", i, p) for i in range(5)]
        s = summarize(c, runs)
        a, b, d = [next(o for o in s["stats"] if o["id"] == i) for i in ("total", "ca", "mg")]
        var = (a["sd"] / CACO3) ** 2 + (b["sd"] / CA) ** 2 - 2 * s["covariance"]
        self.assertAlmostEqual(var, (d["sd"] / MG) ** 2, places=14)
        self.assertRaises(ValueError, summarize, c, [runs[0], runs[0]])
        self.assertIsNone(summarize(c, runs[:1])["stats"][0]["sd"])


class Decisions(unittest.TestCase):
    def test_graph(self):
        g = graph(checked({}))
        self.assertIn("镁（差量）", impact(g, "EDTA"))
        self.assertNotIn("Fe(III)", impact(g, "EDTA"))
        self.assertIn("报告", impact(g, "UV-Vis"))

    def test_faults(self):
        for code in ("stock", "matrix", "lag", "drift", "interferent"):
            c = checked(dict(fault=code))
            pilot = campaign(c, "pre", prepare(c, "pre"))
            self.assertFalse(pilot["summary"]["ok"], code)
            d = diagnose(c, pilot["runs"])
            self.assertEqual(d["action"], code)
            self.assertGreater(d["cost"], 0)
            fixed = c | dict(actions=[d["action"]], seed=c["seed"] + 1)
            for stage in ("pre", "verify"):
                self.assertTrue(campaign(fixed, stage, prepare(fixed, "pre"))["summary"]["ok"])

    def test_unmodeled_failure_and_defer(self):
        c = checked(dict(fault="unknown"))
        p = prepare(c, "pre")
        self.assertTrue(campaign(c, "pre", p)["summary"]["ok"])
        v = campaign(c, "verify", p)
        self.assertFalse(v["summary"]["ok"])
        self.assertFalse(diagnose(c, v["runs"])["action"])

    def test_no_label_at_selection(self):
        self.assertEqual(
            list(inspect.signature(propose).parameters), ["evidence", "observations", "budget", "policy"]
        )
        self.assertEqual(propose({"refPct": True}, [], 1)["choices"], [])
        for test in PROBES:
            self.assertGreaterEqual(gain([1 / 6] * 6, test[-1]), 0)

    def test_exact_bound(self):
        self.assertAlmostEqual(upper(0, 30), 0.09503385285, places=8)
        self.assertLess(upper(0, 59), 0.05)
        self.assertGreater(upper(0, 58), 0.05)
        self.assertAlmostEqual(upper(1, 2), math.sqrt(0.95))
        self.assertAlmostEqual(upper(5, 5), 1.0)

    def test_benchmark_separation(self):
        b = benchmark(checked({}), 4)
        self.assertEqual(len(b["cases"]), 12)
        self.assertEqual(len({r["seed"] for r in b["cases"]}), 12)
        self.assertEqual(b["selected"], "")
        for rows in b["groups"].values():
            for r in rows:
                self.assertEqual(r["n"], r["held"] + r["wrong"] + r["correct"])
        self.assertEqual(select_policy([dict(policy="x", simultaneous=0.06, correct=100, cost=1)]), "")


class Documents(unittest.TestCase):
    def test_documents(self):
        with tempfile.TemporaryDirectory() as folder:
            d = Path(folder)
            (d / "task.txt").write_text("模拟水样\nFe(III) 与铜", encoding="utf8")
            self.assertIn("〔行2〕", document(d / "task.txt")["text"])
            with ZipFile(d / "task.docx", "w") as f:
                f.writestr(
                    "word/document.xml",
                    '<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:p><w:r><w:t>滴定</w:t></w:r></w:p></w:document>',
                )
            self.assertIn("滴定", document(d / "task.docx")["text"])

    def test_interpret(self):
        self.assertEqual(interpret("Fe(III) 20 mg/L")["profile"], "iron")
        self.assertEqual(interpret("测总铁和锌")["profile"], "")
        self.assertEqual(interpret("铁铜钙镁快检")["profile"], "panel")
        self.assertTrue(interpret("铁")["questions"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
