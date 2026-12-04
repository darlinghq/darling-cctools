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

