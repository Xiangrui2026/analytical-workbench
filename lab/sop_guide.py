"""Atomic primitive-step beginner SOP guide builder.

Produces bench-ready, glassware-mapped 1-on-1 primitive instructions so a complete
beginner standing in front of glassware can execute every action step by step,
both inside the desktop UI and in the exported printable Operations PDF.
"""

import assays as a


def _clean_step(item, idx):
    if isinstance(item, str) and item.strip():
        return dict(
            step=idx,
            stage="measure",
            title=f"AI 专属操作步骤 {idx}",
            glassware="对应实验器皿",
            action=item.strip()[:480],
            tip="动作保持轻缓规范，如实记录实际读数，不估算或补填。",
            check="确认本步操作已完成且记录清晰。",
            source="ai_guided",
        )
    if not isinstance(item, dict):
        return None
    action = str(
        item.get("action") or item.get("detail") or item.get("instruction") or item.get("text") or ""
    ).strip()
    title = str(item.get("title") or item.get("name") or f"操作步骤 {idx}").strip()[:60]
    if not action:
        return None
    stage = str(item.get("stage") or "measure").strip().lower()
    if stage not in ("prep", "measure", "qc"):
        if any(k in title + action for k in ("称", "配", "稀释", "提取", "定容", "溶解", "过滤", "器皿", "防护")):
            stage = "prep"
        elif any(k in title + action for k in ("废液", "核对", "录入", "清洗", "记录")):
            stage = "qc"
        else:
            stage = "measure"
    glassware = str(item.get("glassware") or item.get("tools") or item.get("equipment") or "").strip()[:140]
    tip = str(item.get("tip") or item.get("caution") or item.get("note") or "").strip()[:260]
    check = str(item.get("check") or item.get("verify") or "").strip()[:220]
    return dict(
        step=idx,
        stage=stage,
        title=title,
        glassware=glassware or "按当前方法指定玻璃仪器",
        action=action[:480],
        tip=tip or "操作过程保持器皿洁净、读数平视凹液面最低点。",
        check=check or "确认已完成并如实记入记录表。",
        source="ai_guided",
    )


def sanitize_ai_guide(raw):
    """Normalize optional LLM-provided `manualSopGuide` into clean step dicts."""
    if not isinstance(raw, list):
        return []
    out = []
    for item in raw[:12]:
        step = _clean_step(item, len(out) + 1)
        if step:
            out.append(step)
    return out


