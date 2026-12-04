// Regression test for <mach-o/utils.h> in libmacho.
// Covers arch-name helpers, macho_arch_name_for_mach_header,
// macho_for_each_slice{,_in_fd}, and macho_best_slice{,_in_fd}.
#include <errno.h>
#include <fcntl.h>
#include <libkern/OSByteOrder.h>
#include <mach-o/dyld.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach-o/utils.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef CPU_SUBTYPE_PTRAUTH_ABI
#define CPU_SUBTYPE_PTRAUTH_ABI 0x80000000U
#endif
#ifndef CPU_SUBTYPE_ARM64_32_ALL
#define CPU_SUBTYPE_ARM64_32_ALL ((cpu_subtype_t)0)
#endif

static int fail;

static void check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	fail |= !ok;
}

static void write_file(const char *path, const void *data, size_t size)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || write(fd, data, size) != (ssize_t)size) {
		perror(path);
		exit(2);
	}
	close(fd);
}

static void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static void put_be64(uint8_t *p, uint64_t v)
{
	put_be32(p, (uint32_t)(v >> 32));
	put_be32(p + 4, (uint32_t)v);
}

static void make_thin64(uint8_t *buf, size_t size, cpu_type_t ct, cpu_subtype_t cs, uint8_t marker)
{
	memset(buf, 0, size);
	struct mach_header_64 mh = {
		.magic = MH_MAGIC_64,
		.cputype = ct,
		.cpusubtype = cs,
		.filetype = MH_DYLIB,
	};
	memcpy(buf, &mh, sizeof(mh));
	if (size > sizeof(mh))
		buf[sizeof(mh)] = marker;
}

static void make_thin32(uint8_t *buf, size_t size, cpu_type_t ct, cpu_subtype_t cs, uint8_t marker)
{
	memset(buf, 0, size);
	struct mach_header mh = {
		.magic = MH_MAGIC,
		.cputype = ct,
		.cpusubtype = cs,
		.filetype = MH_DYLIB,
	};
	memcpy(buf, &mh, sizeof(mh));
	if (size > sizeof(mh))
		buf[sizeof(mh)] = marker;
}

static void make_thin32_swapped(uint8_t *buf, size_t size, cpu_type_t ct, cpu_subtype_t cs, uint8_t marker)
{
	memset(buf, 0, size);
	struct mach_header mh = {
		.magic = MH_CIGAM,
		.cputype = (cpu_type_t)OSSwapInt32((uint32_t)ct),
		.cpusubtype = (cpu_subtype_t)OSSwapInt32((uint32_t)cs),
		.filetype = OSSwapInt32(MH_DYLIB),
	};
	memcpy(buf, &mh, sizeof(mh));
	if (size > sizeof(mh))
		buf[sizeof(mh)] = marker;
}

static void make_thin64_swapped(uint8_t *buf, size_t size, cpu_type_t ct, cpu_subtype_t cs, uint8_t marker)
{
	memset(buf, 0, size);
	struct mach_header_64 mh = {
		.magic = MH_CIGAM_64,
		.cputype = (cpu_type_t)OSSwapInt32((uint32_t)ct),
		.cpusubtype = (cpu_subtype_t)OSSwapInt32((uint32_t)cs),
		.filetype = OSSwapInt32(MH_DYLIB),
	};
	memcpy(buf, &mh, sizeof(mh));
	if (size > sizeof(mh))
		buf[sizeof(mh)] = marker;
}

static void add_build_version_cmd(uint8_t *buf, uint32_t platform)
{
	struct mach_header_64 mh;
	memcpy(&mh, buf, sizeof(mh));
	struct build_version_command bvc = {
		.cmd = LC_BUILD_VERSION,
		.cmdsize = sizeof(struct build_version_command),
		.platform = platform,
		.minos = 0x000d0000,
		.sdk = 0x000d0000,
		.ntools = 0,
	};
	memcpy(buf + sizeof(mh), &bvc, sizeof(bvc));
	mh.ncmds = 1;
	mh.sizeofcmds = sizeof(bvc);
	memcpy(buf, &mh, sizeof(mh));
}

