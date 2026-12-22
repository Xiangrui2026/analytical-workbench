"""Local pure-Python SQLite vector store with 3 strictly separated collections.

Collections:
  - online_literature : online searched & built-in literature PDFs/indices
  - user_standards    : user-uploaded standard methods & private PDFs (boosted priority)
  - iteration_lessons : boundary conditions & experimental issues from closed-loop iterations

Zero external binary dependencies: uses stdlib sqlite3 + vendored pypdf + hybrid
TF-IDF / char-ngram / analytical-chemistry cosine similarity.
"""

from __future__ import annotations

import hashlib
import json
import math
import re
import sqlite3
import time
import uuid
from collections import Counter
from pathlib import Path

COLLECTIONS = {
    "online_literature": "在线检索文献库",
    "user_standards": "用户标准方法库（优先）",
    "iteration_lessons": "闭环迭代经验库",
}

DEFAULT_DB = Path(__file__).resolve().parents[1] / "out" / "vectors.db"

_CHEM_TERMS = re.compile(
    r"(?:uv[- ]?vis|edta|khp|fe\(?iii\)?|fe\(?ii\)?|cu\(?ii\)?|ca2?\+?|mg2?\+?|"
    r"naoh|hcl|caco3|k2cr2o7|na2s2o3|agno3|nacl|rsd|loocv|rgb|ph|m2[3456]|m0[1-9]|"
    r"davies|debye|sit|icp|hplc|gc|dpd|dns|god[- ]?pod|smart\s*color)",
    re.I,
)


def _connect(store_path=None):
    db_path = Path(store_path) if store_path else DEFAULT_DB
    db_path.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(str(db_path))
    conn.execute("PRAGMA journal_mode=WAL")
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS documents (
            id TEXT PRIMARY KEY,
            collection TEXT NOT NULL,
            title TEXT NOT NULL,
            note TEXT NOT NULL DEFAULT '',
            tags TEXT NOT NULL DEFAULT '[]',
            source_path TEXT NOT NULL DEFAULT '',
            pages INTEGER NOT NULL DEFAULT 0,
            created_at TEXT NOT NULL
        )
        """
    )
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS chunks (
            id TEXT PRIMARY KEY,
            doc_id TEXT NOT NULL,
            collection TEXT NOT NULL,
            chunk_idx INTEGER NOT NULL,
            text TEXT NOT NULL,
            tf_json TEXT NOT NULL,
            norm REAL NOT NULL,
            FOREIGN KEY(doc_id) REFERENCES documents(id) ON DELETE CASCADE
        )
        """
    )
    conn.execute("CREATE INDEX IF NOT EXISTS idx_chunks_col ON chunks(collection)")
    conn.execute("CREATE INDEX IF NOT EXISTS idx_chunks_doc ON chunks(doc_id)")
    return conn


def tokenize(text):
    """Hybrid analytical-chemistry + word + CJK bigram/unigram tokenizer."""
    if not text:
        return []
    low = str(text).lower()
    tokens = []
    # 1. Analytical chemistry terms (weighted x2)
    for m in _CHEM_TERMS.findall(low):
        norm = re.sub(r"\s+", "", m)
        tokens.append("chem:" + norm)
        tokens.append("chem:" + norm)
    # 2. Alphanumeric words
    for w in re.findall(r"[a-z0-9_.\-]+", low):
        if len(w) >= 2:
            tokens.append(w)
    # 3. CJK character unigrams and bigrams
    for seg in re.findall(r"[\u4e00-\u9fff]+", low):
        for ch in seg:
            tokens.append(ch)
        for i in range(len(seg) - 1):
            tokens.append(seg[i : i + 2])
    return tokens


def _tf_vector(text):
    toks = tokenize(text)
    if not toks:
        return {}, 0.0
    counts = Counter(toks)
    vec = {k: 1.0 + math.log(v) for k, v in counts.items()}
    norm = math.sqrt(sum(v * v for v in vec.values()))
    return vec, norm


def _chunk_text(text, max_chars=700, overlap=100):
    cleaned = re.sub(r"\s+", " ", str(text or "")).strip()
    if not cleaned:
        return []
    if len(cleaned) <= max_chars:
        return [cleaned]
    chunks = []
    start = 0
    while start < len(cleaned):
        end = min(len(cleaned), start + max_chars)
        chunks.append(cleaned[start:end].strip())
        if end >= len(cleaned):
            break
        start = max(0, end - overlap)
    return chunks


