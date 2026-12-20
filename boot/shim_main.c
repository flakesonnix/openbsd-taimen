/* Freestanding AArch64 boot shim: validate FDT, patch /chosen/bootargs
 * (and stdout-path on the DTB copy in VA-tagged mode), load
 * uncompressed OpenBSD bsd ELF from ramdisk payload, clean D-caches,
 * jump to e_entry with x0=esym, x1=0, x2=dtb_pa (the scratch copy in
 * VA-tagged mode, the original DTB in physical mode).
 * No libc/allocation. */
#include "uart.h"
#define FDT_MAGIC     0xd00dfeedu
#define FDT_BEGIN_NODE 1u
#define FDT_END_NODE   2u
#define FDT_PROP       3u
#define FDT_NOP        4u
#define FDT_END        9u
#define PT_LOAD        1u
#define ELF_HDR_SIZE   64ul
#define PHDR_MIN_SIZE  56ul
#define MAX_PHDR       256ul
#define MAX_DTB_SIZE   (16ul * 1024ul * 1024ul)
/* Volatile byte reads: stop compiler widening to aligned-width loads
 * (FDT/ELF fields can be 4-mod-8; bootloader SCTLR.A state unknown). */
static unsigned long rd32be(volatile const unsigned char *p) {
	return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
	       ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}
static unsigned long rd64be(volatile const unsigned char *p) {
	return (rd32be(p) << 32) | rd32be(p + 4);
}
static unsigned long cells_be(volatile const unsigned char *p,
			      unsigned long n) {
	unsigned long v = 0, i;
	for (i = 0; i < n; i++)
		v = (v << 8) | p[i];
	return v;
}
static int bytes_contain(const unsigned char *h, unsigned long hlen,
			 const char *needle) {
	unsigned long i, j, nlen = 0;
	while (needle[nlen])
		nlen++;
	if (nlen == 0 || hlen < nlen)
		return 0;
	for (i = 0; i + nlen <= hlen; i++) {
		for (j = 0; j < nlen; j++)
			if (h[i + j] != (unsigned char)needle[j])
				break;
		if (j == nlen)
			return 1;
	}
	return 0;
}
static unsigned int rd16le(volatile const unsigned char *p) {
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}
static unsigned long rd32le(volatile const unsigned char *p) {
	return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
	       ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}
static unsigned long rd64le(volatile const unsigned char *p) {
	return rd32le(p) | (rd32le(p + 4) << 32);
}
static unsigned long align_up(unsigned long v, unsigned long a) {
	return (v + (a - 1)) & ~(a - 1);
}

/* Bounded length: returns end-s if no NUL found within [s,end). */
static unsigned long bounded_len(const unsigned char *s,
				  const unsigned char *end) {
	volatile const unsigned char *p = s;
	while (p < end && *p)
		p++;
	return (unsigned long)(p - s);
}
static int str_eq(const unsigned char *s, const char *lit) {
	volatile const unsigned char *v = s;
	unsigned long i = 0;
	while (lit[i]) {
		if (v[i] != (unsigned char)lit[i])
			return 0;
		i++;
	}
	return v[i] == 0;
}
/* Byte-wise; volatile stops compiler turning loop into libcall. */
static void shim_memcpy(void *dst, const void *src, unsigned long n) {
	volatile unsigned char *d = (volatile unsigned char *)dst;
	volatile const unsigned char *s = (volatile const unsigned char *)src;
	while (n--)
		*d++ = *s++;
}
/* Backward copy for overlapping ranges where dst > src. */
static void shim_memcpy_backward(void *dst, const void *src,
				 unsigned long n) {
	volatile unsigned char *d = (volatile unsigned char *)dst;
	volatile const unsigned char *s = (volatile const unsigned char *)src;
	while (n > 0) {
		n--;
		d[n] = s[n];
	}
}
static void shim_memset(void *dst, int c, unsigned long n) {
	volatile unsigned char *d = (volatile unsigned char *)dst;
	while (n--)
		*d++ = (unsigned char)c;
}
static __attribute__((noreturn)) void spin(void) {
	for (;;)
		__asm__ volatile("wfi" ::: "memory");
}
static __attribute__((noreturn)) void die(const char *msg) {
	uart_puts("\r\nERROR: shim: ");
	uart_puts(msg);
	uart_puts("\r\n");
	spin();
}
static __attribute__((noreturn)) void die_overlap(const char *what) {
	uart_puts("\r\nOVERLAP: shim: ");
	uart_puts(what);
	uart_puts("\r\n");
	spin();
}
static void phex(const char *label, unsigned long v) {
	uart_puts(label);
	uart_hex64((unsigned long long)v);
}