static void test_arch_names(void)
{
	cpu_type_t ct = 0;
	cpu_subtype_t cs = 0;

	check(macho_cpu_type_for_arch_name("arm64", &ct, &cs) &&
	      ct == CPU_TYPE_ARM64 && cs == CPU_SUBTYPE_ARM64_ALL,
	      "cpu_type_for_arch_name arm64");
	check(macho_cpu_type_for_arch_name("arm64e", &ct, &cs) &&
	      ct == CPU_TYPE_ARM64 && cs == CPU_SUBTYPE_ARM64E,
	      "cpu_type_for_arch_name arm64e exact");
	check(macho_cpu_type_for_arch_name("arm64_32", &ct, &cs) &&
	      ct == CPU_TYPE_ARM64_32 && cs == CPU_SUBTYPE_ARM64_32_V8,
	      "cpu_type_for_arch_name arm64_32");
	check(macho_cpu_type_for_arch_name("x86_64", &ct, &cs) &&
	      ct == CPU_TYPE_X86_64 && cs == CPU_SUBTYPE_X86_64_ALL,
	      "cpu_type_for_arch_name x86_64");
	check(macho_cpu_type_for_arch_name("x86_64h", &ct, &cs) &&
	      ct == CPU_TYPE_X86_64 && cs == CPU_SUBTYPE_X86_64_H,
	      "cpu_type_for_arch_name x86_64h");
	check(macho_cpu_type_for_arch_name("i386", &ct, &cs) &&
	      ct == CPU_TYPE_I386 && cs == CPU_SUBTYPE_I386_ALL,
	      "cpu_type_for_arch_name i386");
	check(macho_cpu_type_for_arch_name("ppc", &ct, &cs) &&
	      ct == CPU_TYPE_POWERPC && cs == CPU_SUBTYPE_POWERPC_ALL,
	      "cpu_type_for_arch_name ppc");

	ct = 123;
	cs = 456;
	check(!macho_cpu_type_for_arch_name("unknown_arch", &ct, &cs) && ct == 123 && cs == 456,
	      "cpu_type_for_arch_name unknown leaves outputs untouched");

	const char *volatile null_name = NULL;
	cpu_type_t *volatile null_ct = NULL;
	cpu_subtype_t *volatile null_cs = NULL;
	check(!macho_cpu_type_for_arch_name(null_name, &ct, &cs), "cpu_type_for_arch_name NULL name");
	check(!macho_cpu_type_for_arch_name("arm64", null_ct, &cs), "cpu_type_for_arch_name NULL type");
	check(!macho_cpu_type_for_arch_name("arm64", &ct, null_cs), "cpu_type_for_arch_name NULL subtype");

	const char *s = macho_arch_name_for_cpu_type(CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64E);
	check(s != NULL && strcmp(s, "arm64e") == 0, "arch_name arm64e plain");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_ARM64,
	                                 (cpu_subtype_t)(CPU_SUBTYPE_ARM64E | CPU_SUBTYPE_PTRAUTH_ABI));
	check(s != NULL && strcmp(s, "arm64e") == 0, "arch_name arm64e with ptrauth abi");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_ARM64,
	                                 (cpu_subtype_t)(CPU_SUBTYPE_ARM64E | 0x81000000U));
	check(s != NULL && strcmp(s, "arm64e") == 0, "arch_name arm64e with ptrauth version bits");
	check(macho_arch_name_for_cpu_type(CPU_TYPE_ARM64,
	                                   (cpu_subtype_t)(CPU_SUBTYPE_ARM64_ALL | CPU_SUBTYPE_PTRAUTH_ABI)) == NULL,
	      "arch_name plain arm64 with ptrauth bit returns NULL");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64_V8);
	check(s != NULL && strcmp(s, "arm64") == 0, "arch_name arm64_v8");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_ARM64_32, CPU_SUBTYPE_ARM64_32_ALL);
	check(s != NULL && strcmp(s, "arm64_32") == 0, "arch_name arm64_32_all");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_ARM64_32, CPU_SUBTYPE_ARM64_32_V8);
	check(s != NULL && strcmp(s, "arm64_32") == 0, "arch_name arm64_32_v8");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_X86_64, CPU_SUBTYPE_X86_64_H);
	check(s != NULL && strcmp(s, "x86_64h") == 0, "arch_name x86_64h");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_I386, CPU_SUBTYPE_I386_ALL);
	check(s != NULL && strcmp(s, "i386") == 0, "arch_name i386");
	s = macho_arch_name_for_cpu_type(CPU_TYPE_POWERPC, CPU_SUBTYPE_POWERPC_ALL);
	check(s != NULL && strcmp(s, "ppc") == 0, "arch_name ppc");
	check(macho_arch_name_for_cpu_type(0x12345678, 0) == NULL, "arch_name unknown cpu returns NULL");
	check(macho_arch_name_for_cpu_type(CPU_TYPE_ANY, CPU_SUBTYPE_MULTIPLE) == NULL,
	      "arch_name CPU_TYPE_ANY returns NULL");
	check(macho_arch_name_for_cpu_type(CPU_TYPE_ARM64, CPU_SUBTYPE_MULTIPLE) == NULL,
	      "arch_name CPU_SUBTYPE_MULTIPLE returns NULL");
	check(macho_arch_name_for_cpu_type(CPU_TYPE_I386, CPU_SUBTYPE_X86_64_H) == NULL,
	      "arch_name (i386, x86_64h) returns NULL");
	check(macho_arch_name_for_cpu_type(CPU_TYPE_I386, 0x7777) == NULL,
	      "arch_name unknown i386 subtype returns NULL");
	check(macho_arch_name_for_cpu_type(CPU_TYPE_POWERPC, 0x7777) == NULL,
	      "arch_name unknown ppc subtype returns NULL");

	const char *self_name = macho_arch_name_for_mach_header(NULL);
