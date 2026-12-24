#!/usr/bin/env python3
"""扫出源码里直接读写「SE/AE 布局敏感成员」的位置，辅助判断是否出单 DLL。

⚠ 适用边界（2026-11-20 官方源码核对后修订）：
下面这些偏移分叉是【老 upstream CommonLibSSE】的事实；NG v3.6.0 没有
SKYRIM_SUPPORT_AE 宏（0 命中），TES::worldSpace 固定 0x140，且库 CMake 会自动
PUBLIC 传播 ENABLE_SKYRIM_AE=1，让 TESObjectCELL 跳过内联成员、走 GetRuntimeData()
运行期选偏移。因此 NG 工程里命中本脚本 ≠ 必须双构建：先看代码是否已用库的
GetRuntimeData()/访问器（NG 下这些是安全的）。完整判定流程见 SKILL.md §3.3。

本脚本保留的价值：
  - 维护老 upstream CommonLibSSE 工程时，命中项就是真实的崩溃风险点；
  - 在 NG 工程里，命中项提示"这里没走访问器、值得人工复核"。

    TES                 worldSpace 在老库 SE 0x140 / AE 0x148（NG 固定 0x140）
    CombatController    aimControllerLock 只在老库 AE，0xD8 vs 0xE0
    ControlMap          gamePadMapType 等尾部成员，0x128 vs 0x130（老库）
    InterfaceStrings    缺 marketplaceMenu，其后 BSFixedString 后移 8（老库）
    UserEvents          kMarketplace 只在老库 AE，其后枚举值 +1
    BGSSaveLoadManager  两处成员分叉（老库）

用法:
    python audit_single_dll.py <源码目录> [更多目录...]
    python audit_single_dll.py src --strict     # 有任何 WARN 也判不通过
    python audit_single_dll.py src --json

退出码: 0 = 未命中/可考虑单 DLL（NG 下仍需按 SKILL.md §3.3 复核）
        1 = 命中（老库必须双构建；NG 下需人工确认是否走访问器）
        2 = 参数错误
"""
from __future__ import annotations

import json
import os
import re
import sys

EXTS = (".cpp", ".cc", ".cxx", ".h", ".hpp", ".hxx", ".inl")

# (正则, 级别, 说明)
CHECKS = [
    # ---- TES：worldSpace 与所有会走 sky cell 的接口
    (r"\bworldSpace\b", "ERROR", "TES::worldSpace 裸成员（老库 SE 0x140 / AE 0x148；NG 固定 0x140、无分叉，NG 下此项可忽略）"),
    (r"\bForEachReferenceInRange\b", "ERROR", "内部走 GetSkyCell，会读 worldSpace"),
    (r"\bGetSkyCell\b", "ERROR", "同上"),
    (r"\bGetLandTexture\b", "ERROR", "TES 内部成员，受布局分叉影响"),
    (r"\bGetLandHeight\b", "ERROR", "同上"),
    (r"->\s*GetCell\s*\(", "ERROR", "TES::GetCell 走 sky cell 路径"),

    # ---- CombatController
    (r"\bCombatController\b", "ERROR", "整个类 0xD8/0xE0 分叉"),
    (r"\baimControllerLock\b", "ERROR", "只在 AE 存在的成员"),
    (r"\b(current|previous)AimController\b", "ERROR", "0x68 之后成员，AE 全体 +8"),
    (r"\b(current|previous)TargetSelector\b", "ERROR", "同上"),
    (r"\bcurrentArea\b", "ERROR", "同上"),

    # ---- ControlMap / InterfaceStrings / UserEvents / BGSSaveLoadManager
    (r"\bgamePadMapType\b", "ERROR", "ControlMap 尾部成员，0x128/0x130 分叉"),
    (r"\bmarketplaceMenu\b", "ERROR", "只在 AE 存在，其后 BSFixedString 全部后移 8"),
    (r"\bkMarketplace\b", "ERROR", "只在 AE 存在，其后枚举值 +1"),

    # ---- 直接对分叉类取尺寸（一定会错）
    (r"sizeof\s*\(\s*(TES|CombatController|ControlMap|InterfaceStrings|BGSSaveLoadManager)\s*\)",
     "ERROR", "这些类型 SE/AE 尺寸不同，不能用 sizeof"),

    # ---- 有风险但要看具体成员：先告警
    (r"\bInterfaceStrings\b", "WARN", "0x1A0 之后的字符串成员在 AE 上偏移 +8"),
    (r"\bUserEvents::", "WARN", "枚举值在 AE 上 kMarketplace 之后整体 +1"),
    (r"\bBGSSaveLoadManager\b", "WARN", "两处成员分叉"),
    (r"\bControlMap\b", "WARN", "尾部成员在 AE 上偏移不同"),
]

