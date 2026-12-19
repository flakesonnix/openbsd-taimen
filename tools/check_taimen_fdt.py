#!/usr/bin/env python3
"""Validate taimen FDT attachment/stdout-path (stdlib only). Exit 1 on any FAIL.
Checks: 1 /chosen/stdout-path resolves (alias/absolute); 2 node compatible
qcom,msm-uartdm-v1.4|qcom,msm-uartdm + reg[0]=0xc1b0000; 3 status absent/okay
("ok" accepted: DTBO fragment@106 sets "ok"); 4a /psci method, 4b /memory,
4c /reserved-memory count>0. Usage: check_taimen_fdt.py base.dtb [more...]
or --dtb BASE --overlay DTB. Limitation: NO merge is performed; files are
checked standalone (a DTBO entry alone fails incomplete-root checks) -- pass
a pre-merged ABL/runtime DTB to validate the merged view. Test fixtures are
derived from headers: boot.img v0 page/kernel sizes + FDT totalsize locate
the appended DTB; dtbo dt_table header/entry table gives entry12 offset/size.
"""
import argparse, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:  # reuse repo tools/fdt_check.py tree parser via sibling path import
    from fdt_check import FdtError, _parse_header, _parse_tree
except Exception:  # standalone fallback walker below
    FdtError, _parse_header, _parse_tree = ValueError, None, None
UART_COMPAT = {"qcom,msm-uartdm-v1.4", "qcom,msm-uartdm"}
UART_ADDR, ENABLED = 0xC1B0000, {"okay", "ok"}

def _fallback_tree(data):
    """Minimal FDT walker, used only when sibling fdt_check.py is absent."""
    if len(data) < 40: raise ValueError("truncated FDT header")
    magic,total,off_s,off_str,_r,_v,_l,_c,sz_str,sz_s = struct.unpack_from(">10I",data,0)
    if magic != 0xD00DFEED or total > len(data): raise ValueError("bad magic/totalsize")
    strings,base,end,pos,root,stack = data[off_str:off_str+sz_str],off_s,off_s+sz_s,off_s,None,[]
    while pos + 4 <= end:
        tok = struct.unpack_from(">I",data,pos)[0]; pos += 4
        if tok == 1:
            nul = data.find(b"\x00",pos,end)
            if nul < 0: raise ValueError("unterminated node name")
            node = {"name":data[pos:nul].decode("utf-8","replace"),"props":{},"children":[]}
            pos = base + ((nul+1-base+3) & ~3)
            if stack: stack[-1]["children"].append(node)
            elif root is None: root = node
            stack.append(node)
        elif tok == 2:
            if not stack: raise ValueError("END_NODE without BEGIN_NODE")
            stack.pop()
        elif tok == 3:
            if not stack or pos+8 > end: raise ValueError("truncated PROP")
            ln,noff = struct.unpack_from(">2I",data,pos); e = strings.find(b"\x00",noff)
            if e < 0 or pos+8+ln > end: raise ValueError("bad PROP name/value")
            stack[-1]["props"][strings[noff:e].decode("utf-8","replace")] = data[pos+8:pos+8+ln]
            pos = base + ((pos+8+ln-base+3) & ~3)
        elif tok == 9: break
        elif tok != 4: raise ValueError(f"bad FDT token {tok:#x}")
    if root is None or stack: raise ValueError("truncated FDT tree")
    return root

def _tree(data):
    return _parse_tree(data,_parse_header(data)) if _parse_tree is not None else _fallback_tree(data)

def _s(raw): return raw.split(b"\x00",1)[0].decode("utf-8","replace") if raw else ""
def _sl(raw): return [x.decode("utf-8","replace") for x in raw.split(b"\x00") if x]
def _u32s(raw,what="value"):
    if len(raw) % 4: raise ValueError(f"{what}: length {len(raw)} not multiple of 4")
    return list(struct.unpack(f">{len(raw)//4}I",raw)) if raw else []
def _combine(cells):
    v = 0
    for c in cells: v = (v<<32) | c
    return v
