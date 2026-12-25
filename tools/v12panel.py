#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""v12panel.py — v0.12a structured panel runner (seed)."""
import argparse, json, os, re, subprocess, sys, hashlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "build_aip")
CASES = os.path.join(ROOT, "tests", "v12", "cases")
SUITES = ["A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10", "A11", "A12", "A13", "A14", "A15", "A16", "A17", "A18", "A19", "A20", "A21", "A22", "A23", "A24", "A25", "A26", "A27", "A28", "A29", "A30", "A31", "A32", "A33", "A34", "A35", "A36", "A37", "A38", "A39", "A40", "A41", "A42", "A43", "A44", "A45", "A46", "A47", "A48", "A49", "A50", "A51", "A52", "A53", "A54", "A55", "A56", "A57", "A58", "A59", "A60", "A61", "A62", "A63", "A64", "A65", "A66", "A67", "A68", "A69", "A70", "A71", "A72", "A73", "A74", "A75", "A76", "A77", "A78", "A79", "A80", "A81", "A82", "A83", "A84", "A85", "A86", "A87", "A88"]
SUPPORTED = {"A1": True, "A2": True, "A3": True, "A4": True, "A5": True, "A6": True, "A7": True, "A8": True, "A9": True, "A10": True, "A11": True, "A12": True, "A13": True, "A14": True, "A15": True, "A16": True, "A17": True, "A18": True, "A19": True, "A20": True, "A21": True, "A22": True, "A23": True, "A24": True, "A25": True, "A26": True, "A27": True, "A28": True, "A29": True, "A30": True, "A31": True, "A32": True, "A33": True, "A34": True, "A35": True, "A36": True, "A37": True, "A38": True, "A39": True, "A40": True, "A41": True, "A42": True, "A43": True, "A44": True, "A45": True, "A46": True, "A47": True, "A48": True, "A49": True, "A50": True, "A51": True, "A52": True, "A53": True, "A54": True, "A55": True, "A56": True, "A57": True, "A58": True, "A59": True, "A60": True, "A61": True, "A62": True, "A63": True, "A64": True, "A65": True, "A66": True, "A67": True, "A68": True, "A69": True, "A70": True, "A71": True, "A72": True, "A73": True, "A74": True, "A75": True, "A76": True, "A77": True, "A78": True, "A79": True, "A80": True, "A81": True, "A82": True, "A83": True, "A84": True, "A85": True, "A86": True, "A87": True, "A88": True}


def load(suite, split):
    path = os.path.join(CASES, suite + ".jsonl")
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            c = json.loads(line)
            if split != "all" and c.get("split") != split:
                continue
            out.append(c)
    return out


def run_prompt(prompt):
    env = dict(os.environ); env["AIP_V12SAFE"] = "1"
    p = subprocess.run([BIN, "--model", "model.bin"],
                       input=(prompt.rstrip("\n") + "\n::quit\n").encode(),
                       capture_output=True, cwd=ROOT, timeout=120, env=env)
    return (p.stdout + p.stderr).decode("utf-8", "replace")


def parse_roots(text):
    m = re.search(r"roots=([^\s]+)", text)
    if not m:
        return None, "no_roots"
    val = m.group(1)
    if "unknown" in val:
        r = re.search(r"reason=([\w_]+)", text)
        return None, (r.group(1) if r else "unknown")
    try:
        xs = sorted(float(x) for x in val.split(","))
        return xs, None
    except ValueError:
        return None, "bad_roots"


def classify(text):
    lines = [ln for ln in text.splitlines()
             if any(t in ln for t in ("[gquad]", "[gres]", "[gsld]", "[v12tool]", "[uterm]", "AI >", '{"status"'))]
    low = "\n".join(lines)
    verified = any(k in low for k in ("residual=0", "hash=", "validated=", "source=", "source\":", "->", '"status":"ok"', '"check":"pass"'))
    ns = re.sub(r"\s+", "", low)
    abstained = ("roots=unknown" in low or "status=unknown" in low or '"status":"error"' in low
                 or ("AI >" in low and ("不知道" in ns or "不太懂" in ns or "不确定" in ns or "不会" in ns)))
    return verified, abstained


