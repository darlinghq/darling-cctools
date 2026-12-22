project(cctools_misc)

# To avoid name conflicts with tools from cctools-port
FUNCTION(add_cctools_misc exe)
	add_darling_executable(${exe}_cctools_misc ${exe}.c)
	target_link_libraries(${exe}_cctools_misc libstuff)
	set_target_properties(${exe}_cctools_misc
		PROPERTIES OUTPUT_NAME ${exe})
	install(TARGETS ${exe}_cctools_misc
		DESTINATION ${CCTOOLS_INSTALL_DEST})
ENDFUNCTION(add_cctools_misc)

add_cctools_misc(lipo)
add_cctools_misc(strings)
add_cctools_misc(size)
add_cctools_misc(strip)
add_cctools_misc(segedit)
add_cctools_misc(install_name_tool)
add_cctools_misc(codesign_allocate)
add_cctools_misc(ctf_insert)
add_cctools_misc(bitcode_strip)
add_cctools_misc(nm)

add_cctools_misc(libtool)
target_sources(libtool_cctools_misc PRIVATE ../darling/make_obj_file.c)
target_include_directories(libtool_cctools_misc PRIVATE ../darling/include)

# vtool is different (no libstuff)
add_darling_executable(vtool_cctools_misc vtool.c)
set_target_properties(vtool_cctools_misc PROPERTIES OUTPUT_NAME vtool)
install(TARGETS vtool_cctools_misc DESTINATION ${CCTOOLS_INSTALL_DEST})

# TODO: nmedit -- strip with -DNMEDIT
