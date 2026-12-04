/*
 * Public <mach-o/utils.h> helpers for libmacho.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <libkern/OSByteOrder.h>
#include <mach-o/arch.h>
#include <mach-o/dyld.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach-o/utils.h>

#ifndef EFTYPE
#define EFTYPE 79
#endif
#ifndef EBADARCH
#define EBADARCH 86
#endif
#ifndef EBADMACHO
#define EBADMACHO 88
#endif

#ifndef CPU_SUBTYPE_ARM64_32_ALL
#define CPU_SUBTYPE_ARM64_32_ALL ((cpu_subtype_t)0)
#endif

static bool is_mach_magic(uint32_t magic, bool *out_swapped, size_t *out_min_hdr) {
	bool swapped = false;
	size_t min_hdr = 0;

	if (magic == MH_MAGIC) {
		min_hdr = sizeof(struct mach_header);
	} else if (magic == MH_CIGAM) {
		min_hdr = sizeof(struct mach_header);
		swapped = true;
	} else if (magic == MH_MAGIC_64) {
		min_hdr = sizeof(struct mach_header_64);
	} else if (magic == MH_CIGAM_64) {
		min_hdr = sizeof(struct mach_header_64);
		swapped = true;
	} else {
		return false;
	}

	if (out_swapped != NULL)
		*out_swapped = swapped;
	if (out_min_hdr != NULL)
		*out_min_hdr = min_hdr;
	return true;
}

__attribute__((visibility("default")))
bool macho_cpu_type_for_arch_name(const char *archName, cpu_type_t *type, cpu_subtype_t *subtype) {
	if (archName == NULL || type == NULL || subtype == NULL)
		return false;

	const NXArchInfo *info = NXGetArchInfoFromName(archName);
	if (info == NULL || info->cputype == CPU_TYPE_ANY)
		return false;

	*type = info->cputype;
	*subtype = info->cpusubtype;
	return true;
}

__attribute__((visibility("default")))
const char *macho_arch_name_for_cpu_type(cpu_type_t type, cpu_subtype_t subtype) {
	if (type == CPU_TYPE_ANY || subtype == CPU_SUBTYPE_MULTIPLE)
		return NULL;

	cpu_subtype_t masked = subtype & (cpu_subtype_t)~CPU_SUBTYPE_MASK;
	if (type == CPU_TYPE_ARM64 && masked != CPU_SUBTYPE_ARM64E &&
	    (subtype & (cpu_subtype_t)CPU_SUBTYPE_MASK) != 0)
		return NULL;

	const NXArchInfo *all = NXGetAllArchInfos();
	if (all != NULL) {
		for (const NXArchInfo *ai = all; ai->name != NULL; ai++) {
			if (ai->cputype == CPU_TYPE_ANY)
				continue;
			/* Skip the legacy i386/Haswell alias entry in ArchInfoTable. */
			if (ai->cputype == CPU_TYPE_I386 && ai->cpusubtype == CPU_SUBTYPE_X86_64_H)
				continue;
			if (ai->cputype == type &&
			    (ai->cpusubtype & (cpu_subtype_t)~CPU_SUBTYPE_MASK) == masked)
				return ai->name;
		}
	}

	if (type == CPU_TYPE_ARM64_32 && masked == CPU_SUBTYPE_ARM64_32_ALL)
		return "arm64_32";

	return NULL;
}

__attribute__((visibility("default")))
const char *macho_arch_name_for_mach_header(const struct mach_header *mh) {
	if (mh == NULL) {
		mh = (const struct mach_header *)_dyld_get_image_header(0);
		if (mh == NULL)
			return NULL;
	}

	uint32_t magic;
	memcpy(&magic, mh, sizeof(magic));

	bool swapped = false;
	if (!is_mach_magic(magic, &swapped, NULL))
		return NULL;

	struct mach_header hdr;
	memcpy(&hdr, mh, sizeof(hdr));
	if (swapped) {
		hdr.cputype = (cpu_type_t)OSSwapInt32((uint32_t)hdr.cputype);
		hdr.cpusubtype = (cpu_subtype_t)OSSwapInt32((uint32_t)hdr.cpusubtype);
	}

	return macho_arch_name_for_cpu_type(hdr.cputype, hdr.cpusubtype);
}