def extract_pdf_text(path):
    """Extract text from a local PDF using vendored pypdf, detecting scanned/image-only pages."""
    p = Path(path)
    if not p.is_file():
        raise ValueError(f"未找到文件：{path}")
    suffix = p.suffix.lower()
    if suffix in (".txt", ".md"):
        txt = p.read_text(encoding="utf-8-sig")
        scanned = 1 if len(txt.strip()) < 40 else 0
        return txt, 1, scanned, False
    if suffix != ".pdf":
        raise ValueError("仅支持 PDF、TXT 或 Markdown 文件。")
    try:
        from pypdf import PdfReader
    except ImportError:
        raise ValueError("缺少 pypdf 依赖，无法解析 PDF 文本。") from None
    reader = PdfReader(str(p))
    if reader.is_encrypted:
        raise ValueError("PDF 已加密，请先提供无密码 PDF。")
    pages = len(reader.pages)
    parts = [(page.extract_text() or "").strip() for page in reader.pages[:60]]
    scanned_pages = sum(1 for x in parts if len(x) < 40)
    text = "\n".join(x for x in parts if x)
    ocr_used = False
    if scanned_pages > 0 and len(text.strip()) < 40:
        # Optional local OCR hook if rapidocr_onnxruntime is installed; never blocks or fails if absent.
        try:
            import importlib

            if importlib.util.find_spec("rapidocr_onnxruntime") is not None:
                ocr_used = False  # placeholder hook: PDF-to-image rasterizer optional
        except Exception:
            ocr_used = False
    if not text:
        text = p.stem
    return text, pages, scanned_pages, ocr_used


def add_document(collection, title, text, note="", tags=None, source_path="", pages=0, store_path=None):
    if collection not in COLLECTIONS:
        raise ValueError(f"无效的向量分区 {collection!r}，仅支持 {', '.join(COLLECTIONS)}。")
    title = str(title or "").strip()
    if not title:
        raise ValueError("请提供文档标题。")
    note = str(note or "").strip()
    tags_list = [str(t).strip() for t in (tags or []) if str(t).strip()]
    body = "\n".join(x for x in (title, note, " ".join(tags_list), str(text or "")) if x).strip()
    chunks = _chunk_text(body)
    if not chunks:
        chunks = [title]
    doc_id = hashlib.sha256(f"{collection}|{title}|{source_path}|{uuid.uuid4().hex}".encode("utf-8")).hexdigest()[:16]
    created_at = time.strftime("%Y-%m-%d %H:%M:%S")
    conn = _connect(store_path)
    try:
        conn.execute(
            "INSERT INTO documents (id, collection, title, note, tags, source_path, pages, created_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
            (doc_id, collection, title, note, json.dumps(tags_list, ensure_ascii=False), str(source_path or ""), int(pages), created_at),
        )
        for idx, ch in enumerate(chunks):
            vec, norm = _tf_vector(ch)
            conn.execute(
                "INSERT INTO chunks (id, doc_id, collection, chunk_idx, text, tf_json, norm) VALUES (?, ?, ?, ?, ?, ?, ?)",
                (f"{doc_id}_{idx}", doc_id, collection, idx, ch, json.dumps(vec, ensure_ascii=False), norm),
            )
        conn.commit()
    finally:
        conn.close()
    return dict(
        ok=True,
        id=doc_id,
        collection=collection,
        collectionZh=COLLECTIONS[collection],
        title=title,
        pages=int(pages),
        chunks=len(chunks),
        note=note,
        tags=tags_list,
        sourcePath=str(source_path or ""),
        createdAt=created_at,
    )


def add_pdf(collection, path="", title="", note="", tags=None, text="", ocr_text="", store_path=None):
    if collection not in ("user_standards", "online_literature"):
        raise ValueError("PDF 上传仅支持 user_standards（用户标准库）或 online_literature（在线文献库）。")
    pages = 0
    scanned_pages = 0
    ocr_used = False
    if path:
        extracted, pages, scanned_pages, ocr_used = extract_pdf_text(path)
        if not title:
            title = Path(path).stem
        text = "\n".join(x for x in (extracted, str(text or ""), str(ocr_text or "")) if x and x.strip()).strip()
    elif ocr_text:
        text = "\n".join(x for x in (str(text or ""), str(ocr_text or "")) if x and x.strip()).strip()
    if str(ocr_text or "").strip():
        ocr_used = True
    needs_ocr = bool(scanned_pages > 0 and not ocr_used)
    res = add_document(
        collection=collection,
        title=title,
        text=text,
        note=note,
        tags=tags,
        source_path=path,
        pages=pages,
        store_path=store_path,
    )
    res.update(needsOcr=needs_ocr, scannedPages=int(scanned_pages), ocrUsed=bool(ocr_used))
    return res


def archive_run(run_info, store_path=None):
    """Archive a completed measurement run or operator observation into iteration_lessons."""
    info = run_info if isinstance(run_info, dict) else {}
    method = str(info.get("method") or info.get("profile") or "测定批次").strip()
    stage = str(info.get("stage") or "").strip()
    sample = str(info.get("sample") or "").strip()
    matrix = str(info.get("matrix") or "").strip()
    summary = str(info.get("summary") or "").strip()
    issues = str(info.get("issues") or info.get("issue") or "").strip()
    note = str(info.get("methodNote") or info.get("note") or "").strip()
    origin = str(info.get("origin") or "SIMULATED").strip()
    custom_title = str(info.get("title") or "").strip()
    title = custom_title or (f"测定归档 · {method}" + (f" ({sample})" if sample else ""))
    body = "\n".join(
        x
        for x in (
            f"阶段：{stage}" if stage else "",
            f"方法：{method}",
            f"样品：{sample}" if sample else "",
            f"基质：{matrix}" if matrix else "",
            f"来源：{origin}",
            f"汇总：{summary}" if summary else "",
            f"问题与反馈：{issues}" if issues else "",
            f"备注：{note}" if note else "",
        )
        if x
    )
    tags = [x for x in (method, stage, origin, "archived_run") if x]
    return add_document(
        collection="iteration_lessons",
        title=title,
        text=body,
        note=note or issues or summary[:120],
        tags=tags,
        store_path=store_path,
    )