def _child(node,base_name):
    if node is None: return None
    return next((k for k in node["children"] if k["name"].split("@",1)[0]==base_name),None)

def _find_path(root,path):
    node,canon,chain = root,"",[root]
    for part in [p for p in path.split("/") if p]:
        nxt = next((k for k in node["children"] if k["name"]==part),None)
        if nxt is None and "@" not in part:  # allow omitting unit-address
            nxt = next((k for k in node["children"] if k["name"].split("@",1)[0]==part),None)
        if nxt is None: return None,path,chain
        node,canon = nxt,canon+"/"+nxt["name"]; chain.append(nxt)
    return node,canon or "/",chain

def _resolve(root,raw):
    target,detail = raw.split(":",1)[0].strip(), f'"{raw}"'  # drop :115200n8 params
    anode = _child(root,"aliases")
    aliases = {k:_s(v) for k,v in anode["props"].items() if k not in ("phandle","linux,phandle")} if anode else {}
    seen = set()
    for _ in range(16):
        if target.startswith("/aliases/"): target = target[len("/aliases/"):]; continue
        if target.startswith("/") or target not in aliases or target in seen: break
        seen.add(target); nxt = aliases[target].split(":",1)[0].strip()
        detail += f' via alias {target}="{nxt}"'; target = nxt
    if not target.startswith("/"): return None,target,[],detail+" (not absolute path/alias)"
    node,canon,chain = _find_path(root,target)
    return node,canon,chain,detail

def _cells_of(chain,prop,default=1):
    for node in reversed(chain):  # parent-first search of ancestor chain
        if prop in node["props"]:
            vals = _u32s(node["props"][prop],prop); return vals[0] if vals else default
    return default

def _reg_addrs(node,ancestors):
    if "reg" not in node["props"]: return []
    cells,out = _u32s(node["props"]["reg"],"reg"),[]
    for chain in (ancestors,ancestors+[node]):  # proper parent cells, then node's own
        n = _cells_of(chain,"#address-cells")
        if n and len(cells) >= n and _combine(cells[:n]) not in out: out.append(_combine(cells[:n]))
    return out

def _ranges(node,ancestors):
    if "reg" not in node["props"]: return []
    a,s = _cells_of(ancestors,"#address-cells"),_cells_of(ancestors,"#size-cells")
    cells,stride = _u32s(node["props"]["reg"],"reg"),a+s
    if not stride or len(cells) % stride: raise ValueError(f"reg cells {len(cells)} not multiple of {stride}")
    return [(_combine(cells[i:i+a]),_combine(cells[i+a:i+stride])) for i in range(0,len(cells),stride)]

