project(otool)

set(otool_sources
	main.c
	ofile_print.c
	i386_disasm.c
	arm_disasm.c
	print_objc.c
	print_objc2_32bit.c
	print_objc2_64bit.c
	print_bitcode.c
	coff_print.c
	arm64_disasm.c
	dyld_bind_info.c
	print_objc2_util.c
)

add_darling_executable(otool ${otool_sources})
target_link_libraries(otool libstuff cxx objc)

install(TARGETS otool DESTINATION ${CCTOOLS_INSTALL_DEST})