COMMENT_OR_STRING = re.compile(
    r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'", re.S)


def strip(text: str) -> str:
    """去掉注释与字符串字面量，保留行号（用等长空格替换）。"""
    def repl(m):
        s = m.group(0)
        return "".join("\n" if c == "\n" else " " for c in s)
    return COMMENT_OR_STRING.sub(repl, text)


def scan(dirs):
    hits = []
    files = 0
    for root_dir in dirs:
        if os.path.isfile(root_dir):
            walk = [(os.path.dirname(root_dir), [], [os.path.basename(root_dir)])]
        else:
            walk = os.walk(root_dir)
        for base, _sub, names in walk:
            for n in names:
                if not n.lower().endswith(EXTS):
                    continue
                p = os.path.join(base, n)
                files += 1
                try:
                    raw = open(p, "r", encoding="utf-8", errors="replace").read()
                except OSError:
                    continue
                code = strip(raw)
                for pat, level, why in CHECKS:
                    for m in re.finditer(pat, code):
                        line = code.count("\n", 0, m.start()) + 1
                        try:
                            shown = os.path.relpath(p)
                        except ValueError:
                            shown = p          # 跨盘符时 relpath 会抛，直接用绝对路径
                        hits.append({
                            "file": shown, "line": line,
                            "level": level, "match": m.group(0).strip(),
                            "why": why,
                        })
    return files, hits


def main(argv):
    as_json = "--json" in argv
    strict = "--strict" in argv
    dirs = [a for a in argv[1:] if not a.startswith("-")]
    if not dirs:
        print(__doc__)
        return 2

    files, hits = scan(dirs)
    errors = [h for h in hits if h["level"] == "ERROR"]
    warns = [h for h in hits if h["level"] == "WARN"]
    blocked = bool(errors) or (strict and bool(warns))

    if as_json:
        print(json.dumps({"files": files, "errors": errors, "warnings": warns,
                          "safe_for_single_dll": not blocked},
                         ensure_ascii=False, indent=1))
    else:
        print(f"扫描 {files} 个源文件")
        for h in errors + warns:
            tag = "错误" if h["level"] == "ERROR" else "警告"
            print(f"  [{tag}] {h['file']}:{h['line']}  {h['match']}")
            print(f"         {h['why']}")
        print("-" * 60)
        if not blocked:
            print("结论: 未命中布局分叉成员 —— NG 工程按 SKILL.md §3.3 可出单 DLL")
            print("      （三个运行时全开，宏由库自动传播，插件侧不定义任何布局宏）")
            if warns and not strict:
                print("      注意有 WARN 项：只是没用 --strict 才放行，发版前人工确认。")
        else:
            print("结论: 命中布局敏感成员，需人工复核（NG ≠ 必须双构建）。")
            print("      1) NG：确认这些调用是否已走 GetRuntimeData()/访问器；")
            print("         已经是 → 安全，可按 SKILL.md §3.3 出单 DLL；")
            print("         没走   → 改成访问器，或出双份（SKILL.md §3.3 步骤 4）。")
            print("      2) 老 upstream CommonLibSSE：必须出双份，见 SKILL.md §3.4 参数表。")
    return 0 if not blocked else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