def check_file(path,label=None):
    fails = 0; print(f"== {label + ': ' if label else ''}{path}")
    def verdict(ok,text):
        nonlocal fails; print(f"{'PASS' if ok else 'FAIL'} {text}"); fails += 0 if ok else 1
    try:
        with open(path,"rb") as fh: root = _tree(fh.read())
    except (OSError,ValueError,struct.error) as exc:
        verdict(False,f"parse: cannot read/parse DTB: {exc}")
        print(f"RESULT {path}: FAIL ({fails} FAIL)"); return fails
    if _child(root,"chosen") is None and any(c["name"].startswith("fragment@") for c in root["children"]):
        print("INFO standalone overlay DTB (fragment@*): incomplete as base DTB "
              "(missing /chosen,/psci,/memory,/reserved-memory); must be merged onto base (DTBO/ABL)")
    chosen = _child(root,"chosen")
    raw = _s(chosen["props"]["stdout-path"]) if chosen is not None and "stdout-path" in chosen["props"] else None
    node,canon,chain,detail = (None,None,[],"")
    if raw: node,canon,chain,detail = _resolve(root,raw)
    if raw and node is not None:
        verdict(True,f'1 /chosen stdout-path present: stdout-path={raw!r} {detail} -> {canon}')
    elif raw: verdict(False,f'1 /chosen stdout-path present: stdout-path={raw!r} {detail} '
                             f'unresolved (target {canon!r} not found)')
    else: verdict(False,"1 /chosen stdout-path present: missing (/chosen/stdout-path absent)")
    if node is None: verdict(False,"2 uartdm compatible/reg: no resolved node")
    else:
        compat = _sl(node["props"].get("compatible",b""))
        try: addrs,reg_err = _reg_addrs(node,chain[:-1]),""
        except ValueError as exc: addrs,reg_err = [],str(exc)
        addr_s = ", ".join(hex(a) for a in addrs) or reg_err or "<no reg>"
        ok = bool(set(compat) & UART_COMPAT) and UART_ADDR in addrs
        verdict(ok,f"2 uartdm compatible/reg: compatible={compat} reg[0] addr={addr_s} "
                    f"(require ['qcom,msm-uartdm','qcom,msm-uartdm-v1.4'] and 0xc1b0000) node={canon}")
    if node is None: verdict(False,"3 uart status: no resolved node")
    else:
        st = _s(node["props"]["status"]) if "status" in node["props"] else None
        if st is None: verdict(True,f"3 uart status: status absent (enabled by default) node={canon}")
        elif st in ENABLED:
            extra = ' (DTBO fragment@106/frag106 sets "ok")' if st == "ok" else ""
            verdict(True,f'3 uart status: status="{st}" (enabled){extra} node={canon}')
        else: verdict(False,f'3 uart status: status="{st}" node={canon} '
                             f'(DTBO must enable: fragment@106/frag106 __overlay__ sets status="ok" '
                             f"on uartblsp2dm1={canon} in merged runtime)")
    psci = _child(root,"psci")
    method = _s(psci["props"]["method"]) if psci is not None and "method" in psci["props"] else None
    pcompat = _sl(psci["props"].get("compatible",b"")) if psci else []
    verdict(bool(method),f"4a /psci method present: method={method!r} compatible={pcompat}")
    mem = _child(root,"memory")
    if mem is None: verdict(False,"4b /memory present: /memory absent")
    else:
        try: ranges = _ranges(mem,[root])
        except ValueError as exc: verdict(False,f"4b /memory present: reg malformed: {exc}")
        else:
            reg_s = ", ".join(f"{hex(a)}/{hex(s)}" for a,s in ranges) or "<absent/empty>"
            note = (" (note: shipped 0x0/0x0 = ABL patches /memory/reg at runtime; "
                    "merged runtime must carry real RAM range)") if ranges and all(a==0 and s==0 for a,s in ranges) else ""
            verdict(True,f"4b /memory present: reg=[{reg_s}]{note}")
    rmem = _child(root,"reserved-memory"); count = len(rmem["children"]) if rmem is not None else 0
    verdict(count > 0,f"4c /reserved-memory count>0: count={count}")
    print(f"RESULT {path}: {'PASS' if fails==0 else 'FAIL'} ({fails} FAIL)"); return fails

def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Validate taimen DTB stdout-path/uartdm/psci/memory.",
        epilog="Limitation: no overlay merge performed; --dtb/--overlay and multiple "
               "positionals checked separately. Pass a pre-merged DTB to validate merged/ABL view.")
    ap.add_argument("files",nargs="*",help="DTB file(s), checked separately")
    ap.add_argument("--dtb",action="append",default=[],metavar="BASE",help="base DTB (no merge)")
    ap.add_argument("--overlay",action="append",default=[],metavar="DTB",help="DTBO entry/overlay DTB (no merge)")
    args = ap.parse_args(argv)
    items = [(f,None) for f in args.files]+[(f,"base") for f in args.dtb]+[(f,"overlay") for f in args.overlay]
    if not items: ap.error("no DTB file given")
    if args.dtb or args.overlay: print("NOTE: --dtb/--overlay checked separately (no merge performed); "
                                       "pass a pre-merged DTB file for the merged view")
    fails = sum(check_file(p,label) for p,label in items)
    print(f"OVERALL: {'PASS' if fails==0 else 'FAIL'} ({fails} FAIL)"); return 1 if fails else 0

if __name__ == "__main__": raise SystemExit(main())