/* a0<a1, b0<b1 assumed with no wrap (callers validate ends). */
static int ranges_overlap(unsigned long a0, unsigned long a1,
			  unsigned long b0, unsigned long b1) {
	return a0 < b1 && b0 < a1;
}
/* Clean D-cache to PoC for [start,end) using CTR_EL0 DminLine. */
static void clean_dcache(unsigned long start, unsigned long end) {
	unsigned long ctr, line, addr, n, i, aligned;

	if (end <= start)
		return;
	__asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
	if (((ctr >> 16) & 0xf) <= 7)
		line = 4ul << ((ctr >> 16) & 0xf); /* words -> bytes */
	else
		line = 64ul;
	if (line < 16ul || line > 1024ul)
		line = 64ul;

	aligned = start & ~(line - 1);
	n = (end - aligned + line - 1) / line;
	for (i = 0; i < n; i++) {
		addr = aligned + i * line;
		__asm__ volatile("dc civac, %0" :: "r"(addr) : "memory");
	}
}

/* Real OpenBSD/arm64 ELF has p_paddr == p_vaddr (0xffffff80... VA-tagged).
 * efiboot LOADADDR translates: dst = block_base + (p_paddr & 0x7fffffffff).
 * Physical ELF payloads (QEMU test) keep p_paddr verbatim. */
static unsigned long load_dst(unsigned long p_paddr,
			      unsigned long block_base)
{
	if ((p_paddr >> 48) != 0)
		return block_base + (p_paddr & 0x7ffffffffful);
	return p_paddr;
}