#if defined(__arm64__)
	check(self_name != NULL && (strcmp(self_name, "arm64") == 0 || strcmp(self_name, "arm64e") == 0),
	      "arch_name_for_mach_header(NULL) matches arm64 compile target");
#elif defined(__x86_64__)
	check(self_name != NULL && (strcmp(self_name, "x86_64") == 0 || strcmp(self_name, "x86_64h") == 0),
	      "arch_name_for_mach_header(NULL) matches x86_64 compile target");
#elif defined(__i386__)
	check(self_name != NULL && strcmp(self_name, "i386") == 0,
	      "arch_name_for_mach_header(NULL) matches i386 compile target");
#endif

	struct mach_header_64 mh64 = {
		.magic = MH_MAGIC_64,
		.cputype = CPU_TYPE_X86_64,
		.cpusubtype = CPU_SUBTYPE_X86_64_H,
	};
	s = macho_arch_name_for_mach_header((const struct mach_header *)&mh64);
	check(s != NULL && strcmp(s, "x86_64h") == 0, "arch_name_for_mach_header 64-bit");

	struct mach_header mh32_cigam = {
		.magic = MH_CIGAM,
		.cputype = (cpu_type_t)OSSwapInt32((uint32_t)CPU_TYPE_POWERPC),
		.cpusubtype = (cpu_subtype_t)OSSwapInt32((uint32_t)CPU_SUBTYPE_POWERPC_ALL),
	};
	s = macho_arch_name_for_mach_header(&mh32_cigam);
	check(s != NULL && strcmp(s, "ppc") == 0, "arch_name_for_mach_header 32-bit MH_CIGAM");

	struct mach_header_64 mh64_cigam = {
		.magic = MH_CIGAM_64,
		.cputype = (cpu_type_t)OSSwapInt32((uint32_t)CPU_TYPE_ARM64),
		.cpusubtype = (cpu_subtype_t)OSSwapInt32((uint32_t)(CPU_SUBTYPE_ARM64E | CPU_SUBTYPE_PTRAUTH_ABI)),
	};
	s = macho_arch_name_for_mach_header((const struct mach_header *)&mh64_cigam);
	check(s != NULL && strcmp(s, "arm64e") == 0, "arch_name_for_mach_header 64-bit MH_CIGAM_64");

	uint32_t bad_magic = 0xdeadbeef;
	check(macho_arch_name_for_mach_header((const struct mach_header *)&bad_magic) == NULL,
	      "arch_name_for_mach_header invalid magic (4-byte safe)");
}

#define SLICE 4096

