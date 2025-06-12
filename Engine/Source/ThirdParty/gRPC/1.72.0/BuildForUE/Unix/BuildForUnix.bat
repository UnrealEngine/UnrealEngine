@rem Copyright Epic Games, Inc. All Rights Reserved.
@echo off

set ARCHS=x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi

set LIB_ROOT=%~dp0..\..
set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty

SETLOCAL ENABLEDELAYEDEXPANSION
for %%a in (%ARCHS%) do (
	set CMAKE_ADDITIONAL_ARGUMENTS=-DCMAKE_CXX_STANDARD=17 -DgRPC_BUILD_GRPC_CPP_PLUGIN=OFF -DgRPC_BUILD_GRPC_CSHARP_PLUGIN=OFF -DgRPC_BUILD_GRPC_NODE_PLUGIN=OFF -DgRPC_BUILD_GRPC_OBJECTIVE_C_PLUGIN=OFF -DgRPC_BUILD_GRPC_PHP_PLUGIN=OFF -DgRPC_BUILD_GRPC_PYTHON_PLUGIN=OFF -DgRPC_BUILD_GRPC_RUBY_PLUGIN=OFF -DgRPC_MSVC_STATIC_RUNTIME=OFF -DBUILD_WITH_LIBCXX=ON  -DgRPC_INSTALL=OFF -DCMAKE_PROGRAM_PATH=%THIRDPARTY_ROOT%\gRPC\1.72.0\bin\Win64\x64\Release;%THIRDPARTY_ROOT%\Protobuf\30.0\bin\Win64\x64\Release
	set CMAKE_ABSL_ARGUMENTS=-DgRPC_ABSL_PROVIDER=package -Dabsl_DIR=%THIRDPARTY_ROOT%\abseil\20240722.0\lib\Unix\%%a\Release\cmake\absl
	set CMAKE_RE2_ARGUMENTS=-DgRPC_RE2_PROVIDER=package -DRE2_INCLUDE_DIR=%THIRDPARTY_ROOT%\Re2\2022-06-01\include -DRE2_LIBRARY_RELEASE=%THIRDPARTY_ROOT%\Re2\2022-06-01\lib\Unix\%%a\Release\libre2.a
	set CMAKE_ZLIB_ARGUMENTS=-DgRPC_ZLIB_PROVIDER=package -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\1.3\include -DZLIB_LIBRARY_RELEASE=%THIRDPARTY_ROOT%\zlib\1.3\lib\Unix\%%a\Release\libz.a -DZLIB_LIBRARY_DEBUG=%THIRDPARTY_ROOT%\zlib\1.3\lib\Unix\%%a\Release\libz.a
	set CMAKE_SSL_ARGUMENTS=-DgRPC_SSL_PROVIDER=package -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\include\Unix -DLIB_EAY_DEBUG=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libcrypto.a -DLIB_EAY_RELEASE=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libcrypto.a -DSSL_EAY_DEBUG=%THIRDPARTY_ROOT%\OpenSSL\3.3.0\lib\Unix\%%a\libssl.a -DSSL_EAY_DEBUG=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libssl.a -DSSL_EAY_RELEASE=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libssl.a -DOPENSSL_CRYPTO_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libcrypto.a -DOPENSSL_SSL_LIBRARY=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libssl.a 
	set CMAKE_PROTOBUF_ARGUMENTS=-DgRPC_PROTOBUF_PROVIDER=package -DProtobuf_DIR=%THIRDPARTY_ROOT%\Protobuf\30.0\lib\Unix\%%a\Release\cmake\protobuf -Dutf8_range_DIR=%THIRDPARTY_ROOT%\Protobuf\30.0\lib\Unix\%%a\Release\cmake\utf8_range -DgRPC_PROTOBUF_PACKAGE_TYPE=CONFIG
	@rem set CMAKE_PROTOBUF_ARGUMENTS=-DgRPC_PROTOBUF_PROVIDER=package -DProtobuf_LIBRARIES=%THIRDPARTY_ROOT%\Protobuf\30.0\lib\Unix\%%a\Release\libprotobuf.a -DProtobuf_INCLUDE_DIR=%THIRDPARTY_ROOT%\Protobuf\30.0\include -DProtobuf_PROTOC_LIBRARY=%THIRDPARTY_ROOT%\Protobuf\30.0\lib\Unix\%%a\libprotoc.a
	set CMAKE_CARES_ARGUMENTS=-DgRPC_CARES_PROVIDER=package -Dc-ares_INCLUDE_DIR=%THIRDPARTY_ROOT%\cares\1.19.1\include -Dc-ares_LIBRARY=%THIRDPARTY_ROOT%\cares\1.19.1\lib\Unix\%%a\Release\libcares.a
	call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=%%a -TargetLibSourcePath=%LIB_ROOT%\src -TargetLib=gRPC -TargetLibVersion=1.72.0 -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=Ninja -CMakeAdditionalArguments="!CMAKE_ADDITIONAL_ARGUMENTS! !CMAKE_ZLIB_ARGUMENTS! !CMAKE_ABSL_ARGUMENTS! !CMAKE_SSL_ARGUMENTS! !CMAKE_PROTOBUF_ARGUMENTS! !CMAKE_RE2_ARGUMENTS! !CMAKE_CARES_ARGUMENTS!" -SkipCreateChangelist -SkipCleanup || exit /b
)
