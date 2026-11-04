# Included after Dawn's top-level project() through CMAKE_PROJECT_INCLUDE (BuildForMac.sh).
# Dawn sets CMAKE_RUNTIME_OUTPUT_DIRECTORY to its build tree after project(), so BuildCMakeLib's bin path does not reach the
# tint executable, which would be deleted with Intermediate; point the target at UE_TINT_BIN.
# The UE toolchain file sets CMAKE_C_FLAGS/CMAKE_CXX_FLAGS in the cache with FORCE, so CMAKE_<LANG>_FLAGS_INIT never reaches
# the compile line; the prefix map that keeps machine paths out of __FILE__ (Tint's ICE messages quote it) is added here.
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL set_target_properties tint_cmd_tint_cmd PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${UE_TINT_BIN})
add_compile_options(-ffile-prefix-map=${UE_PREFIX_MAP}/=)
# The toolchain compiles with -g, so ld64 writes a debug map (N_SO/N_OSO stabs) naming the build tree's objects and
# directories: absolute machine paths that strings(1) does not show, and that point at files deleted with Intermediate.
# -S leaves the debug map out; the code and the exported symbols are unchanged.
add_link_options(-Wl,-S)