def build_beginner_sop_guide(c, design, ai_guide=None):
    """Build atomic, glassware-mapped 1-on-1 primitive steps locked to exact parameters."""
    steps = []

    def add(stage, title, glassware, action, tip, check, source="engine_guided", fill_guide=""):
        steps.append(
            dict(
                step=len(steps) + 1,
                stage=stage,
                title=title,
                glassware=glassware,
                action=action,
                tip=tip,
                check=check,
                fillGuide=fill_guide,
                source=source,
            )
        )

    rows = design.get("rows") or []
    is_composed = c.get("profile") == a.PROFILE and bool(c.get("assays"))
    solid = is_composed and a.has_solid(c)
    targets = list(a.targets(c).values()) if is_composed else []
    has_tit = (
        any(t["kind"] == "titration" for t in targets)
        if is_composed
        else c.get("profile") in ("acid", "calcium", "hardness", "panel", "copper_titration")
    )
    has_uv = (
        any(t["kind"] == "curve" for t in targets)
        if is_composed
        else c.get("profile") in ("iron", "copper", "metals", "panel")
    )
    has_color = is_composed and any(t["kind"] == "colorimetric" for t in targets)

    # ── 1. Glassware Checklist & Bench Setup ──
    kit_items = ["实验手套与护目镜", "记号笔与标签纸", "去离子水洗瓶", "100 mL 烧杯 × 2", "胶头滴管 × 2"]
    if solid:
        ext = c.get("extractMl", 50.0)
        kit_items.extend(
            [
                "万分之一/千分之一电子天平 + 称量纸 + 药匙",
                "研钵与研杵（研细固体）",
                "玻璃棒 × 1",
                f"{ext:g} mL 容量瓶 × 2",
                "漏斗 + 滤纸（或 0.45 µm 针式滤器）",
            ]
        )
    else:
        kit_items.extend(["移液管（或移液枪及对应吸头）+ 洗耳球", "50 mL / 100 mL 容量瓶若干"])
    if has_tit:
        kit_items.extend(["25 mL 滴定管（酸式/碱式按试剂选）+ 铁架台与滴定管夹", "250 mL 锥形瓶 × 4", "白瓷板或白纸 × 1"])
    if has_uv:
        kit_items.extend(["UV-Vis 分光光度计", "10 mm 配套比色皿 × 2（带擦镜纸）"])
    if has_color:
        kit_items.extend(["透明比色管/孔板 + 白色哑光底板", "智能手机（固定支架或桌面台灯均匀光源）"])

    add(
        "prep",
        "清点实验台玻璃仪器与个人防护",
        "、".join(kit_items),
        "① 戴好实验手套和护目镜，长发束起，清理实验台面。"
        "② 对照上方器材清单，将所有玻璃仪器按“前处理 → 配液 → 测定”从左到右摆齐。"
        "③ 用记号笔在标签纸上预先写好编号：空白 S0、标准 S1–S5、样品 1–3 及日期。",
        "遇到强酸、强碱或挥发性试剂必须在通风橱内操作；稀释浓酸/浓碱时永远“先加水，再沿器壁缓缓加酸/碱”。",
        "所有玻璃仪器完好无裂纹、标签齐全，台面无无关杂物。",
    )

    add(
        "prep",
        "规范清洗与润洗玻璃仪器",
        "洗瓶（去离子水）、待用烧杯、容量瓶、移液管、锥形瓶",
        "① 将所有玻璃器皿先用自来水冲净内壁，确认内壁不挂水珠（若挂水珠需用洗洁精轻刷后再冲净）。"
        "② 用洗瓶挤入少量去离子水，倾斜旋转器皿润洗内壁后倒掉，连续润洗 3 遍。"
        "③ 锥形瓶与容量瓶润洗后直接待用（无需烘干，少量纯水不影响定容或滴定）；移液管与滴定管稍后需再用待装溶液润洗。",
        "不要用普通纸巾擦拭容量瓶或移液管内壁，以免残留纸屑污染样品。",
        "所有器皿内壁洁净透明、不挂水珠，已完成 3 遍去离子水润洗。",
    )

    # ── 2. Atomic Sample Preparation ──
    if solid:
        mass = c.get("sampleMassG", 1.0)
        ext = c.get("extractMl", 50.0)
        add(
            "prep",
            "固体样品研细、去皮与准确称量",
            "研钵、药匙、称量纸（或洁净干燥小烧杯）、电子天平",
            f"① 取适量固体/片剂放入研钵，轻轻研磨成均匀细粉（避免大片颗粒导致取样不均）。"
            f"② 打开电子天平预热归零，放上称量纸或干燥 100 mL 烧杯，关闭防风门，按「去皮 / TARE」键等待屏幕稳定显示 0.0000 g。"
            f"③ 打开侧门，用药匙轻抖取粉至示数接近 {mass:g} g，关上防风门等待数字不再跳动，立即记下实际称量质量（精确至 0.0001 g）。",
            "不要强求凑到一模一样的整数，只要在目标值 ±10% 范围内并如实记下实际克数即可；切勿把粉末直接洒在天平秤盘上。",
            f"已记录实际称样质量（约 {mass:g} g），天平秤盘干净无残留。",
        )
        add(
            "prep",
            "烧杯溶解 / 提取与冷却",
            "100 mL 烧杯、玻璃棒、量筒、超声仪/水浴（如需要）",
            f"① 将称好的全部固体无损转移至 100 mL 烧杯中（若用称量纸，轻弹纸背确保粉末落尽）。"
            f"② 沿烧杯壁缓缓加入约 {max(10, round(ext * 0.4, 1)):g} mL 提取液/去离子水（按方法要求加酸助溶或提取溶剂）。"
            f"③ 用玻璃棒沿同一方向轻轻搅拌，使固体充分溶解或分散（如方案要求超声/温热提取，完成后务必放回台面自然冷却至室温）。",
            "玻璃棒搅拌时不要猛撞烧杯壁或烧杯底；热溶液绝对不能直接倒入容量瓶定容，否则冷却后体积会偏小。",
            "样品已按方案充分溶解/提取并恢复至室温。",
        )
        add(
            "prep",
            "玻璃棒引流转移与三次洗涤",
            f"100 mL 烧杯、玻璃棒、{ext:g} mL 容量瓶、洗瓶",
            f"① 将玻璃棒下端轻靠在 {ext:g} mL 容量瓶瓶颈内壁（刻度线以下），烧杯嘴紧贴玻璃棒中上部。"
            f"② 缓慢倾斜烧杯，让溶液顺着玻璃棒平稳流入容量瓶，注意液滴不要挂在瓶口外沿。"
            f"③ 倒完后用洗瓶挤入 5–10 mL 去离子水冲洗烧杯内壁和玻璃棒，再顺玻璃棒倒入容量瓶；该洗涤动作重复 3 次，确保溶质 100% 转移。",
            "每次洗涤水量不要太多，避免 3 次洗完后液面已经超过刻度线。",
            "烧杯与玻璃棒已完整洗涤 3 次，全部洗液均已安全进入容量瓶。",
        )
        add(
            "prep",
            "精准定容、摇匀与过滤澄清",
            f"{ext:g} mL 容量瓶、胶头滴管、漏斗与滤纸（或 0.45 µm 滤膜）",
            f"① 向容量瓶中加去离子水至液面距离刻度线约 1–2 cm 处停下。"
            f"② 换用胶头滴管，悬空在瓶口正上方逐滴加水，眼睛蹲平与刻度线保持同一水平线，直到凹液面最低点恰好与刻度线相切。"
            f"③ 盖紧瓶塞，一手食指按住瓶塞、一手托住瓶底，上下 180° 颠倒摇匀 10–15 次。"
            f"④ 若溶液含不溶辅料或微浊，折好滤纸放入漏斗并湿润贴壁，过滤时弃去最初 3–5 mL 滤液，收集后续澄清滤液贴签备用。",
            "如果不小心加水超过刻度线，切勿用滴管往外吸，必须重配该份；胶头滴管滴加时不要伸进瓶颈内壁。",
            f"定容液面与 {ext:g} mL 刻度线平视相切、已充分摇匀，待测滤液澄清透明。",
        )
    else:
        dil = c.get("dilution", 1.0)
        add(
            "prep",
            "移液管润洗与精准移取液样",
            "对应规格移液管（或移液枪）、洗耳球、洁净容量瓶/锥形瓶",
            "① 将待测液样轻轻摇匀。用洗耳球配合移液管吸取少量待测液（约管容积 1/5），横持旋转润洗内壁后弃入废液杯，重复 2 遍。"
            "② 垂直插入液面下 1–2 cm，用洗耳球缓慢吸液至刻度线上方约 1–2 cm，迅速拔下洗耳球并用右手食指紧按管口。"
            "③ 提离液面用滤纸轻擦管外壁，尖嘴靠在原容器内壁，微松食指缓慢放液，平视至凹液面最低点恰好与刻度线相切，立刻按紧。"
            "④ 移至目标容器上方，管尖贴紧容器内壁放开食指，待液体自然流尽后再静置贴壁 15 秒即可移开（若移液管标有「吹」字才轻吹残液）。",
            "严禁用嘴直接吸液！移液枪取液时按至第一档吸液、压至第二档排净，枪头不可重复用于不同浓度。",
            "移取体积准确无气泡、已贴壁静置放液，目标容器编号清晰。",
        )
        if dil and dil > 1 and (has_uv or has_color):
            add(
                "prep",
                f"按 {dil:g} 倍稀释定容与摇匀",
                "容量瓶、洗瓶、胶头滴管",
                f"① 按 {dil:g} 倍稀释比例将移取的原样转入对应容量瓶，加去离子水至距刻度线 1–2 cm。"
                f"② 换用胶头滴管逐滴补水，平视使凹液面最低点与刻度线相切。"
                f"③ 盖紧瓶塞，一手按塞、一手托底上下颠倒摇匀 10–15 次并贴签。",
                "若加水超过刻度线不可回吸，必须重新移取稀释。",
                f"确认稀释倍数（{dil:g}×）与标签一致，溶液已摇匀。",
            )

    # ── 3. Bottle-by-Bottle Working Solutions & Standards ──
    if rows:
        lines = []
        for idx_r, r in enumerate(rows[:6], 1):
            lines.append(
                f"（{idx_r}）{r.get('name', r.get('id', ''))}：用对应移液管准确移取 {r.get('transfer', '')} mL 母液至 "
                f"{r.get('final', '')} mL 容量瓶，定容至刻度线并颠倒摇匀 10 次（目标 {r.get('target', '')} {r.get('unit', '')}）。"
            )
        if len(rows) > 6:
            lines.append(f"（其余 {len(rows) - 6} 瓶请按相同手法对照下方《工作液表》逐一配制。）")
        add(
            "prep",
            "逐瓶配制标准曲线与工作液",
            "各规格容量瓶、移液管/移液枪、母液瓶、标签纸",
            "请严格按“先空白 → 再低浓度 → 最后高浓度”的顺序逐瓶操作：\n" + "\n".join(lines),
            "每配完一瓶立刻贴上标签并记入下方《实际配制记录》，切忌多瓶同时摆在台上不贴签。",
            "全部工作液已贴签归位，实际移取量与定容体积均已如实填入表格。",
            fill_guide="【填入下方《实际配制记录》】每瓶对应行的「实际移取 (mL)」「实际定容 (mL)」「标定后使用值 (mmol/L 或 mg/L)」，填完点下一步",
        )

    # ── 3b. Atomic Titrant Standardization Steps (if method has titrants) ──
    for spec in design.get("standardizationSpecs") or []:
        for s_step in spec.get("sopSteps") or []:
            add(
                "prep",
                f"滴定液标定（{spec.get('name', '滴定液')}）· {s_step['title']}",
                s_step["glassware"],
                s_step["action"],
                s_step["tip"] + "（若在软件中选择「自动机器标定」，可跳过本手动标定步骤，由机器自动完成。）",
                s_step["check"],
                fill_guide=s_step.get(
                    "fillGuide",
                    "【填入下方《滴定液标定》】平行 1–3 的「基准物质量 (mg)」与「净耗体积 (mL)」，点「计算标定浓度并回填」",
                ),
            )

    # ── 4. Merge AI-Authored Sample-Specific 1-on-1 Chemistry Steps ──
    for ai_step in sanitize_ai_guide(ai_guide):
        add(
            ai_step["stage"],
            f"AI 专属指导 · {ai_step['title']}",
            ai_step["glassware"],
            ai_step["action"],
            ai_step["tip"],
            ai_step["check"],
            source="ai_guided",
        )

    # ── 5. Atomic Titration Primitives ──
    if has_tit:
        tit_t = next((t for t in targets if t["kind"] == "titration"), None)
        titrant_name = a.titrant_name(tit_t) if tit_t else ("NaOH 标液" if c.get("profile") == "acid" else "EDTA 标液")
        ep_label = a.endpoint_label(tit_t) if tit_t else "指示剂变色或电位突跃终点"
        aliquot = c.get("aliquot", 10.0)
        titrant_c = c.get("titrant", c.get("edta", c.get("cuEdta", 10.0)))
        add(
            "measure",
            "滴定管检漏、润洗、装液与排气泡",
            "25 mL 滴定管、铁架台与滴定管夹、废液烧杯",
            f"① 检漏：先装少量纯水直立观察 1 分钟，确认活塞及尖嘴不漏水后放空。"
            f"② 润洗：倒入约 3–5 mL 工作滴定液（{titrant_name}，约 {titrant_c:g} mmol/L），倾斜旋转润洗滴定管内壁后从下口放出，重复 3 遍。"
            f"③ 装液排泡：装入滴定液至 0 刻度上方 2–3 cm，夹在滴定台上保持垂直；迅速全开活塞放出少量液体冲走尖嘴气泡，直至尖嘴内完全充满液体、无任何气泡。"
            f"④ 记初读数：缓慢调液面至 0.00–1.00 mL 之间，静置 30 秒待管壁液膜流下，眼睛平视凹液面最低点，读至小数点后两位记为「V_初」。",
            "尖嘴里只要藏着一粒小气泡，就会让消耗体积虚高！排泡后必须再次检查尖嘴透明无气泡。",
            "活塞不漏液、尖嘴无气泡，已准确记下 V_初（精确到 0.01 mL）。",
        )
        add(
            "measure",
            "移取试液、加缓冲液/指示剂与分段滴定判终点",
            f"{aliquot:g} mL 移液管、250 mL 锥形瓶、白瓷板/白纸、洗瓶、已装液滴定管",
            f"① 移样：用润洗过的移液管准确移取 {aliquot:g} mL 待测试液放入 250 mL 锥形瓶，按方案加入所需缓冲液、掩蔽剂及 2–3 滴指示剂，摇匀后将锥形瓶放在白纸/白瓷板上。"
            f"② 手法：左手轻轻握住活塞控制流速，右手持锥形瓶颈部沿顺时针方向持续平稳画圈摇动（切勿上下剧烈震荡）。"
            f"③ 分段控速：开始时以 2–3 滴/秒滴加；当落点局部变色停留时间明显变长时，降速为 1 滴/秒并充分摇匀；临近终点时用洗瓶轻冲锥形瓶内壁，改为「半滴操作」（让尖嘴挂出半滴液珠，用锥形瓶内壁轻靠带入并冲下摇匀）。"
            f"④ 终点停手：一旦溶液整体达到「{ep_label}」且颜色/电位稳定保持 30 秒不褪色，立刻关闭活塞，静置 30 秒后平视滴定管读出「V_终」，计算净耗 V = V_终 − V_初。",
            "绝不能一口气滴过头！如果不确定是否到达终点，先记下当前读数，再补加半滴观察颜色是否明显加深即可确认。",
            "已完成空白、核查样与各平行样品滴定，并将每份的净耗体积（mL）如实填入下方表格。",
            fill_guide="【填入下方《读数录入表》】对应通道的「初读 (mL)」「终读 (mL)」「空白 (mL)」（样品/核查/加标），填完点右下角下一步",
        )

    # ── 6. Atomic UV-Vis Primitives ──
    if has_uv:
        uv_t = next((t for t in targets if t["kind"] == "curve"), None)
        wl = f" {uv_t['wavelengthNm']:g} nm" if uv_t and uv_t.get("wavelengthNm") else "方案指定波长"
        reag = f"并按方案加入显色剂（{uv_t['reagent']}）静置显色至规定时间" if uv_t and uv_t.get("reagent") else ""
        add(
            "measure",
            "UV-Vis 仪器预热、比色皿润洗与上机校零（固定仪器）",
            "UV-Vis 分光光度计、10 mm 配套比色皿 × 2、擦镜纸、洗瓶",
            f"① 预热设定：打开 UV-Vis 分光光度计电源预热 15 分钟，设定测定波长为{wl}（当前桌面软件内置为模拟仪器接口，真机实操时严格按此执行）。"
            f"② 比色皿拿取：手指只捏比色皿两侧的「磨砂面」，严禁触碰前后两块透明光面。"
            f"③ 润洗装液：先用待测液润洗比色皿 2 遍，再装入溶液至比色皿高度的 2/3–3/4，轻弹外壁赶走气泡，用擦镜纸沿同一方向轻擦透光面至干爽无指纹。"
            f"④ 校零与顺序测定：先放入空白液（S0）点击「校零 / AutoZero」，再严格按 S1 → S2 → S3 → S4 → S5 → 样品 → 独立核查样 从低浓度到高浓度依次测定{reag}。",
            "每次换测不同浓度溶液前，必须先用新待测液润洗比色皿 2 遍；透光面留有水渍或指纹会直接造成吸光度漂移。",
            "空白校零归零稳定、标准曲线 S0–S5 线性良好，样品吸光度落在校准量程内。",
            fill_guide="【固定仪器接口】UV-Vis 始终由模拟仪器接口自动读数，确认配液完成即可点下一步运行",
        )

    # ── 7. Atomic Smart Color Primitives ──
    if has_color:
        add(
            "measure",
            "Smart Color 手机同框摆放与拍照分析",
            "比色管/多孔板、白纸背景、均匀台灯光源、智能手机",
            "① 在桌面铺一张平整白纸，打开柔和均匀的顶灯或台灯（关闭刺眼直射光以防反光）。"
            "② 将空白 S0、标准色系列 S1–S5 与未知样品在同一画面内整齐排成一排或两排。"
            "③ 手机镜头与液面保持垂直正上方约 20–30 cm，轻点屏幕对焦后拍摄清晰照片。"
            "④ 切换到软件左侧「图像快检」，导入照片后点击「自动找框」，软件将自动完成质控打分与最优校准模型选择。",
            "若软件提示某色块「反光过曝」或「偏暗」，稍微调整灯光角度或垫一张白纸柔光后重拍即可。",
            "所有色块绿色质控通过；临界或高于阈值的样品已按提示转入精密仪器复核。",
        )

    # ── 8. Data Recording & Bench Cleanup ──
    add(
        "qc",
        "如实录入原始数据与实验室安全收尾",
        "记录表/电脑、分类废液桶、去离子水洗瓶",
        "① 将本步所有原始称量、定容、滴定净耗或读数如实填入下方表格，点击提交按钮让系统自动计算精密度、回收率与偏差。"
        "② 将废液按酸碱、重金属、有机废液分别倒入对应废液桶，严禁直接倒入下水道。"
        "③ 用清水和去离子水冲洗全部用过的玻璃仪器倒扣沥干，关闭天平/仪器电源，摘除手套并用肥皂洗手。",
        "遇到洒样、漏测或异常值请直接留空或重做该份，绝不能凭感觉编造数字或拿模拟值顶替实测值。",
        "全部数据已保存提交，废液分类处置完毕，电源已关闭。",
    )

    return steps
