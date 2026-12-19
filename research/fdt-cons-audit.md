# Audit: fdt_find_cons() return value vs stdout_node (OpenBSD 8.0 arm64)

Trigger: C.6 H1 fix cast `void*`→`int` for `stdout_node`. Question was
whether the return value is a real 64-bit pointer (cast truncates) or an
encoded handle (cast recovers it). Verdict: **neither — the assignment
itself was wrong.**

## Source evidence (8.0 sys/arch/arm64/arm64/machdep.c:140-185, include/fdt.h:37-41)

- `extern int stdout_node;` — an OF device handle (int), set only on a
  compatible-node match inside `fdt_find_cons()`:
  `stdout_node = OF_finddevice(stdout); return (node);`
- Return value `node` is the fdt.c-internal node pointer from
  `fdt_find_node()` (kernel VA in the mapped FDT), used by callers only
  for `fdt_get_reg()`/NULL checks (cf. `qcuartdm_init_cons()`).
- `fa_node` (attach args) is the same int OF-handle space, so
  `fa_node == stdout_node` is the correct console test without touching
  the return value.

## Consequence

`(int)(uintptr_t)node_ptr` would store truncated pointer bits as a fake
handle — console detection in attach() would never match (fallback dead
again, silently). Correct H1 fix: call `fdt_find_cons()` for its
side effect and use the return purely as success flag:

```c
if (stdout_node == 0 &&
    fdt_find_cons("qcom,msm-uartdm-v1.4") == NULL)
	(void)fdt_find_cons("qcom,msm-uartdm");
/* stdout_node now set iff either compatible matched. */
```

Applied in `kernel/qcuartdm.c` (+ regenerated
`patches/0001-qcuartdm-driver.patch`); re-verified by VM rebuild
(qcuartdm_fdt.o) — see Phase C.7 notes in `docs/boot-shim.md`.
Note second call is safe: on mismatch `fdt_find_cons` leaves
`stdout_node` untouched (still 0), on match of the fallback it sets it.
