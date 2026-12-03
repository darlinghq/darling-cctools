// swap_fileset_entry_command() of <mach-o/swap.h> byte-swaps every field of an LC_FILESET_ENTRY command, and swapping twice
// restores it.
//   clang -I<tree>/src/external/cctools/include -o /tmp/swap-fileset-entry tests/swap-fileset-entry.c libmacho.dylib
// Exits non-zero on failure.
#include <mach-o/loader.h>
#include <mach-o/swap.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int fail;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	fail |= !ok;
}

int main(void)
{
	struct fileset_entry_command lc = {
		.cmd = 0x80000035, .cmdsize = 0x20, .vmaddr = 0x0102030405060708ULL, .fileoff = 0x1112131415161718ULL,
		.entry_id = { .offset = 0x28 }, .reserved = 0xa1a2a3a4,
	};
	struct fileset_entry_command orig = lc;
	swap_fileset_entry_command(&lc, NX_LittleEndian);
	check(lc.cmd == 0x35000080 && lc.cmdsize == 0x20000000, "cmd and cmdsize are swapped");
	check(lc.vmaddr == 0x0807060504030201ULL && lc.fileoff == 0x1817161514131211ULL, "vmaddr and fileoff are swapped as 64-bit values");
	check(lc.entry_id.offset == 0x28000000 && lc.reserved == 0xa4a3a2a1, "entry_id offset and reserved are swapped");
	swap_fileset_entry_command(&lc, NX_LittleEndian);
	check(memcmp(&lc, &orig, sizeof(lc)) == 0, "swapping twice restores the command");
	return fail;
}
