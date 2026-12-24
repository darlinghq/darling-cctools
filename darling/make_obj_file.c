/*
 * make_obj_file_with_linker_options() of <mach-o/cctools_helpers.h>. Apple builds it from dyld's C++ Mach-O writer
 * (dyld, other-tools/make_obj_file.cpp); this is the same object file written directly: a header and one
 * LC_LINKER_OPTION per library and framework.
 */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <mach-o/loader.h>
#include <mach-o/cctools_helpers.h>

#include "stuff/errors.h"

/* The size of the load command for strings of this many bytes, NULs included */
static uint32_t option_size(int is64, size_t strings)
{
	uint32_t align = is64 ? 8 : 4;
	return (uint32_t)((sizeof(struct linker_option_command) + strings + align - 1) & ~(size_t)(align - 1));
}

static uint8_t* add_option(uint8_t* p, int is64, const char* first, const char* second)
{
	/* "-lfoo" is one string, "-framework" "Foo" are two */
	int joined = strcmp(first, "-l") == 0;
	size_t first_len = strlen(first) + (joined ? 0 : 1);
	struct linker_option_command* command = (struct linker_option_command*)p;

	command->cmd = LC_LINKER_OPTION;
	command->cmdsize = option_size(is64, first_len + strlen(second) + 1);
	command->count = joined ? 1 : 2;
	strcpy((char*)(command + 1), first);
	strcpy((char*)(command + 1) + first_len, second);
	return p + command->cmdsize;
}

void make_obj_file_with_linker_options(uint32_t cpu_type, uint32_t cpu_subtype,
	uint32_t libHintCount, const char* libNames[],
	uint32_t frameworkHintCount, const char* frameworkNames[],
	char outPath[PATH_MAX])
{
	int is64 = (cpu_type & CPU_ARCH_ABI64) != 0;
	size_t header_size = is64 ? sizeof(struct mach_header_64) : sizeof(struct mach_header);
	uint32_t commands_size = 0;

	for (uint32_t i = 0; i < libHintCount; i++)
		commands_size += option_size(is64, strlen("-l") + strlen(libNames[i]) + 1);
	for (uint32_t i = 0; i < frameworkHintCount; i++)
		commands_size += option_size(is64, sizeof("-framework") + strlen(frameworkNames[i]) + 1);

	size_t size = header_size + commands_size;
	uint8_t* buffer = calloc(1, size);
	if (buffer == NULL)
		system_fatal("can't allocate the object file of the linker options");

	/* the fields of mach_header_64 up to its last one are those of mach_header */
	struct mach_header* header = (struct mach_header*)buffer;
	header->magic = is64 ? MH_MAGIC_64 : MH_MAGIC;
	header->cputype = cpu_type;
	header->cpusubtype = cpu_subtype;
	header->filetype = MH_OBJECT;
	header->ncmds = libHintCount + frameworkHintCount;
	header->sizeofcmds = commands_size;

	uint8_t* p = buffer + header_size;
	for (uint32_t i = 0; i < libHintCount; i++)
		p = add_option(p, is64, "-l", libNames[i]);
	for (uint32_t i = 0; i < frameworkHintCount; i++)
		p = add_option(p, is64, "-framework", frameworkNames[i]);

	const char* dir = getenv("TMPDIR");
	if (snprintf(outPath, PATH_MAX, "%s/libtool-options-XXXXXX", dir != NULL && *dir != '\0' ? dir : "/tmp") >= PATH_MAX)
		fatal("TMPDIR is too long: %s", dir);
	int fd = mkstemp(outPath);
	if (fd == -1)
		system_fatal("can't create the object file of the linker options: %s", outPath);
	for (size_t done = 0; done < size;) {
		ssize_t n = write(fd, buffer + done, size - done);
		if (n <= 0)
			system_fatal("can't write the object file of the linker options: %s", outPath);
		done += (size_t)n;
	}
	if (close(fd) != 0)
		system_fatal("can't close the object file of the linker options: %s", outPath);
	free(buffer);
}