#ifdef __BLOCKS__

static inline uint32_t read_u32_be(uint32_t v) {
	return OSSwapBigToHostInt32(v);
}

static inline uint64_t read_u64_be(uint64_t v) {
	return OSSwapBigToHostInt64(v);
}

static bool valid_mach_header(const uint8_t *buf, size_t size,
                              cpu_type_t *out_type, cpu_subtype_t *out_subtype) {
	if (size < sizeof(uint32_t))
		return false;

	uint32_t magic;
	memcpy(&magic, buf, sizeof(magic));

	bool swapped = false;
	size_t min_hdr = 0;
	if (!is_mach_magic(magic, &swapped, &min_hdr))
		return false;

	if (size < min_hdr)
		return false;

	struct mach_header hdr;
	memcpy(&hdr, buf, sizeof(hdr));
	if (swapped) {
		hdr.cputype = (cpu_type_t)OSSwapInt32((uint32_t)hdr.cputype);
		hdr.cpusubtype = (cpu_subtype_t)OSSwapInt32((uint32_t)hdr.cpusubtype);
		hdr.ncmds = OSSwapInt32(hdr.ncmds);
		hdr.sizeofcmds = OSSwapInt32(hdr.sizeofcmds);
	}

	if ((uint64_t)hdr.ncmds * sizeof(struct load_command) > (uint64_t)hdr.sizeofcmds)
		return false;
	if ((uint64_t)min_hdr + (uint64_t)hdr.sizeofcmds > (uint64_t)size)
		return false;

	const uint8_t *ptr = buf + min_hdr;
	uint32_t rem = hdr.sizeofcmds;
	for (uint32_t i = 0; i < hdr.ncmds; i++) {
		if (rem < sizeof(struct load_command))
			return false;
		struct load_command lc;
		memcpy(&lc, ptr, sizeof(lc));
		if (swapped) {
			lc.cmd = OSSwapInt32(lc.cmd);
			lc.cmdsize = OSSwapInt32(lc.cmdsize);
		}
		if (lc.cmdsize < sizeof(struct load_command) || lc.cmdsize > rem || (lc.cmdsize & 3) != 0)
			return false;
		if (lc.cmd == LC_BUILD_VERSION && lc.cmdsize < sizeof(struct build_version_command))
			return false;
		if ((lc.cmd == LC_VERSION_MIN_MACOSX || lc.cmd == LC_VERSION_MIN_IPHONEOS ||
		     lc.cmd == LC_VERSION_MIN_TVOS || lc.cmd == LC_VERSION_MIN_WATCHOS) &&
		    lc.cmdsize < sizeof(struct version_min_command))
			return false;
		ptr += lc.cmdsize;
		rem -= lc.cmdsize;
	}

	if (out_type != NULL)
		*out_type = hdr.cputype;
	if (out_subtype != NULL)
		*out_subtype = hdr.cpusubtype;
	return true;
}

static void read_fat_entry(const uint8_t *arch_base, bool is64, uint32_t idx,
                           cpu_type_t *out_ct, cpu_subtype_t *out_cs,
                           uint64_t *out_off, uint64_t *out_sz, uint32_t *out_align) {
	if (is64) {
		struct fat_arch_64 fa;
		memcpy(&fa, arch_base + (size_t)idx * sizeof(fa), sizeof(fa));
		*out_ct = (cpu_type_t)read_u32_be((uint32_t)fa.cputype);
		*out_cs = (cpu_subtype_t)read_u32_be((uint32_t)fa.cpusubtype);
		*out_off = read_u64_be(fa.offset);
		*out_sz = read_u64_be(fa.size);
		*out_align = read_u32_be(fa.align);
	} else {
		struct fat_arch fa;
		memcpy(&fa, arch_base + (size_t)idx * sizeof(fa), sizeof(fa));
		*out_ct = (cpu_type_t)read_u32_be((uint32_t)fa.cputype);
		*out_cs = (cpu_subtype_t)read_u32_be((uint32_t)fa.cpusubtype);
		*out_off = read_u32_be(fa.offset);
		*out_sz = read_u32_be(fa.size);
		*out_align = read_u32_be(fa.align);
	}
}

