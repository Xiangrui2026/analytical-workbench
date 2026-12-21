"""Budgeted follow-up design. The policy sees QC and probe outcomes only.

These likelihoods form a declared synthetic prior, not estimates from a real
instrument. Keeping intervention outcomes separate permits misspecification tests.
"""
from __future__ import annotations
import math
from instruments import stream, fault
from protocol import ACTIONS, LABEL, TIT, channels

HYPOTHESES = dict(stock="共享标液偏差", matrix="基质抑制", drift="基线漂移",
                  lag="混匀或传感滞后", interferent="共存物交叉响应", other="模型外 / 证据不足")
# Conditional probability that at least one check of this type failed in the panel.
# Values are scenario assumptions. Evidence updates use categories, never counts of
# technical replicates as independent faults.
EVIDENCE = {
    "refPct": (.94,.06,.6,.44,.05,.35),
    "recPct": (.83,.97,.5,.83,.06,.38),
    "baseline": (.03,.03,.96,.03,.05,.2),
    "negative": (.01,.02,.05,.02,.99,.13),
    "end": (.02,.04,.12,.45,.06,.3),
    "assigned": (.9,.92,.58,.74,.85,.8),
}
# test id, name, time-cost units, positive probabilities in HYPOTHESES order
PROBES = [
    ("stock", "换源标准交叉标定", 3, (.98,.03,.09,.04,.02,.18)),
    ("dilute", "等响应稀释与基质对照", 3, (.04,.96,.14,.13,.58,.20)),
    ("baseline", "前后基线回测", 2, (.02,.02,.98,.06,.03,.18)),
    ("wait", "同份样延长稳定窗口", 2, (.02,.03,.13,.98,.04,.17)),
    ("orthogonal", "独立原理的选择性挑战", 5, (.03,.12,.07,.04,.98,.35)),
    ("standard", "跨通道标准核查", 2, (.92,.08,.82,.08,.08,.29)),
]


def normalize(p):
    total=sum(p)
    return [x/total for x in p]


def update(p, likelihood, positive):
    return normalize([a*(v if positive else 1-v) for a,v in zip(p,likelihood)])


def entropy(p):
    return -sum(x*math.log2(x) for x in p if x>0)


def gain(p, probs):
    pos=sum(a*b for a,b in zip(p,probs))
    return max(0.,entropy(p)-pos*entropy(update(p,probs,True))-(1-pos)*entropy(update(p,probs,False)))


def evidence_from(runs):
    checks = [q for r in runs for q in r["qc"]]
    categories = {}
    for q in checks:
        key = {"return":"baseline","blank":"baseline"}.get(q["kind"],q["kind"])
        if key in EVIDENCE:
            categories[key] = categories.get(key,False) or not q["ok"]
    return categories


def posterior(evidence, observations):
    p = [.155]*5+[.225]
    for key, positive in evidence.items():
        p = update(p,EVIDENCE[key],positive)
    for obs in observations:
        probe=next(r for r in PROBES if r[0]==obs["id"])
        p=update(p,probe[-1],obs["positive"])
    return p


def propose(evidence, observations, budget, policy="adaptive"):
    p=posterior(evidence,observations)
    used={obs["id"] for obs in observations}
    left=budget-sum(obs["cost"] for obs in observations)
    choices=[dict(id=key,name=name,cost=cost,gain=gain(p,probs),utility=gain(p,probs)/cost)
             for key,name,cost,probs in PROBES if key not in used and cost<=left]
    if policy=="adaptive":
        choices.sort(key=lambda x:-x["utility"])
    ranks=sorted([dict(id=k,name=name,p=v) for (k,name),v in zip(HYPOTHESES.items(),p)],key=lambda t:-t["p"])
    top=ranks[0]
    # Require an actual positive confirmatory discriminator as well as a high posterior.
    # Absence of evidence alone never authorizes an intervention.
    confirm=dict(stock="stock",matrix="dilute",lag="wait",drift="baseline",interferent="orthogonal")
    target=confirm.get(top["id"])
    confirmed=any(o["id"]==target and o["positive"] for o in observations)
    if policy=="adaptive" and target and top["p"]>=.72:
        choices.sort(key=lambda t:t["id"]!=target)
    action=top["id"] if top["p"]>=.88 and confirmed and top["id"] in ACTIONS else ""
    return dict(ranks=ranks,choices=choices,remaining=left,action=action,
                label=ACTIONS.get(action,"证据不足，暂缓修改"),history=observations)


def virtual_probe(c, stage, test, shift=False):
    """A separate simulator, never passed to propose(). Does not copy the truth label.

    Returns a noisy normalized differential signal. OOD shifts the sensitivity
    and introduces off-target responses, without changing the policy's prior.
    """
    rng = stream(c,stage,0,"probe/"+test["id"])
    responses = {
        "stock": {"stock":1., "drift":.18},
        "dilute": {"matrix":.98, "lag":.2, "interferent":.57},
        "baseline": {"drift":.95, "lag":.1},
        "wait": {"lag":1., "drift":.20},
        "orthogonal": {"interferent":.95, "matrix":.18},
        "standard": {"stock":.9, "drift":.83, "lag":.15},
    }
    effect = sum(v for k,v in responses[test["id"]].items() if fault(c,stage,k) and k not in c["actions"])
    signal=effect*(.73 if shift else 1.)+rng.gauss(.08 if shift else .04,.32 if shift else .21)
    return test | dict(signal=signal,positive=signal>.5,origin="SIMULATED")


def diagnose(c,runs,policy="adaptive",shift=False):
    stage=runs[0]["stage"]
    failures=[q for r in runs for q in r["qc"] if not q["ok"]]
    evidence=evidence_from(runs)
    history=[]
    while True:
        proposal=propose(evidence,history,c["budget"],policy)
        if not failures or proposal["action"] or not proposal["choices"]:
            break
        history.append(virtual_probe(c,stage,proposal["choices"][0],shift))
    affected={q["branch"] for q in failures}
    if proposal["action"]=="stock":
        affected.update(channels(c))
    if affected.intersection({"ca","total"}):
        affected.add("mg")
    if not failures or proposal["action"] in c["actions"]:
        proposal["action"]=""
        proposal["label"]="核查重复性、体积与原始记录，需人工复核"
    return proposal | dict(evidence=evidence, affected=[LABEL[k] for k in sorted(affected)],
                           cost=c["budget"]-proposal["remaining"],policy=policy)


def graph(c):
    # Directed dependencies used for impact tracing and the review display.
    edges=[]
    for b in channels(c):
        input_label=("NaOH" if b=="acid" else "EDTA") if b in TIT else LABEL[b]+" 工作液"
        node=LABEL[b]
        device="滴定仪" if b in TIT else "UV-Vis"
        edges.extend([["样品", node+" 分样"],["移液器",input_label],[input_label,node+" 读数"],
                      [device,node+" 读数"],[node+" 分样",node+" 读数"],[node+" 读数",node],[node,"报告"]])
    if "ca" in channels(c):
        edges.extend([["总硬度",LABEL["mg"]],["钙",LABEL["mg"]],[LABEL["mg"],"报告"]])
    return [list(x) for x in dict.fromkeys(tuple(e) for e in edges)]


def impact(edges,node):
    found=[]
    queue=[node]
    while queue:
        key=queue.pop(0)
        for source,dest in edges:
            if source==key and dest not in found:
                found.append(dest)
                queue.append(dest)
    return found