void shim_main(unsigned long dtb_pa)
{
	/* OpenBSD bootargs format is "<path> -<flags>" (first token is the
	 * kernel path, skipped by process_kernel_args); a Linux console=
	 * string would be misparsed. "bsd" alone is the minimal value. */
	static const char bootargs_new[] = "bsd";
	static const char stdout_path_new[] = "serial0";
	unsigned char *dtb;
	unsigned long totalsize, version;
	unsigned long off_struct, off_strings, size_struct, size_strings;
	unsigned long struct_end_rel, strings_end_rel;
	unsigned long pos, initrd_start = 0, initrd_end = 0;
	unsigned char *bootargs_val = 0, *stdout_val = 0;
	unsigned long bootargs_len = 0, stdout_len = 0;
	int have_start = 0, have_end = 0, have_bootargs = 0, have_stdout = 0;
	int depth = -1, chosen_depth = -1, in_chosen = 0;
	unsigned long i;
	/* C.11: memory-map aware placement + GCC poke inputs. */
	unsigned long addr_cells = 2, size_cells = 1;
	unsigned long mem_addr[8], mem_size[8];
	int mem_count = 0;
	unsigned long resv_addr[32], resv_size[32];
	int resv_count = 0;
	int memory_depth = -1, resv_cont_depth = -1, resv_child_depth = -1;
	int cur_resv_nomap = 0, cur_resv_reg = 0, cur_resv_ramoops = 0;
	int cur_resv_splash = 0;
	unsigned long ramoops_addr = 0, splash_addr = 0, splash_size = 0;
	unsigned long cur_resv_addr = 0, cur_resv_size = 0;
	int gcc_cand_depth = -1;
	unsigned long cur_reg0 = 0, cur_reg1 = 0;
	int cur_reg_seen = 0;
	unsigned long gcc_base = 0, gcc_size = 0;
	unsigned long ramoops_size = 0;
	unsigned long node_ac[16], node_sc[16];
	int node_ac_init = 0;

	node_ac[0] = addr_cells;
	node_sc[0] = size_cells;
	node_ac_init = 1;
	uart_puts("\r\nshim: Pixel 2XL boot shim\r\n");
	phex("shim: dtb_pa=0x", dtb_pa);
	uart_puts("\r\n");

	/* ---- 1. Validate FDT header ---- */
	if (dtb_pa == 0)
		die("null dtb_pa");
	dtb = (unsigned char *)dtb_pa;
	if (rd32be(dtb + 0) != FDT_MAGIC)
		die("bad FDT magic");
	totalsize = rd32be(dtb + 4);
	if (totalsize < 40ul)
		die("FDT totalsize too small");
	/* NOTE: totalsize need NOT be 8-aligned (stock taimen appended
	 * DTB totalsize is 392041); only dtb_pa alignment matters. */
	if (totalsize > MAX_DTB_SIZE)
		die("FDT totalsize exceeds 16MiB sanity");
	version = rd32be(dtb + 20);
	if (version != 16ul && version != 17ul)
		die("unsupported FDT version");
	off_struct = rd32be(dtb + 8);
	off_strings = rd32be(dtb + 12);
	if ((off_struct & 3ul) != 0 ||
	    off_struct < (version == 17ul ? 40ul : 28ul) ||
	    off_struct >= totalsize)
		die("bad FDT off_dt_struct");
	if (off_strings > totalsize)
		die("bad FDT off_dt_strings");
	if (version == 17ul) {
		size_strings = rd32be(dtb + 32);
		size_struct = rd32be(dtb + 36);
		if (size_struct > totalsize - off_struct ||
		    size_struct < 4ul)
			die("FDT struct block out of bounds");
		if (size_strings > totalsize - off_strings)
			die("FDT strings block out of bounds");
	} else {
		size_struct = totalsize - off_struct;
		size_strings = totalsize - off_strings;
	}
	struct_end_rel = off_struct + size_struct;
	strings_end_rel = off_strings + size_strings;
	phex("shim: FDT totalsize=0x", totalsize);
	uart_puts(" version=");
	uart_hex64((unsigned long long)version);
	uart_puts("\r\n");

	/* ---- 2. Walk FDT structure block ---- */
	pos = off_struct;
	for (;;) {
		unsigned long token;

		if (pos + 4ul > struct_end_rel)
			die("truncated FDT structure block");
		token = rd32be(dtb + pos);
		pos += 4;
		switch (token) {
		case FDT_BEGIN_NODE: {
			const unsigned char *name = dtb + pos;
			unsigned long nl = bounded_len(name,
						       dtb + struct_end_rel);

			if (name + nl >= dtb + struct_end_rel)
				die("unterminated FDT node name");
			pos += align_up(nl + 1, 4);
			if (pos > struct_end_rel)
				die("FDT node name overruns block");
			depth++;
			if (depth >= 1 && depth < 16) {
				node_ac[depth] = node_ac[depth - 1];
				node_sc[depth] = node_sc[depth - 1];
			}
			if (depth == 1 && str_eq(name, "chosen")) {
				in_chosen = 1;
				chosen_depth = depth;
			}
			if (depth == 1 &&
			    (str_eq(name, "memory") ||
			     (bounded_len(name, dtb + struct_end_rel) > 6 &&
			      name[6] == '@' &&
			      name[0] == 'm' && name[1] == 'e' &&
			      name[2] == 'm' && name[3] == 'o' &&
			      name[4] == 'r' && name[5] == 'y')))
				memory_depth = depth;
			if (depth == 1 && str_eq(name, "reserved-memory")) {
				resv_cont_depth = depth;
			} else if (resv_cont_depth >= 0 && depth == resv_cont_depth + 1) {
				resv_child_depth = depth;
				cur_resv_nomap = 0;
				cur_resv_reg = 0;
				cur_resv_ramoops = bytes_contain(name,
				    bounded_len(name, dtb + struct_end_rel),
				    "ramoops");
				cur_resv_splash = bytes_contain(name,
				    bounded_len(name, dtb + struct_end_rel),
				    "splash");
			}
			/* per-node GCC candidate reset */
			cur_reg_seen = 0;
			if (depth != gcc_cand_depth)
				gcc_cand_depth = -1;
			break;
		}
		case FDT_END_NODE:
			if (depth < 0)
				die("unbalanced FDT END_NODE");
			if (in_chosen && depth == chosen_depth)
				in_chosen = 0;
			if (memory_depth == depth)
				memory_depth = -1;
			if (resv_child_depth == depth) {
				if (cur_resv_ramoops && cur_resv_reg &&
				    ramoops_addr == 0) {
					ramoops_addr = cur_resv_addr;
					ramoops_size = cur_resv_size;
				}
				if (cur_resv_splash && cur_resv_reg &&
				    splash_addr == 0) {
					splash_addr = cur_resv_addr;
					splash_size = cur_resv_size;
				}
				if (cur_resv_nomap && cur_resv_reg &&
				    resv_count < 32) {
					resv_addr[resv_count] = cur_resv_addr;
					resv_size[resv_count] = cur_resv_size;
					resv_count++;
				}
				resv_child_depth = -1;
			}
			if (resv_cont_depth == depth)
				resv_cont_depth = -1;
			if (gcc_cand_depth == depth && cur_reg_seen) {
				gcc_base = cur_reg0;
				gcc_size = cur_reg1;
			}
			depth--;
			break;
		case FDT_PROP: {
			unsigned long len, nameoff;
			const unsigned char *val, *pname;
			unsigned long pmax;

			if (pos + 8ul > struct_end_rel)
				die("truncated FDT PROP");
			len = rd32be(dtb + pos);
			nameoff = rd32be(dtb + pos + 4);
			pos += 8;
			val = dtb + pos;
			if (len > struct_end_rel - pos)
				die("FDT PROP value overruns block");
			if (nameoff >= size_strings)
				die("FDT PROP nameoff out of strings");
			pname = dtb + off_strings + nameoff;
			pmax = size_strings - nameoff;
			if (bounded_len(pname, dtb + strings_end_rel) >= pmax)
				die("unterminated FDT PROP name");
			if (in_chosen && depth == chosen_depth) {
				if (str_eq(pname, "linux,initrd-start")) {
					if (len < 8ul)
						die("initrd-start prop too short");
					initrd_start = rd64be(val);
					have_start = 1;
				} else if (str_eq(pname, "linux,initrd-end")) {
					if (len < 8ul)
						die("initrd-end prop too short");
					initrd_end = rd64be(val);
					have_end = 1;
				} else if (str_eq(pname, "bootargs") &&
					   !have_bootargs) {
					bootargs_val = (unsigned char *)val;
					bootargs_len = len;
					have_bootargs = 1;
				} else if (str_eq(pname, "stdout-path") &&
					   !have_stdout) {
					stdout_val = (unsigned char *)val;
					stdout_len = len;
					have_stdout = 1;
				}
			}
			/* C.11 placement/GCC inputs (all bounds-checked). */
			if (str_eq(pname, "#address-cells") && len >= 4 &&
			    depth >= 0 && depth < 16) {
				unsigned long v = rd32be(val);
				if (v >= 1 && v <= 2) {
					node_ac[depth] = v;
					if (depth == 0)
						addr_cells = v;
				}
			} else if (str_eq(pname, "#size-cells") && len >= 4 &&
			    depth >= 0 && depth < 16) {
				unsigned long v = rd32be(val);
				if (v >= 1 && v <= 2) {
					node_sc[depth] = v;
					if (depth == 0)
						size_cells = v;
				}
			}
			if (str_eq(pname, "reg")) {
				unsigned long ac = node_ac_init ? node_ac[depth] : addr_cells;
				unsigned long sc_ = node_ac_init ? node_sc[depth] : size_cells;
				unsigned long stride = (ac + sc_) * 4;
				if (stride != 0 && len >= stride) {
					unsigned long a = cells_be(val, ac * 4);
					unsigned long sz = cells_be(val + ac * 4, sc_ * 4);
					cur_reg0 = a;
					cur_reg1 = sz;
					cur_reg_seen = 1;
					if (memory_depth == depth &&
					    mem_count < 8) {
						unsigned long off;
						for (off = 0; off + stride <= len && mem_count < 8; off += stride) {
							mem_addr[mem_count] = cells_be(val + off, ac * 4);
							mem_size[mem_count] = cells_be(val + off + ac * 4, sc_ * 4);
							mem_count++;
						}
					}
					if (resv_child_depth == depth) {
						cur_resv_addr = a;
						cur_resv_size = sz;
						cur_resv_reg = 1;
					}
				}
			} else if (resv_child_depth == depth &&
			    str_eq(pname, "no-map")) {
				cur_resv_nomap = 1;
			}
			if (str_eq(pname, "compatible") &&
			    (bytes_contain(val, len, "qcom,gcc-8998-v2") ||
			     bytes_contain(val, len, "qcom,gcc-msm8998")))
				gcc_cand_depth = depth;
			pos += align_up(len, 4);
			if (pos > struct_end_rel)
				die("FDT PROP padding overruns block");
			break;
		}
		case FDT_NOP:
			break;
		case FDT_END:
			goto walker_done;
		default:
			die("unknown FDT token");
		}
	}
walker_done:

	if (!have_start || !have_end)
		die("missing linux,initrd-start/end in /chosen");
	if (initrd_start == 0 || initrd_end <= initrd_start)
		die("bad initrd range");
	phex("shim: initrd_start=0x", initrd_start);
	phex(" initrd_end=0x", initrd_end);
	uart_puts("\r\n");

	if (have_bootargs) {
		unsigned long b;

		uart_puts("shim: bootargs: ");
		for (b = 0; b < bootargs_len &&
		     ((volatile unsigned char *)bootargs_val)[b]; b++)
			uart_putc((char)((volatile unsigned char *)
						bootargs_val)[b]);
		uart_puts("\r\n");
	} else {
		uart_puts("shim: bootargs: (none)\r\n");
	}

	/*
	 * bootargs/stdout-path patches are deferred to step 3, once
	 * VA-tagged mode is known from e_entry: they then apply to the
	 * DTB scratch copy (VA mode) or to the original DTB in place
	 * (physical mode, unchanged QEMU-verified behavior).
	 */

	/* ---- 3. Parse ELF64 LE at initrd_start; validate all PT_LOADs ---- */
	{
		unsigned char *elf = (unsigned char *)initrd_start;
		unsigned long initrd_size = initrd_end - initrd_start;
		unsigned long phoff, phentsize, phnum, entry;
		unsigned long esym_max = 0, load_count = 0;
		unsigned long dtb_end = dtb_pa + totalsize;

		if (initrd_size < ELF_HDR_SIZE)
			die("ramdisk too small for ELF header");
		if (rd32le(elf) != 0x464c457ful)
			die("bad ELF magic");
		if (*(volatile unsigned char *)(elf + 4) != 2)
			die("ELF not 64-bit");
		if (*(volatile unsigned char *)(elf + 5) != 1)
			die("ELF not little-endian");
		entry = rd64le(elf + 24);
		phoff = rd64le(elf + 32);
		phentsize = rd16le(elf + 54);
		phnum = rd16le(elf + 56);
		if (entry == 0)
			die("ELF e_entry is null");
		if (phnum == 0 || phnum > MAX_PHDR)
			die("ELF e_phnum implausible");
		if (phentsize < PHDR_MIN_SIZE)
			die("ELF e_phentsize too small");
		if (phoff > initrd_size ||
		    phnum > (initrd_size - phoff) / phentsize)
			die("ELF program headers out of ramdisk");

		/*
		 * Effective DTB handed to the kernel. VA-tagged mode:
		 * copy the whole FDT to a scratch buffer right after
		 * the ramdisk source (initrd_end, 8-aligned) and pass
		 * the copy PA in x2, so the ELF load block and kernel
		 * pmap_steal can never clobber the FDT we hand over
		 * (and the ABL DTB itself is left untouched). Physical
		 * mode: keep the original DTB PA and patch in place,
		 * exactly as before (QEMU fixtures byte-identical).
		 * The copy is made before Pass 1 so block_base below
		 * can be placed past scratch_end as well.
		 */
		unsigned long kernel_dtb_pa = dtb_pa;
		unsigned long kernel_dtb_end = dtb_end;

		if ((entry >> 48) != 0) {
			unsigned long scratch = align_up(initrd_end, 8);

			if (scratch < initrd_end ||
			    totalsize > ~0ul - scratch)
				die("DTB scratch address wraps");
			if (scratch > dtb_pa &&
			    ranges_overlap(scratch, scratch + totalsize,
					   dtb_pa, dtb_end))
				shim_memcpy_backward((void *)scratch, dtb,
						     totalsize);
			else
				shim_memcpy((void *)scratch, dtb, totalsize);
			kernel_dtb_pa = scratch;
			kernel_dtb_end = scratch + totalsize;
			phex("shim: DTB copied to scratch=0x", scratch);
			uart_puts("\r\n");
			/*
			 * stdout-path patch, in the copy only: set the
			 * short "serial0" alias if the existing prop
			 * value has room (incl. NUL); else leave it.
			 * linux,initrd-start/end are deliberately left
			 * verbatim in the copy -- stripping them would
			 * mean zeroing shared strings-block names, and
			 * the OpenBSD kernel ignores them.
			 */
			if (have_stdout) {
				unsigned char *sp =
					(unsigned char *)kernel_dtb_pa +
					(stdout_val - dtb);

				if (stdout_len >= sizeof(stdout_path_new)) {
					shim_memcpy(sp, stdout_path_new,
						    sizeof(stdout_path_new));
					if (stdout_len >
					    sizeof(stdout_path_new))
						shim_memset(sp +
						    sizeof(stdout_path_new), 0,
						    stdout_len -
						    sizeof(stdout_path_new));
					uart_puts("shim: stdout-path "
						  "overwritten in copy\r\n");
				} else {
					uart_puts("shim: WARNING: "
						  "stdout-path too short, "
						  "keeping original\r\n");
				}
			}
		}

		/* Patch bootargs on the effective DTB (copy in VA mode,
		 * original in physical mode), only if the new string fits. */
		if (have_bootargs) {
			unsigned char *bp =
				(unsigned char *)kernel_dtb_pa +
				(bootargs_val - dtb);

			if (bootargs_len >= sizeof(bootargs_new)) {
				shim_memcpy(bp, bootargs_new,
					    sizeof(bootargs_new));
				if (bootargs_len > sizeof(bootargs_new))
					shim_memset(bp + sizeof(bootargs_new),
						    0,
						    bootargs_len -
						    sizeof(bootargs_new));
				uart_puts("shim: bootargs overwritten "
					  "in place\r\n");
			} else {
				uart_puts("shim: WARNING: bootargs too short, "
					  "keeping original\r\n");
			}
		}

		/* VA-tagged (OpenBSD) ELF: choose 2MiB-aligned 64MiB load
		 * block after ramdisk source, original DTB AND DTB copy
		 * (FDT must stay outside the block; kernel pmap_steal
		 * would zero it). */
		unsigned long block_base = 0;
		if ((entry >> 48) != 0) {
			unsigned long hi_end = initrd_end;
			unsigned long blk, guard_limit;
			int iter, r;

			if (dtb_end > hi_end)
				hi_end = dtb_end;
			if (kernel_dtb_end > hi_end)
				hi_end = kernel_dtb_end;
			blk = align_up(hi_end + 0x100000ul, 0x200000ul);
			guard_limit = hi_end + 0x20000000ul;
			/* Candidate search: 64MiB block must avoid every
			 * /reserved-memory no-map range and lie inside a
			 * single /memory range (when parsed).  Bounded. */
			for (iter = 0; iter < 128; iter++) {
				unsigned long jump = 0;
				int bad = 0;

				for (r = 0; r < resv_count; r++) {
					unsigned long rend = resv_addr[r] + resv_size[r];
					if (rend == resv_addr[r])
						continue;
					if (ranges_overlap(blk, blk + 0x4000000ul,
							   resv_addr[r], rend)) {
						unsigned long nj = align_up(rend, 0x200000ul);
						if (nj > jump)
							jump = nj;
						bad = 1;
					}
				}
				if (!bad && mem_count > 0) {
					int within = 0;
					for (r = 0; r < mem_count; r++) {
						if (blk >= mem_addr[r] &&
						    blk + 0x4000000ul >= blk &&
						    blk + 0x4000000ul <= mem_addr[r] + mem_size[r])
							within = 1;
					}
					if (!within) {
						jump = blk + 0x200000ul;
						bad = 1;
					}
				}
				if (!bad)
					break;
				if (jump <= blk)
					jump = blk + 0x200000ul;
				blk = jump;
				if (blk > guard_limit)
					die("no placement for 64MiB block");
			}
			if (iter >= 128)
				die("placement search did not converge");
			block_base = blk;
			phex("shim: VA-tagged ELF block_base=0x", block_base);
			phex(" mem_ranges=", (unsigned long)mem_count);
			phex(" resv_ranges=", (unsigned long)resv_count);
			uart_puts("\r\n");
		}

		/* Pass 1: validate (no copies yet if a later segment fails). */
		for (i = 0; i < phnum; i++) {
			const unsigned char *ph =
				elf + phoff + i * phentsize;
			unsigned long p_type = rd32le(ph + 0);
			unsigned long p_offset, p_paddr, p_filesz, p_memsz;
			unsigned long dest0, dest1, src0, src1, j;

			if (p_type != PT_LOAD)
				continue;
			p_offset = rd64le(ph + 8);
			p_paddr = rd64le(ph + 24);
			p_filesz = rd64le(ph + 32);
			p_memsz = rd64le(ph + 40);
			if (p_filesz > p_memsz)
				die("PT_LOAD p_filesz > p_memsz");
			if (p_memsz == 0)
				continue;
			if (p_offset > initrd_size ||
			    p_filesz > initrd_size - p_offset)
				die("PT_LOAD source out of ramdisk");
			if (p_paddr == 0)
				die("PT_LOAD p_paddr is null");
			dest0 = load_dst(p_paddr, block_base);
			if (p_memsz > ~0ul - dest0)
				die_overlap("segment destination wraps");
			dest1 = dest0 + p_memsz;
			src0 = initrd_start + p_offset;
			src1 = src0 + p_filesz;
			if (ranges_overlap(dest0, dest1, dtb_pa, dtb_end))
				die_overlap("segment destination vs DTB");
			if (kernel_dtb_pa != dtb_pa &&
			    ranges_overlap(dest0, dest1, kernel_dtb_pa,
					   kernel_dtb_end))
				die_overlap("segment destination vs DTB copy");
			/* Dest may sit in ramdisk only past this segment's
			 * own source end, and must not hit a later source. */
			if (ranges_overlap(dest0, dest1,
					   initrd_start, initrd_end)) {
				if (dest0 < src1)
					die_overlap("segment destination "
						    "vs ramdisk source");
				for (j = i + 1; j < phnum; j++) {
					const unsigned char *phj = elf + phoff +
						j * phentsize;
					unsigned long jsrc0, jsrc1;

					if (rd32le(phj + 0) != PT_LOAD)
						continue;
					jsrc0 = initrd_start + rd64le(phj + 8);
					jsrc1 = jsrc0 + rd64le(phj + 32);
					if (jsrc1 > jsrc0 &&
					    ranges_overlap(dest0, dest1,
							   jsrc0, jsrc1))
						die_overlap("segment destination "
							    "vs later ramdisk "
							    "source");
				}
			}
			load_count++;
			if (dest1 > esym_max)
				esym_max = dest1;
			phex("shim: PT_LOAD paddr=0x", p_paddr);
			phex(" dst=0x", dest0);
			phex(" filesz=0x", p_filesz);
			phex(" memsz=0x", p_memsz);
			uart_puts("\r\n");
		}
		if (load_count == 0)
			die("no PT_LOAD segments");
		/* VA-tagged OpenBSD layout preflight (A4-P1): entry must sit
		 * at block+0x200000 and the whole image inside the 64MiB block. */
		if (block_base != 0) {
			if ((entry & 0x7ffffffffful) != 0x200000ul)
				die("ELF entry not at block+0x200000");
			if (esym_max <= block_base ||
			    esym_max - block_base > 64ul * 1024ul * 1024ul)
				die("ELF span exceeds 64MiB block");
		}
		/* Preflight: e_entry must land inside a loaded PT_LOAD. */
		{
			int entry_ok = 0;
			for (i = 0; i < phnum; i++) {
				const unsigned char *ph =
					elf + phoff + i * phentsize;
				unsigned long pa, ms;
				if (rd32le(ph + 0) != PT_LOAD)
					continue;
				pa = rd64le(ph + 24);
				ms = rd64le(ph + 40);
				if (entry >= pa && entry - pa < ms) {
					entry_ok = 1;
					break;
				}
			}
			if (!entry_ok)
				die("ELF e_entry outside all PT_LOADs");
		}
		{
			unsigned long esym = align_up(esym_max, 8);

			phex("shim: entry=0x", entry);
			phex(" esym=0x", esym);
			uart_puts("\r\n");

			/* ---- 5. Pass 2: copy segments + zero BSS ---- */
			for (i = 0; i < phnum; i++) {
				const unsigned char *ph =
					elf + phoff + i * phentsize;
				unsigned long p_offset, p_paddr;
				unsigned long p_filesz, p_memsz;

				if (rd32le(ph + 0) != PT_LOAD)
					continue;
				p_offset = rd64le(ph + 8);
				p_paddr = rd64le(ph + 24);
				p_filesz = rd64le(ph + 32);
				p_memsz = rd64le(ph + 40);
				if (p_memsz == 0)
					continue;
				{
					unsigned long dst =
						load_dst(p_paddr, block_base);
					shim_memcpy((void *)dst,
						    elf + p_offset, p_filesz);
					if (p_memsz > p_filesz)
						shim_memset((void *)(dst + p_filesz),
							    0, p_memsz - p_filesz);
					clean_dcache(dst, dst + p_memsz);
				}
			}
			clean_dcache(kernel_dtb_pa, kernel_dtb_end);
			__asm__ volatile("dsb sy" ::: "memory");
			__asm__ volatile("ic ialluis" ::: "memory");
			__asm__ volatile("dsb sy" ::: "memory");
			__asm__ volatile("isb" ::: "memory");

			{
				unsigned long cel = 0, sctlr = 0, daif = 0;
				__asm__ volatile("mrs %0, CurrentEL" : "=r"(cel));
				__asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
				__asm__ volatile("mrs %0, daif" : "=r"(daif));
				phex("shim: state EL=0x", cel >> 2);
				phex(" SCTLR_EL1=0x", sctlr);
				phex(" DAIF=0x", daif);
				uart_puts("\r\n");
			}
			/*
			 * C.11: on real taimen DTBs, self-enable the BLSP2
			 * UART2 core clock + BLSP2 AHB vote in GCC before
			 * jumping, so early console does not rely solely
			 * on firmware-left clocks.  No-op on QEMU virt
			 * (no GCC node in its DTB).  Registers: UART2
			 * apps enable 0x29004 BIT0, vote 0x52004 BIT15,
			 * RCG CMD 0x2900c ROOT_EN BIT1 (research/c10-*).
			 */
			if (gcc_base != 0 && gcc_size >= 0x52008ul) {
				/* 32-bit MMIO only: offsets are 4-mod-8, a
				 * 64-bit RMW would fault (G7 finding). */
				volatile unsigned int *p;
				p = (volatile unsigned int *)(gcc_base + 0x29004ul);
				*p |= 1U;
				p = (volatile unsigned int *)(gcc_base + 0x52004ul);
				*p |= (1U << 15);
				p = (volatile unsigned int *)(gcc_base + 0x2900cul);
				*p |= (1U << 1);
				uart_puts("shim: GCC BLSP2 UART clocks poked\r\n");
			}
			/*
			 * C.12 diagnostics: record boot-stage data into the
			 * ramoops carveout when the DTB provides one (taimen
			 * does; QEMU virt does not -> skipped).  Survives
			 * warm reset only; never written outside the
			 * validated reserved range.
			 */
			if (ramoops_addr != 0 && ramoops_size >= 40 &&
			    (ramoops_addr & 7ul) == 0 &&
			    (mem_count == 0 || ({ int wmin = 0, ri; for (ri = 0; ri < mem_count; ri++) if (ramoops_addr >= mem_addr[ri] && ramoops_addr + 40 <= mem_addr[ri] + mem_size[ri]) wmin = 1; wmin; }))) {
				volatile unsigned long *dp =
				    (volatile unsigned long *)ramoops_addr;
				dp[0] = 0x5441494dUL;	/* "TAIM" */
				dp[1] = block_base;
				dp[2] = esym;
				dp[3] = kernel_dtb_pa;
				dp[4] = load_dst(entry, block_base);
				uart_puts("shim: diag record -> ramoops\r\n");
			}
			/*
			 * C.13 FB0: independent visual heartbeat.  If the
			 * DTB reserves a splash framebuffer, paint the
			 * first-row origin pixels white (stride-independent
			 * for x<64 at row 0 in any 24/32bpp layout).  No-op
			 * on QEMU virt (no splash region).  Best-effort:
			 * display may be powered off or UBWC-tiled, in
			 * which case this simply has no visible effect.
			 */
			if (splash_addr != 0 && splash_size >= 256) {
				volatile unsigned int *fb =
				    (volatile unsigned int *)splash_addr;
				unsigned long k;
				for (k = 0; k < 64; k++)
					fb[k] = 0x00ffffffU;
				uart_puts("shim: FB0 splash dots written\r\n");
			}
			uart_puts("shim: jumping to kernel\r\n");

			/*
			 * x0=esym, x1=0, x2=kernel_dtb_pa (scratch copy
			 * in VA mode, original in physical mode), branch
			 * to entry at current EL.  Load entry via
			 * pointer first so the arg moves cannot clobber
			 * the operands.
			 */
			{
				unsigned long entry_pa =
					load_dst(entry, block_base);
				__asm__ volatile(
					"ldr x9, [%0]\n\t"
					"mov x0, %1\n\t"
					"mov x1, #0\n\t"
					"mov x2, %2\n\t"
					"msr daifset, #0xf\n\t"
					"mov x29, xzr\n\t"
					"mov x30, xzr\n\t"
					"br x9\n"
					:: "r"(&entry_pa), "r"(esym),
					   "r"(kernel_dtb_pa)
					: "x0", "x1", "x2", "x9", "x29", "x30",
					  "memory");
			}
		}
	}

	for (;;)
		__asm__ volatile("wfi" ::: "memory");
}