struct slice_info {
	uint64_t start;
	uint64_t end;
	cpu_type_t ct;
	cpu_subtype_t cs;
};

static int cmp_slice_range(const void *a, const void *b) {
	const struct slice_info *ra = (const struct slice_info *)a;
	const struct slice_info *rb = (const struct slice_info *)b;
	if (ra->start < rb->start)
		return -1;
	if (ra->start > rb->start)
		return 1;
	if (ra->end < rb->end)
		return -1;
	if (ra->end > rb->end)
		return 1;
	return 0;
}

static int cmp_slice_arch(const void *a, const void *b) {
	const struct slice_info *ra = (const struct slice_info *)a;
	const struct slice_info *rb = (const struct slice_info *)b;
	if (ra->ct < rb->ct)
		return -1;
	if (ra->ct > rb->ct)
		return 1;
	if (ra->cs < rb->cs)
		return -1;
	if (ra->cs > rb->cs)
		return 1;
	return 0;
}

typedef void (*slice_visitor_fn)(const struct mach_header *slice, uint64_t offset,
                                 size_t size, bool *stop, void *ctx);

static int visit_fat_slices(const uint8_t *base, size_t file_size, bool is64,
                            slice_visitor_fn fn, void *ctx) {
	if (file_size < sizeof(struct fat_header))
		return EBADMACHO;

	struct fat_header fh;
	memcpy(&fh, base, sizeof(fh));
	uint32_t narch = read_u32_be(fh.nfat_arch);
	size_t arch_size = is64 ? sizeof(struct fat_arch_64) : sizeof(struct fat_arch);

	if (narch == 0 || (uint64_t)narch > (file_size - sizeof(struct fat_header)) / arch_size)
		return EBADMACHO;

	uint64_t header_end = (uint64_t)sizeof(struct fat_header) + (uint64_t)narch * (uint64_t)arch_size;
	const uint8_t *arch_base = base + sizeof(struct fat_header);

	struct slice_info stack_slices[64];
	struct slice_info *slices = stack_slices;
	if (narch > 64) {
		if ((size_t)narch > SIZE_MAX / sizeof(*slices))
			return ENOMEM;
		slices = (struct slice_info *)malloc((size_t)narch * sizeof(*slices));
		if (slices == NULL)
			return ENOMEM;
	}

	int err = 0;
	for (uint32_t i = 0; i < narch; i++) {
		cpu_type_t fa_ct = 0, mh_ct = 0;
		cpu_subtype_t fa_cs = 0, mh_cs = 0;
		uint64_t off = 0, sz = 0;
		uint32_t align = 0;
		read_fat_entry(arch_base, is64, i, &fa_ct, &fa_cs, &off, &sz, &align);

		if (off < header_end || off > file_size || sz > file_size - off) {
			err = EBADMACHO;
			break;
		}
		if ((off & 3) != 0 || align > 30 || (align > 0 && (off & ((1ULL << align) - 1)) != 0)) {
			err = EBADMACHO;
			break;
		}
		if (!valid_mach_header(base + off, (size_t)sz, &mh_ct, &mh_cs)) {
			err = EBADMACHO;
			break;
		}
		if (mh_ct != fa_ct || mh_cs != fa_cs) {
			err = EBADMACHO;
			break;
		}

		uint64_t end = off + sz;
		slices[i].start = off;
		slices[i].end = end;
		slices[i].ct = fa_ct;
		slices[i].cs = fa_cs;
		if (narch <= 64) {
			for (uint32_t j = 0; j < i; j++) {
				if ((off < slices[j].end && slices[j].start < end) ||
				    (fa_ct == slices[j].ct && fa_cs == slices[j].cs)) {
					err = EBADMACHO;
					break;
				}
			}
			if (err != 0)
				break;
		}
	}

	if (err == 0 && narch > 64) {
		qsort(slices, narch, sizeof(*slices), cmp_slice_range);
		for (uint32_t i = 1; i < narch; i++) {
			if (slices[i].start < slices[i - 1].end) {
				err = EBADMACHO;
				break;
			}
		}
		if (err == 0) {
			qsort(slices, narch, sizeof(*slices), cmp_slice_arch);
			for (uint32_t i = 1; i < narch; i++) {
				if (slices[i].ct == slices[i - 1].ct && slices[i].cs == slices[i - 1].cs) {
					err = EBADMACHO;
					break;
				}
			}
		}
	}

	if (slices != stack_slices)
		free(slices);

	if (err != 0)
		return err;

	if (fn != NULL) {
		bool stop = false;
		for (uint32_t i = 0; i < narch && !stop; i++) {
			cpu_type_t fa_ct = 0;
			cpu_subtype_t fa_cs = 0;
			uint64_t off = 0, sz = 0;
			uint32_t align = 0;
			read_fat_entry(arch_base, is64, i, &fa_ct, &fa_cs, &off, &sz, &align);
			fn((const struct mach_header *)(base + off), off, (size_t)sz, &stop, ctx);
		}
	}

	return 0;
}

