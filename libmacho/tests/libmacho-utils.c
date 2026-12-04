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


	char cmd[300];
	snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
	system(cmd);
	return fail;
}
