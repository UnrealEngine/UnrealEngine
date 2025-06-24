#----------------------------------------------------------------
# Generated CMake target import file for configuration "Release".
#----------------------------------------------------------------

# Commands may need to know the format version.
set(CMAKE_IMPORT_FILE_VERSION 1)

# Import target "gRPC::grpc_cpp_plugin" for configuration "Release"
set_property(TARGET gRPC::grpc_cpp_plugin APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
set_target_properties(gRPC::grpc_cpp_plugin PROPERTIES
  IMPORTED_LOCATION_RELEASE "D:/fn/main/Engine/Source/ThirdParty/gRPC/1.72.1/BuildForUE/Unix/../../bin/Unix/x86_64-unknown-linux-gnu/Release/grpc_cpp_plugin"
  )

list(APPEND _cmake_import_check_targets gRPC::grpc_cpp_plugin )
list(APPEND _cmake_import_check_files_for_gRPC::grpc_cpp_plugin "D:/fn/main/Engine/Source/ThirdParty/gRPC/1.72.1/BuildForUE/Unix/../../bin/Unix/x86_64-unknown-linux-gnu/Release/grpc_cpp_plugin" )

# Commands beyond this point should not need to know the version.
set(CMAKE_IMPORT_FILE_VERSION)