static int visit_slices_mapped(const uint8_t *base, size_t file_size,
                               slice_visitor_fn fn, void *ctx) {
	if (file_size < sizeof(uint32_t))
		return EFTYPE;

	uint32_t magic;
	memcpy(&magic, base, sizeof(magic));

	if (is_mach_magic(magic, NULL, NULL)) {
		if (!valid_mach_header(base, file_size, NULL, NULL))
			return EBADMACHO;
		if (fn != NULL) {
			bool stop = false;
			fn((const struct mach_header *)base, 0, file_size, &stop, ctx);
		}
		return 0;
	}

	uint32_t be_magic = read_u32_be(magic);
	if (be_magic == FAT_MAGIC)
		return visit_fat_slices(base, file_size, false, fn, ctx);

	if (be_magic == FAT_MAGIC_64)
		return visit_fat_slices(base, file_size, true, fn, ctx);

	return EFTYPE;
}

static int map_fd(int fd, void **out_map, size_t *out_size) {
	if (fd < 0)
		return EBADF;
	struct stat st;
	if (fstat(fd, &st) != 0)
		return errno;
	if (!S_ISREG(st.st_mode))
		return EFTYPE;
	if (st.st_size < (off_t)sizeof(uint32_t))
		return EFTYPE;
	size_t file_size = (size_t)st.st_size;
	if ((off_t)file_size != st.st_size)
		return EOVERFLOW;
	void *mapping = mmap(NULL, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (mapping == MAP_FAILED)
		return errno;
	*out_map = mapping;
	*out_size = file_size;
	return 0;
}

typedef void (^for_each_slice_block_t)(const struct mach_header *slice, uint64_t sliceFileOffset,
                                       size_t size, bool *stop);

static void invoke_for_each_block(const struct mach_header *slice, uint64_t off,
                                  size_t sz, bool *stop, void *ctx) {
	for_each_slice_block_t cb = (for_each_slice_block_t)ctx;
	cb(slice, off, sz, stop);
}

__attribute__((visibility("default")))
int macho_for_each_slice_in_fd(int fd,
	void (^callback)(const struct mach_header *slice, uint64_t sliceFileOffset, size_t size, bool *stop)) {
	void *mapping = NULL;
	size_t file_size = 0;
	int ret = map_fd(fd, &mapping, &file_size);
	if (ret != 0)
		return ret;

	ret = visit_slices_mapped((const uint8_t *)mapping, file_size,
	                          callback != NULL ? invoke_for_each_block : NULL,
	                          (void *)callback);
	munmap(mapping, file_size);
	return ret;
}

__attribute__((visibility("default")))
int macho_for_each_slice(const char *path,
	void (^callback)(const struct mach_header *slice, uint64_t sliceFileOffset, size_t size, bool *stop)) {
	if (path == NULL)
		return EINVAL;
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0)
		return errno;
	int ret = macho_for_each_slice_in_fd(fd, callback);
	close(fd);
	return ret;
}