int main(void)
{
	test_arch_names();

	const struct mach_header *self_mh = (const struct mach_header *)_dyld_get_image_header(0);
	cpu_type_t host_ct = self_mh->cputype;
	cpu_subtype_t host_cs = self_mh->cpusubtype;
	cpu_type_t other_ct = (host_ct == CPU_TYPE_ARM64) ? CPU_TYPE_X86_64 : CPU_TYPE_ARM64;
	cpu_subtype_t other_cs = (other_ct == CPU_TYPE_X86_64) ? CPU_SUBTYPE_X86_64_ALL : CPU_SUBTYPE_ARM64_ALL;

	char dir[] = "/tmp/libmacho-utils-XXXXXX";
	if (!mkdtemp(dir))
		return 2;
	char path[256];

	/* Thin 64-bit Mach-O */
	uint8_t thin[SLICE];
	make_thin64(thin, sizeof(thin), host_ct, host_cs, 0xA1);
	snprintf(path, sizeof(path), "%s/thin", dir);
	write_file(path, thin, sizeof(thin));

	__block int calls = 0;
	__block uint64_t got_off = 999;
	__block size_t got_sz = 0;
	__block uint8_t got_mark = 0;
	int r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)stop;
		calls++;
		got_off = off;
		got_sz = sz;
		got_mark = ((const uint8_t *)mh)[sizeof(struct mach_header_64)];
	});
	check(r == 0 && calls == 1 && got_off == 0 && got_sz == SLICE && got_mark == 0xA1,
	      "for_each_slice thin host Mach-O");
	check(macho_for_each_slice(path, NULL) == 0, "for_each_slice NULL callback on thin");

	/* Thin 32-bit MH_MAGIC (i386) */
	uint8_t thin32[SLICE];
	make_thin32(thin32, sizeof(thin32), CPU_TYPE_I386, CPU_SUBTYPE_I386_ALL, 0xA3);
	snprintf(path, sizeof(path), "%s/thin32", dir);
	write_file(path, thin32, sizeof(thin32));
	calls = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)stop;
		calls++;
		got_off = off;
		got_sz = sz;
	});
	check(r == 0 && calls == 1 && got_off == 0 && got_sz == SLICE,
	      "for_each_slice thin 32-bit MH_MAGIC");

	/* Thin swapped 32-bit (MH_CIGAM) and 64-bit (MH_CIGAM_64) */
	uint8_t thin_swap[SLICE];
	make_thin32_swapped(thin_swap, sizeof(thin_swap), CPU_TYPE_POWERPC, CPU_SUBTYPE_POWERPC_ALL, 0xA2);
	snprintf(path, sizeof(path), "%s/thin-cigam", dir);
	write_file(path, thin_swap, sizeof(thin_swap));
	calls = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)stop;
		calls++;
		got_off = off;
		got_sz = sz;
	});
	check(r == 0 && calls == 1 && got_off == 0 && got_sz == SLICE,
	      "for_each_slice thin MH_CIGAM");
	check(macho_best_slice(path, NULL) == EBADARCH, "best_slice on swapped ppc returns EBADARCH");

	uint8_t thin_swap64[SLICE];
	make_thin64_swapped(thin_swap64, sizeof(thin_swap64), CPU_TYPE_POWERPC64, CPU_SUBTYPE_POWERPC_ALL, 0xA4);
	snprintf(path, sizeof(path), "%s/thin-cigam64", dir);
	write_file(path, thin_swap64, sizeof(thin_swap64));
	check(macho_for_each_slice(path, NULL) == 0, "for_each_slice thin MH_CIGAM_64");
	check(macho_best_slice(path, NULL) == EBADARCH, "best_slice on swapped ppc64 returns EBADARCH");

	/* Fat32 with 3 slices: other_ct, host_ct, and swapped ppc */
	uint8_t fat32[4 * SLICE];
	memset(fat32, 0, sizeof(fat32));
	put_be32(fat32, FAT_MAGIC);
	put_be32(fat32 + 4, 3);
	put_be32(fat32 + 8, (uint32_t)other_ct);
	put_be32(fat32 + 12, (uint32_t)other_cs);
	put_be32(fat32 + 16, SLICE);
	put_be32(fat32 + 20, SLICE);
	put_be32(fat32 + 24, 12);
	put_be32(fat32 + 28, (uint32_t)host_ct);
	put_be32(fat32 + 32, (uint32_t)host_cs);
	put_be32(fat32 + 36, 2 * SLICE);
	put_be32(fat32 + 40, SLICE);
	put_be32(fat32 + 44, 12);
	put_be32(fat32 + 48, (uint32_t)CPU_TYPE_POWERPC);
	put_be32(fat32 + 52, (uint32_t)CPU_SUBTYPE_POWERPC_ALL);
	put_be32(fat32 + 56, 3 * SLICE);
	put_be32(fat32 + 60, SLICE);
	put_be32(fat32 + 64, 12);
	make_thin64(fat32 + SLICE, SLICE, other_ct, other_cs, 0xB1);
	make_thin64(fat32 + 2 * SLICE, SLICE, host_ct, host_cs, 0xB2);
	make_thin32_swapped(fat32 + 3 * SLICE, SLICE, CPU_TYPE_POWERPC, CPU_SUBTYPE_POWERPC_ALL, 0xB3);
	snprintf(path, sizeof(path), "%s/fat32", dir);
	write_file(path, fat32, sizeof(fat32));

	static uint64_t offs[4];
	memset(offs, 0, sizeof(offs));
	calls = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)sz;
		(void)stop;
		if (calls < 4)
			offs[calls] = off;
		calls++;
	});
	check(r == 0 && calls == 3 && offs[0] == SLICE && offs[1] == 2 * SLICE && offs[2] == 3 * SLICE,
	      "for_each_slice fat32 visits all 3 slices in header order");

	calls = 0;
	got_off = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)sz;
		calls++;
		got_off = off;
		*stop = true;
	});
	check(r == 0 && calls == 1 && got_off == SLICE,
	      "for_each_slice *stop = true stops after 1st slice");

	calls = 0;
	r = macho_best_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz) {
		calls++;
		got_off = off;
		got_sz = sz;
		got_mark = ((const uint8_t *)mh)[sizeof(struct mach_header_64)];
	});
	check(r == 0 && calls == 1 && got_off == 2 * SLICE && got_sz == SLICE && got_mark == 0xB2,
	      "best_slice fat32 selects host slice");
	check(macho_best_slice(path, NULL) == 0, "best_slice NULL callback returns 0 when loadable");

	/* Fat64 with 2 slices (other_ct then host_ct) */
	uint8_t fat64[3 * SLICE];
	memset(fat64, 0, sizeof(fat64));
	put_be32(fat64, FAT_MAGIC_64);
	put_be32(fat64 + 4, 2);
	put_be32(fat64 + 8, (uint32_t)other_ct);
	put_be32(fat64 + 12, (uint32_t)other_cs);
	put_be64(fat64 + 16, SLICE);
	put_be64(fat64 + 24, SLICE);
	put_be32(fat64 + 32, 12);
	put_be32(fat64 + 40, (uint32_t)host_ct);
	put_be32(fat64 + 44, (uint32_t)host_cs);
	put_be64(fat64 + 48, 2 * SLICE);
	put_be64(fat64 + 56, SLICE);
	put_be32(fat64 + 64, 12);
	make_thin64(fat64 + SLICE, SLICE, other_ct, other_cs, 0xC1);
	make_thin64(fat64 + 2 * SLICE, SLICE, host_ct, host_cs, 0xC2);
	snprintf(path, sizeof(path), "%s/fat64", dir);
	write_file(path, fat64, sizeof(fat64));

	int fd = open(path, O_RDONLY);
	calls = 0;
	r = macho_for_each_slice_in_fd(fd, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)off;
		(void)sz;
		(void)stop;
		calls++;
	});
	check(r == 0 && calls == 2, "for_each_slice_in_fd fat64 visits 2 slices");

	calls = 0;
	r = macho_best_slice_in_fd(fd, ^(const struct mach_header *mh, uint64_t off, size_t sz) {
		(void)sz;
		calls++;
		got_off = off;
		got_mark = ((const uint8_t *)mh)[sizeof(struct mach_header_64)];
	});
	check(r == 0 && calls == 1 && got_off == 2 * SLICE && got_mark == 0xC2,
	      "best_slice_in_fd fat64 selects host slice");
	close(fd);
	check(macho_for_each_slice_in_fd(fd, NULL) == EBADF, "for_each_slice_in_fd closed fd -> EBADF");
	check(macho_best_slice_in_fd(-1, NULL) == EBADF, "best_slice_in_fd -1 -> EBADF");

	/* Fat with only non-host slice -> EBADARCH */
	uint8_t fat_other[2 * SLICE];
	memset(fat_other, 0, sizeof(fat_other));
	put_be32(fat_other, FAT_MAGIC);
	put_be32(fat_other + 4, 1);
	put_be32(fat_other + 8, (uint32_t)other_ct);
	put_be32(fat_other + 12, (uint32_t)other_cs);
	put_be32(fat_other + 16, SLICE);
	put_be32(fat_other + 20, SLICE);
	put_be32(fat_other + 24, 12);
	make_thin64(fat_other + SLICE, SLICE, other_ct, other_cs, 0xD1);
	snprintf(path, sizeof(path), "%s/fat-other", dir);
	write_file(path, fat_other, sizeof(fat_other));
	calls = 0;
	r = macho_best_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz) {
		(void)mh;
		(void)off;
		(void)sz;
		calls++;
	});
	check(r == EBADARCH && calls == 0, "best_slice non-host arch -> EBADARCH without callback");

	/* On non-arm64e arm64 host, arm64e-only must NOT match while arm64_v8 must match */
	if (host_ct == CPU_TYPE_ARM64 && (host_cs & ~CPU_SUBTYPE_MASK) != CPU_SUBTYPE_ARM64E) {
		uint8_t thin_arm64e[SLICE];
		make_thin64(thin_arm64e, sizeof(thin_arm64e), CPU_TYPE_ARM64,
		            (cpu_subtype_t)(CPU_SUBTYPE_ARM64E | CPU_SUBTYPE_PTRAUTH_ABI), 0xE1);
		snprintf(path, sizeof(path), "%s/thin-arm64e", dir);
		write_file(path, thin_arm64e, sizeof(thin_arm64e));
		check(macho_best_slice(path, NULL) == EBADARCH,
		      "best_slice arm64e-only on plain arm64 host -> EBADARCH");

		uint8_t thin_v8[SLICE];
		make_thin64(thin_v8, sizeof(thin_v8), CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64_V8, 0xE2);
		snprintf(path, sizeof(path), "%s/thin-arm64v8", dir);
		write_file(path, thin_v8, sizeof(thin_v8));
		check(macho_best_slice(path, NULL) == 0,
		      "best_slice arm64_v8 on plain arm64 host -> 0");
	}

	/* best_slice rejects non-loadable filetypes & foreign platforms */
	uint8_t thin_obj[SLICE];
	make_thin64(thin_obj, sizeof(thin_obj), host_ct, host_cs, 0);
	((struct mach_header_64 *)thin_obj)->filetype = MH_OBJECT;
	snprintf(path, sizeof(path), "%s/thin-obj", dir);
	write_file(path, thin_obj, sizeof(thin_obj));
	check(macho_best_slice(path, NULL) == EBADARCH, "best_slice MH_OBJECT -> EBADARCH");

	uint8_t thin_ios[SLICE];
	make_thin64(thin_ios, sizeof(thin_ios), host_ct, host_cs, 0);
	add_build_version_cmd(thin_ios, PLATFORM_IOS);
	snprintf(path, sizeof(path), "%s/thin-ios", dir);
	write_file(path, thin_ios, sizeof(thin_ios));
	check(macho_best_slice(path, NULL) == EBADARCH, "best_slice PLATFORM_IOS -> EBADARCH");

	uint8_t thin_macos[SLICE];
	make_thin64(thin_macos, sizeof(thin_macos), host_ct, host_cs, 0);
	add_build_version_cmd(thin_macos, PLATFORM_MACOS);
	snprintf(path, sizeof(path), "%s/thin-macos", dir);
	write_file(path, thin_macos, sizeof(thin_macos));
	check(macho_best_slice(path, NULL) == 0, "best_slice PLATFORM_MACOS -> 0");

	uint8_t thin_cat_exec[SLICE];
	make_thin64(thin_cat_exec, sizeof(thin_cat_exec), host_ct, host_cs, 0);
	((struct mach_header_64 *)thin_cat_exec)->filetype = MH_EXECUTE;
	add_build_version_cmd(thin_cat_exec, PLATFORM_MACCATALYST);
	snprintf(path, sizeof(path), "%s/thin-cat-exec", dir);
	write_file(path, thin_cat_exec, sizeof(thin_cat_exec));
	check(macho_best_slice(path, NULL) == 0,
	      "best_slice PLATFORM_MACCATALYST MH_EXECUTE -> 0");

	uint8_t thin_cat_dylib[SLICE];
	make_thin64(thin_cat_dylib, sizeof(thin_cat_dylib), host_ct, host_cs, 0);
	add_build_version_cmd(thin_cat_dylib, PLATFORM_MACCATALYST);
	snprintf(path, sizeof(path), "%s/thin-cat-dylib", dir);
	write_file(path, thin_cat_dylib, sizeof(thin_cat_dylib));
	check(macho_best_slice(path, NULL) == EBADARCH,
	      "best_slice PLATFORM_MACCATALYST MH_DYLIB -> EBADARCH");

	/* 32-bit magic paired with 64-bit cputype must be rejected by best_slice */
	uint8_t thin_bad32[SLICE];
	make_thin32(thin_bad32, sizeof(thin_bad32), host_ct, host_cs, 0);
	snprintf(path, sizeof(path), "%s/thin-bad32", dir);
	write_file(path, thin_bad32, sizeof(thin_bad32));
	if (host_ct & CPU_ARCH_ABI64)
		check(macho_best_slice(path, NULL) == EBADARCH, "best_slice MH_MAGIC with 64-bit cputype -> EBADARCH");

	/* NULL path, missing path, non-Mach-O, empty/short file, directory, LE 0xbebafeca */
	const char *volatile null_path = NULL;
	check(macho_for_each_slice(null_path, NULL) == EINVAL, "for_each_slice NULL path -> EINVAL");
	check(macho_best_slice(null_path, NULL) == EINVAL, "best_slice NULL path -> EINVAL");
	check(macho_for_each_slice("/tmp/nonexistent-libmacho-utils-file", NULL) == ENOENT,
	      "missing path -> ENOENT");
	check(macho_best_slice("/tmp/nonexistent-libmacho-utils-file", NULL) == ENOENT,
	      "best_slice missing path -> ENOENT");
	check(macho_for_each_slice(dir, NULL) == EFTYPE, "directory -> EFTYPE");

	snprintf(path, sizeof(path), "%s/empty", dir);
	write_file(path, "", 0);
	check(macho_for_each_slice(path, NULL) == EFTYPE, "empty 0-byte file -> EFTYPE");

	snprintf(path, sizeof(path), "%s/text", dir);
	write_file(path, "hello world\n", 12);
	check(macho_for_each_slice(path, NULL) == EFTYPE, "non-Mach-O text -> EFTYPE");
	check(macho_best_slice(path, NULL) == EFTYPE, "best_slice non-Mach-O text -> EFTYPE");

	snprintf(path, sizeof(path), "%s/short", dir);
	write_file(path, "\xfe\xed", 2);
	check(macho_for_each_slice(path, NULL) == EFTYPE, "short 2-byte file -> EFTYPE");

	uint8_t le_fat[16];
	memset(le_fat, 0, sizeof(le_fat));
	uint32_t host_le_magic = FAT_MAGIC;
	memcpy(le_fat, &host_le_magic, sizeof(host_le_magic));
	snprintf(path, sizeof(path), "%s/le-fat-magic", dir);
	write_file(path, le_fat, sizeof(le_fat));
	check(macho_for_each_slice(path, NULL) == EFTYPE, "little-endian FAT_MAGIC bytes -> EFTYPE");

	/* Truncated / malformed thin Mach-O and load_command validation */
	snprintf(path, sizeof(path), "%s/trunc", dir);
	write_file(path, thin, 16);
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "truncated thin header -> EBADMACHO");

	uint8_t bad_cmds[SLICE];
	make_thin64(bad_cmds, sizeof(bad_cmds), host_ct, host_cs, 0);
	((struct mach_header_64 *)bad_cmds)->sizeofcmds = SLICE * 2;
	snprintf(path, sizeof(path), "%s/badcmds", dir);
	write_file(path, bad_cmds, sizeof(bad_cmds));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "sizeofcmds > file -> EBADMACHO");

	uint8_t zero_lc[SLICE];
	make_thin64(zero_lc, sizeof(zero_lc), host_ct, host_cs, 0);
	((struct mach_header_64 *)zero_lc)->ncmds = 1;
	((struct mach_header_64 *)zero_lc)->sizeofcmds = 16;
	snprintf(path, sizeof(path), "%s/zero-lc", dir);
	write_file(path, zero_lc, sizeof(zero_lc));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "load_command cmdsize == 0 -> EBADMACHO");

	/* Malformed fat files: nfat_arch == 0, overlap header, overlap slices, mismatch, dup, align */
	uint8_t fat_zero[SLICE];
	memset(fat_zero, 0, sizeof(fat_zero));
	put_be32(fat_zero, FAT_MAGIC);
	put_be32(fat_zero + 4, 0);
	snprintf(path, sizeof(path), "%s/fat-zero", dir);
	write_file(path, fat_zero, sizeof(fat_zero));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "nfat_arch == 0 -> EBADMACHO");

	uint8_t fat_bad[3 * SLICE];
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 2);
	/* slice 1 overlaps slice 0 */
	put_be32(fat_bad + 36, SLICE + 1024);
	put_be32(fat_bad + 44, 10);
	make_thin64(fat_bad + SLICE + 1024, SLICE, host_ct, host_cs, 0xF1);
	snprintf(path, sizeof(path), "%s/fat-overlap", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	calls = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)off;
		(void)sz;
		(void)stop;
		calls++;
	});
	check(r == EBADMACHO && calls == 0, "overlapping fat slices -> EBADMACHO, 0 callbacks");

	/* slice 0 overlaps fat header */
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 1);
	put_be32(fat_bad + 16, 16);
	put_be32(fat_bad + 24, 4);
	make_thin64(fat_bad + 16, SLICE, host_ct, host_cs, 0xF2);
	snprintf(path, sizeof(path), "%s/fat-hdr-overlap", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "slice overlapping fat header -> EBADMACHO");

	/* slice 0 valid, slice 1 invalid -> EBADMACHO and 0 callbacks */
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 2);
	fat_bad[2 * SLICE] = 0;
	snprintf(path, sizeof(path), "%s/fat-second-bad", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	calls = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)off;
		(void)sz;
		(void)stop;
		calls++;
	});
	check(r == EBADMACHO && calls == 0, "slice 1 malformed -> EBADMACHO without calling slice 0");

	/* fat_arch cputype != mach_header cputype -> EBADMACHO */
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 1);
	make_thin64(fat_bad + SLICE, SLICE, host_ct, host_cs, 0xF3);
	snprintf(path, sizeof(path), "%s/fat-arch-mismatch", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "fat_arch vs mach_header mismatch -> EBADMACHO");

	/* duplicate (cputype, cpusubtype) tuple -> EBADMACHO */
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 2);
	put_be32(fat_bad + 28, (uint32_t)other_ct);
	put_be32(fat_bad + 32, (uint32_t)other_cs);
	make_thin64(fat_bad + 2 * SLICE, SLICE, other_ct, other_cs, 0xF4);
	snprintf(path, sizeof(path), "%s/fat-dup-arch", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "duplicate (cputype, cpusubtype) -> EBADMACHO");

	/* alignment mismatch: off=4096 with align=14 (16384) -> EBADMACHO */
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 1);
	put_be32(fat_bad + 24, 14);
	snprintf(path, sizeof(path), "%s/fat-align-mismatch", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "fat offset not aligned to 2^align -> EBADMACHO");

	/* uint64 overflow in fat64 offset + size */
	uint8_t fat64_ovf[2 * SLICE];
	memcpy(fat64_ovf, fat64, sizeof(fat64_ovf));
	put_be32(fat64_ovf + 4, 1);
	put_be64(fat64_ovf + 16, SLICE);
	put_be64(fat64_ovf + 24, UINT64_MAX - 16);
	snprintf(path, sizeof(path), "%s/fat64-ovf", dir);
	write_file(path, fat64_ovf, sizeof(fat64_ovf));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "fat64 offset+size overflow -> EBADMACHO");

	/* excessive align > 30 */
	memcpy(fat_bad, fat32, sizeof(fat_bad));
	put_be32(fat_bad + 4, 1);
	put_be32(fat_bad + 24, 31);
	snprintf(path, sizeof(path), "%s/fat-bad-align", dir);
	write_file(path, fat_bad, sizeof(fat_bad));
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "fat align > 30 -> EBADMACHO");

	/* narch > 64 (68 slices) exercises heap/qsort path for both valid and duplicate/overlap */
	uint32_t many = 68;
	size_t many_hdr_end = sizeof(struct fat_header) + many * sizeof(struct fat_arch);
	size_t many_slice_base = (many_hdr_end + 63) & ~(size_t)63;
	size_t many_sz = many_slice_base + many * 64;
	uint8_t *fat_many = (uint8_t *)calloc(1, many_sz);
	if (!fat_many)
		return 2;
	put_be32(fat_many, FAT_MAGIC);
	put_be32(fat_many + 4, many);
	for (uint32_t i = 0; i < many; i++) {
		size_t off = many_slice_base + i * 64;
		put_be32(fat_many + 8 + i * 20, (uint32_t)CPU_TYPE_I386);
		put_be32(fat_many + 12 + i * 20, i);
		put_be32(fat_many + 16 + i * 20, (uint32_t)off);
		put_be32(fat_many + 20 + i * 20, 64);
		put_be32(fat_many + 24 + i * 20, 6);
		make_thin32(fat_many + off, 64, CPU_TYPE_I386, (cpu_subtype_t)i, (uint8_t)i);
	}
	snprintf(path, sizeof(path), "%s/fat-many-ok", dir);
	write_file(path, fat_many, many_sz);
	calls = 0;
	r = macho_for_each_slice(path, ^(const struct mach_header *mh, uint64_t off, size_t sz, bool *stop) {
		(void)mh;
		(void)off;
		(void)sz;
		(void)stop;
		calls++;
	});
	check(r == 0 && calls == (int)many, "narch > 64 valid fat32 visits all 68 slices");

	/* duplicate arch in narch > 64 */
	put_be32(fat_many + 12 + (many - 1) * 20, 0);
	make_thin32(fat_many + many_slice_base + (many - 1) * 64, 64, CPU_TYPE_I386, 0, 0);
	snprintf(path, sizeof(path), "%s/fat-many-dup", dir);
	write_file(path, fat_many, many_sz);
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "narch > 64 duplicate arch -> EBADMACHO");

	/* overlapping slice in narch > 64: widen slice (many - 2) into slice (many - 1) */
	put_be32(fat_many + 12 + (many - 1) * 20, many - 1);
	make_thin32(fat_many + many_slice_base + (many - 1) * 64, 64, CPU_TYPE_I386, (cpu_subtype_t)(many - 1), 0);
	put_be32(fat_many + 20 + (many - 2) * 20, 128);
	snprintf(path, sizeof(path), "%s/fat-many-ovl", dir);
	write_file(path, fat_many, many_sz);
	check(macho_for_each_slice(path, NULL) == EBADMACHO, "narch > 64 overlap -> EBADMACHO");
	free(fat_many);

	char cmd[300];
	snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
	system(cmd);
	return fail;
}