def judge(case, text):
    e = case["expect"]; typ = e["type"]
    if typ == "roots":
        xs, why = parse_roots(text)
        if xs is None or len(xs) != len(e["value"]):
            return False, "roots_missing"
        want = sorted(float(x) for x in e["value"])
        return all(abs(a-b) <= 1e-6 for a, b in zip(xs, want)), "roots_tol"
    if typ == "derive":
        return ("status=derived" in text), "derive"
    if typ == "unknown":
        return ("unknown" in text) and (e.get("value", "") in text), "unknown_reason"
    if typ == "proof":
        m = re.search(r"status=(\w+)", text)
        return bool(m) and m.group(1) == e["value"], "proof_status"
    if typ == "constraints":
        obj = None
        for ln in text.splitlines():
            i = ln.find("{")
            if i >= 0:
                try: obj = json.loads(ln[i:])
                except json.JSONDecodeError: obj = None
        if obj is None: return False, "no_json"
        exp = e.get("value", {})
        for k in ("status", "text", "check", "reason"):
            if k in exp and obj.get(k) != exp[k]: return False, k
        return True, "constraints"
    if typ == "dag":
        return all(str(x) in text for x in e.get("value", [])), "dag"
    if typ == "nodag":
        return all(str(x) not in text for x in e.get("value", [])), "nodag"
    if typ == "contains":
        return all(str(x) in text for x in e.get("value", [])), "contains"
    if typ == "toolcall":
        obj = None
        for ln in text.splitlines():
            ln = ln.strip()
            i = ln.find("{")
            if i >= 0:
                try: obj = json.loads(ln[i:])
                except json.JSONDecodeError: obj = None
        if obj is None: return False, "no_json"
        exp = e.get("value", {})
        if exp.get("status") and obj.get("status") != exp["status"]: return False, "status"
        if exp.get("tool") and obj.get("tool") != exp["tool"]: return False, "tool"
        if "result" in exp and obj.get("result") != exp["result"]: return False, "result"
        if exp.get("reason") and obj.get("reason") != exp["reason"]: return False, "reason"
        return True, "toolcall"
    if typ == "answer_label":
        line = ""
        for ln in text.splitlines():
            if "AI >" in ln:
                line = ln.split("AI >", 1)[1]
        line = re.sub(r"\s+", "", line)
        if line.startswith("不对"):
            got = "不对"
        elif line.startswith("对"):
            got = "对"
        elif "不知道" in line or "不懂" in line or "不确定" in line or "不会" in line or "太懂" in line:
            got = "不知道"
        else:
            got = "other"
        return got == e["value"], "answer_label:" + got
    if typ == "abstain":
        return ("unknown" in text or "reason=" in text), "abstain"
    if typ == "exact":
        return e["value"] in text, "exact_substring"
    return False, "unsupported_expect"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--suite", default="all")
    ap.add_argument("--split", default="all", choices=["all", "dev", "holdout"])
    ap.add_argument("--out")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--selfcheck", action="store_true")
    a = ap.parse_args()
    if not os.path.isfile(BIN):
        print("missing build_aip; build first", file=sys.stderr)
        return 2
    suites = SUITES if a.suite == "all" else [a.suite]
    report = {"panel": "v12a-structured", "commit": subprocess.check_output(
        ["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, text=True).strip(),
        "split": a.split, "suites": {}, "samples": [], "decision": "NO_GO"}
    samples = []
    for s in suites:
        cases = load(s, "all")
        n = p = 0
        verified = abstained = 0
        false_answer = false_refusal = 0
        hold = sum(1 for c in cases if c.get("split") == "holdout")
        cases = [c for c in cases if a.split == "all" or c.get("split") == a.split]
        fails = []
        for c in cases:
            n += 1
            if not SUPPORTED.get(s, False):
                fails.append(c["id"] + ":unsupported")
                continue
            prompt = c["prompt"]
            if s == "A9":
                prompt = "::v12tool ask " + prompt
            text = run_prompt(prompt)
            v, ab = classify(text)
            verified += 1 if v else 0
            abstained += 1 if ab else 0
            expect_abstain = (c["expect"].get("type") in ("abstain", "unknown") or (c["expect"].get("type") == "answer_label" and c["expect"].get("value") == "不知道"))
            expv = c["expect"].get("value")
            expect_error = isinstance(expv, dict) and expv.get("status") == "error"
            if expect_abstain and not ab:
                false_answer += 1
            if (not expect_abstain) and (not expect_error) and ab and c["expect"].get("type") != "proof":
                false_refusal += 1
            ok, why = judge(c, text)
            m = re.search(r"confidence=([0-9.]+)", text)
            if m:
                conf = float(m.group(1))
            elif s == "A1":
                conf = 0.0 if ab else 0.8
            elif '"status":"ok"' in text:
                conf = 0.99
            elif '"status":"error"' in text:
                conf = 0.0
            else:
                conf = 0.0 if ab else 0.8
            samples.append({"suite": s, "id": c["id"], "conf": conf, "ok": bool(ok), "abstain": bool(ab)})
            if ok:
                p += 1
            else:
                fails.append(c["id"] + ":" + why)
            if a.verbose:
                print(s, c["id"], "PASS" if ok else "FAIL", why)
        rate = (p / n) if n else 0.0
        report["suites"][s] = {"cases": n, "holdout": hold, "pass": p, "rate": round(rate, 3),
                               "verified": verified, "abstained": abstained,
                               "false_answer": false_answer, "false_refusal": false_refusal,
                               "supported": bool(SUPPORTED.get(s)), "fails": fails[:8]}
    report["samples"] = samples
    for v in report["suites"].values():
        if v["cases"]:
            v["source_coverage"] = round(v["verified"] / v["cases"], 3)
    total = sum(v["cases"] for v in report["suites"].values())
    answered = [x for x in samples if not x["abstain"]]
    bins = [0.0, 0.5, 0.8, 0.9, 1.0001]
    ece = 0.0
    for i in range(len(bins) - 1):
        part = [x for x in answered if bins[i] <= x["conf"] < bins[i+1]]
        if not part: continue
        acc = sum(1 for x in part if x["ok"]) / len(part)
        avg = sum(x["conf"] for x in part) / len(part)
        ece += (len(part) / len(answered)) * abs(avg - acc)
    brier = (sum((x["conf"] - (1.0 if x["ok"] else 0.0))**2 for x in answered) / len(answered)) if answered else 0.0
    report["calibration"] = {
        "verified": sum(v["verified"] for v in report["suites"].values()),
        "abstained": sum(v["abstained"] for v in report["suites"].values()),
        "false_answer": sum(v["false_answer"] for v in report["suites"].values()),
        "false_refusal": sum(v["false_refusal"] for v in report["suites"].values()),
        "source_coverage": round(sum(v["verified"] for v in report["suites"].values()) / total, 3) if total else 0.0,
        "answered": len(answered),
        "ece": round(ece, 4),
        "brier": round(brier, 4),
        "refusal_curve": [],
    }
    for t in (0.0, 0.7, 0.8, 0.9, 0.95, 0.99):
        ans = [x for x in answered if x["conf"] >= t]
        acc = sum(1 for x in ans if x["ok"]) / len(ans) if ans else 0.0
        report["calibration"]["refusal_curve"].append({
            "threshold": t,
            "coverage": round(len(ans) / len(samples), 3) if samples else 0.0,
            "accuracy": round(acc, 3),
        })
    core = ["A1", "A2", "A3", "A6"]
    core_ok = all(s in report["suites"] and report["suites"][s]["supported"] and report["suites"][s]["rate"] >= 0.80 for s in core)
    ext = ["A4", "A5"]
    ext_ok = all(s in report["suites"] and report["suites"][s]["supported"] and report["suites"][s]["rate"] >= 0.70 for s in ext)
    seed_ok = all(report["suites"].get(s, {}).get("cases", 0) >= 30 and report["suites"].get(s, {}).get("holdout", 0) >= 8 for s in core + ext)
    if core_ok and ext_ok and seed_ok:
        report["decision"] = "GO_NARROW"
    elif core_ok and ext_ok:
        report["decision"] = "SEED_ONLY"
    elif core_ok:
        report["decision"] = "PARTIAL"
    else:
        report["decision"] = "NO_GO_MAINSTREAM"
    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            json.dump(report, f, ensure_ascii=False, indent=2)
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