struct best_slice_state {
	cpu_type_t host_type;
	cpu_subtype_t host_sub;
	int best_grade;
	const struct mach_header *best_mh;
	uint64_t best_off;
	size_t best_sz;
};

static bool is_loadable_filetype(uint32_t filetype) {
	return filetype == MH_EXECUTE || filetype == MH_DYLIB ||
	       filetype == MH_BUNDLE || filetype == MH_DYLINKER;
}

static bool is_loadable_platform(const struct mach_header *slice, const struct mach_header *hdr) {
	size_t hdr_size = (hdr->magic == MH_MAGIC_64)
		? sizeof(struct mach_header_64)
		: sizeof(struct mach_header);
	const uint8_t *ptr = (const uint8_t *)slice + hdr_size;
	bool saw_platform = false;
	bool platform_ok = false;

	for (uint32_t i = 0; i < hdr->ncmds; i++) {
		struct load_command lc;
		memcpy(&lc, ptr, sizeof(lc));
		if (lc.cmd == LC_BUILD_VERSION) {
			struct build_version_command bvc;
			memcpy(&bvc, ptr, sizeof(bvc));
			saw_platform = true;
			if (bvc.platform == PLATFORM_MACOS ||
			    (hdr->filetype == MH_EXECUTE && bvc.platform == PLATFORM_MACCATALYST))
				platform_ok = true;
		} else if (lc.cmd == LC_VERSION_MIN_MACOSX) {
			saw_platform = true;
			platform_ok = true;
		} else if (lc.cmd == LC_VERSION_MIN_IPHONEOS ||
		           lc.cmd == LC_VERSION_MIN_TVOS ||
		           lc.cmd == LC_VERSION_MIN_WATCHOS) {
			saw_platform = true;
		}
		ptr += lc.cmdsize;
	}

	return !saw_platform || platform_ok;
}

static int grade_slice_for_host(cpu_type_t host_type, cpu_subtype_t host_sub,
                                cpu_type_t ct, cpu_subtype_t cs_masked) {
	if (host_type == 0 || ct != host_type)
		return 0;

	if (host_type == CPU_TYPE_ARM64) {
		if (host_sub == CPU_SUBTYPE_ARM64E) {
			if (cs_masked == CPU_SUBTYPE_ARM64E)
				return 2;
			if (cs_masked == CPU_SUBTYPE_ARM64_ALL || cs_masked == CPU_SUBTYPE_ARM64_V8)
				return 1;
			return 0;
		}
		if (cs_masked == CPU_SUBTYPE_ARM64_ALL || cs_masked == CPU_SUBTYPE_ARM64_V8)
			return 2;
		if (cs_masked == host_sub)
			return 2;
		return 0;
	}

	if (host_type == CPU_TYPE_X86_64) {
		if (host_sub == CPU_SUBTYPE_X86_64_H) {
			if (cs_masked == CPU_SUBTYPE_X86_64_H)
				return 2;
			if (cs_masked == CPU_SUBTYPE_X86_64_ALL)
				return 1;
			return 0;
		}
		return (cs_masked == host_sub) ? 2 : 0;
	}

	if (host_type == CPU_TYPE_I386) {
		if (cs_masked == host_sub)
			return 2;
		if (cs_masked == CPU_SUBTYPE_I386_ALL)
			return 1;
		return 0;
	}

	if (cs_masked == host_sub)
		return 2;
	if (cs_masked == 0)
		return 1;
	return 0;
}

