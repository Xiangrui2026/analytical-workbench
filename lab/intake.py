"""Bounded local document extraction. No macros, network, external entities or OCR."""

from __future__ import annotations

import hashlib
import re
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZipFile


def document(path):
    p = Path(path)
    if not p.is_file() or p.stat().st_size > 12 * 1024 * 1024:
        raise ValueError("请选用 12 MB 以内的本地文档。")
    suffix = p.suffix.lower()
    content = p.read_bytes()
    if suffix == ".pdf":
        try:
            from pypdf import PdfReader
        except ImportError:
            raise ValueError("请安装 pypdf 以读取 PDF，或导入 UTF-8 文本。") from None
        from io import BytesIO

        pdf = PdfReader(BytesIO(content))
        if pdf.is_encrypted:
            raise ValueError("请先提供无密码的文档。")
        parts = [(i + 1, (page.extract_text() or "").strip()) for i, page in enumerate(pdf.pages[:30])]
        pages = len(pdf.pages)
        kind = "页"
    elif suffix == ".docx":
        with ZipFile(p) as archive:
            if archive.getinfo("word/document.xml").file_size > 8 * 1024 * 1024:
                raise ValueError("DOCX 正文过大。")
            xml = archive.read("word/document.xml")
        if b"<!DOCTYPE" in xml or b"<!ENTITY" in xml:
            raise ValueError("只接受标准 DOCX。")
        ns = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
        parts = [
            (i + 1, "".join(x.text or "" for x in para.iter(ns + "t")).strip())
            for i, para in enumerate(ET.fromstring(xml).iter(ns + "p"))
        ]
        pages = len(parts)
        kind = "段"
    elif suffix in (".txt", ".md"):
        parts = [
            (i + 1, line.strip()) for i, line in enumerate(content.decode("utf-8-sig").splitlines())
        ]
        pages = len(parts)
        kind = "行"
    else:
        raise ValueError("支持 PDF、DOCX、TXT 或 Markdown。")
    text = "\n".join(f"〔{kind}{i}〕{s}" for i, s in parts if s)
    if not text:
        raise ValueError("没有可提取文字。扫描件请先做 OCR 并核对。")
    return dict(
        file=p.name,
        digest=hashlib.sha256(content).hexdigest(),
        text=text[:16000],
        truncated=len(text) > 16000 or pages > len(parts),
        units=pages,
    )


def interpret(text):
    tokens = {
        "fe": r"三价铁|铁|(?<![a-z])(?:fe|ferric|iron)(?![a-z])",
        "cu": r"铜|(?<![a-z])(?:cu|copper)(?![a-z])",
        "hardness": r"硬度|钙|镁|(?<![a-z0-9])(?:ca|mg)(?![a-z]|\s*(?:[/·]|[Ll]\s*[-⁻]))|hardness",
        "acid": r"盐酸|一元强酸|强酸|(?<![a-z])hcl(?![a-z])|strong acid",
    }
    present = {tag for tag, pattern in tokens.items() if re.search(pattern, text, re.I)}
    other = re.findall(r"总铁|总铜|二价铁|锌|铬|铅|汞|镉|氨氮|硝酸|磷酸|蛋白|血清|有机酸", text)
    lookup = {
        "fe": "iron",
        "cu": "copper",
        "hardness": "hardness",
        "acid": "acid",
        "cu fe": "metals",
        "cu fe hardness": "panel",
    }
    profile = lookup.get(" ".join(sorted(present)), "")
    questions = []
    if "fe" in present and not re.search(r"三价铁|fe\s*[\(（]iii[\)）]|Fe3\+", text, re.I):
        questions.append("铁的形态需确认。可执行模板只处理 Fe(III)。")
    if present and not profile:
        questions.append("当前没有同时覆盖这些目标的方案，需单独评估，不能只选择部分待测物。")
    if other:
        questions.append("需单独评估以下形态、基质或目标：" + "、".join(dict.fromkeys(other)) + "。")
        profile = ""
    if not profile:
        questions.append("暂无完整匹配的可执行模板。可查方法库与文献，或明确缩小当前仿真目标。")
    return dict(
        profile=profile,
        questions=questions,
        goal="fast"
        if re.search(r"快检|现场|超快|筛查", text)
        else ("precise" if re.search(r"精确|精密|准确", text) else "balanced"),
    )