def list_documents(collection="all", store_path=None):
    conn = _connect(store_path)
    try:
        if collection and collection != "all":
            if collection not in COLLECTIONS:
                raise ValueError(f"无效的向量分区 {collection!r}。")
            rows = conn.execute(
                """
                SELECT d.id, d.collection, d.title, d.note, d.tags, d.source_path, d.pages, d.created_at,
                       (SELECT COUNT(*) FROM chunks c WHERE c.doc_id = d.id)
                FROM documents d WHERE d.collection = ? ORDER BY d.created_at DESC
                """,
                (collection,),
            ).fetchall()
        else:
            rows = conn.execute(
                """
                SELECT d.id, d.collection, d.title, d.note, d.tags, d.source_path, d.pages, d.created_at,
                       (SELECT COUNT(*) FROM chunks c WHERE c.doc_id = d.id)
                FROM documents d ORDER BY d.created_at DESC
                """
            ).fetchall()
    finally:
        conn.close()
    items = [
        dict(
            id=r[0],
            collection=r[1],
            collectionZh=COLLECTIONS.get(r[1], r[1]),
            title=r[2],
            note=r[3],
            tags=json.loads(r[4] or "[]"),
            sourcePath=r[5],
            pages=r[6],
            createdAt=r[7],
            chunks=r[8],
        )
        for r in rows
    ]
    return dict(ok=True, items=items)


def delete_document(doc_id, store_path=None):
    conn = _connect(store_path)
    try:
        conn.execute("DELETE FROM chunks WHERE doc_id = ?", (doc_id,))
        cur = conn.execute("DELETE FROM documents WHERE id = ?", (doc_id,))
        conn.commit()
        deleted = cur.rowcount > 0
    finally:
        conn.close()
    return dict(ok=True, deleted=deleted, id=doc_id)


def search(query, collection="all", top_k=6, store_path=None):
    q_text = str(query or "").strip()
    top_k = max(1, min(20, int(top_k or 6)))
    if collection not in ("all", *COLLECTIONS):
        raise ValueError(f"无效的检索分区 {collection!r}。")
    q_vec, q_norm = _tf_vector(q_text)
    conn = _connect(store_path)
    try:
        if collection == "all":
            rows = conn.execute(
                """
                SELECT c.doc_id, c.collection, c.text, c.tf_json, c.norm,
                       d.title, d.note, d.tags, d.source_path, d.created_at
                FROM chunks c JOIN documents d ON c.doc_id = d.id
                """
            ).fetchall()
        else:
            rows = conn.execute(
                """
                SELECT c.doc_id, c.collection, c.text, c.tf_json, c.norm,
                       d.title, d.note, d.tags, d.source_path, d.created_at
                FROM chunks c JOIN documents d ON c.doc_id = d.id
                WHERE c.collection = ?
                """,
                (collection,),
            ).fetchall()
    finally:
        conn.close()

    total_chunks = len(rows)
    if not rows or not q_vec or q_norm <= 0:
        return dict(ok=True, query=q_text, collection=collection, totalIndexed=total_chunks, hits=[])

    # Compute IDF weights over candidate chunks
    df = Counter()
    parsed = []
    for r in rows:
        vec = json.loads(r[3])
        for term in q_vec:
            if term in vec:
                df[term] += 1
        parsed.append((r, vec))

    best_by_doc = {}
    for r, vec in parsed:
        doc_id, col, text, _, norm, title, note, tags_json, src_path, created_at = r
        if norm <= 0:
            continue
        dot = 0.0
        for term, q_w in q_vec.items():
            if term in vec:
                idf = 1.0 + math.log((1.0 + total_chunks) / (1.0 + df[term]))
                dot += (q_w * idf) * vec[term]
        if dot <= 0:
            continue
        score = dot / (q_norm * norm)
        # Boost user_standards priority when searching across all partitions
        if collection == "all" and col == "user_standards":
            score *= 1.25
        prev = best_by_doc.get(doc_id)
        if prev is None or score > prev["score"]:
            best_by_doc[doc_id] = dict(
                id=doc_id,
                collection=col,
                collectionZh=COLLECTIONS.get(col, col),
                title=title,
                score=round(min(0.9999, score), 4),
                snippet=text[:240],
                note=note,
                tags=json.loads(tags_json or "[]"),
                sourcePath=src_path,
                createdAt=created_at,
            )

    hits = sorted(best_by_doc.values(), key=lambda h: -h["score"])[:top_k]
    return dict(
        ok=True,
        query=q_text,
        collection=collection,
        totalIndexed=total_chunks,
        hits=hits,
    )