static void pick_best_slice(const struct mach_header *slice, uint64_t off,
                            size_t sz, bool *stop, void *ctx) {
	struct best_slice_state *st = (struct best_slice_state *)ctx;
	struct mach_header hdr;
	memcpy(&hdr, slice, sizeof(hdr));

	uint32_t expected_magic = (st->host_type & CPU_ARCH_ABI64) ? MH_MAGIC_64 : MH_MAGIC;
	if (hdr.magic != expected_magic)
		return;
	if (!is_loadable_filetype(hdr.filetype))
		return;
	if (!is_loadable_platform(slice, &hdr))
		return;

	cpu_subtype_t cs_masked = hdr.cpusubtype & (cpu_subtype_t)~CPU_SUBTYPE_MASK;
	int grade = grade_slice_for_host(st->host_type, st->host_sub, hdr.cputype, cs_masked);
	if (grade > st->best_grade) {
		st->best_grade = grade;
		st->best_mh = slice;
		st->best_off = off;
		st->best_sz = sz;
		if (grade == 2)
			*stop = true;
	}
}

static void detect_host_arch(cpu_type_t *out_type, cpu_subtype_t *out_sub) {
	cpu_type_t host_type = 0;
	cpu_subtype_t host_sub = 0;

	const struct mach_header *main_mh = (const struct mach_header *)_dyld_get_image_header(0);
	if (main_mh != NULL) {
		uint32_t magic;
		memcpy(&magic, main_mh, sizeof(magic));
		if (magic == MH_MAGIC || magic == MH_MAGIC_64) {
			struct mach_header main_hdr;
			memcpy(&main_hdr, main_mh, sizeof(main_hdr));
			host_type = main_hdr.cputype;
			host_sub = main_hdr.cpusubtype & (cpu_subtype_t)~CPU_SUBTYPE_MASK;
		}
	}

	const NXArchInfo *local = NXGetLocalArchInfo();
	if (local != NULL) {
		cpu_type_t ltype = local->cputype;
		cpu_subtype_t lsub = local->cpusubtype & (cpu_subtype_t)~CPU_SUBTYPE_MASK;
		NXFreeArchInfo(local);
		if (host_type == 0) {
#if defined(__x86_64__)
			if (ltype == CPU_TYPE_I386)
				ltype = CPU_TYPE_X86_64;
#endif
			host_type = ltype;
			host_sub = lsub;
		} else if (host_type == CPU_TYPE_X86_64 &&
		           (ltype == CPU_TYPE_X86_64 || ltype == CPU_TYPE_I386) &&
		           lsub == CPU_SUBTYPE_X86_64_H) {
			host_sub = CPU_SUBTYPE_X86_64_H;
		}
	}

	if (host_type == 0) {
#if defined(__arm64__)
		host_type = CPU_TYPE_ARM64;
		host_sub = CPU_SUBTYPE_ARM64_ALL;
#elif defined(__x86_64__)
		host_type = CPU_TYPE_X86_64;
		host_sub = CPU_SUBTYPE_X86_64_ALL;
#elif defined(__i386__)
		host_type = CPU_TYPE_I386;
		host_sub = CPU_SUBTYPE_I386_ALL;
#endif
	}

	*out_type = host_type;
	*out_sub = host_sub;
}

__attribute__((visibility("default")))
int macho_best_slice_in_fd(int fd,
	void (^bestSlice)(const struct mach_header *slice, uint64_t sliceFileOffset, size_t sliceSize)) {
	void *mapping = NULL;
	size_t file_size = 0;
	int ret = map_fd(fd, &mapping, &file_size);
	if (ret != 0)
		return ret;

	struct best_slice_state st;
	memset(&st, 0, sizeof(st));
	detect_host_arch(&st.host_type, &st.host_sub);

	ret = visit_slices_mapped((const uint8_t *)mapping, file_size, pick_best_slice, &st);
	if (ret == 0) {
		if (st.best_grade == 0) {
			ret = EBADARCH;
		} else if (bestSlice != NULL) {
			bestSlice(st.best_mh, st.best_off, st.best_sz);
		}
	}

	munmap(mapping, file_size);
	return ret;
}

__attribute__((visibility("default")))
int macho_best_slice(const char *path,
	void (^bestSlice)(const struct mach_header *slice, uint64_t sliceFileOffset, size_t sliceSize)) {
	if (path == NULL)
		return EINVAL;
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0)
		return errno;
	int ret = macho_best_slice_in_fd(fd, bestSlice);
	close(fd);
	return ret;
}

#endif /* __BLOCKS__ */
