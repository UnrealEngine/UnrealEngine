@rem Copyright Epic Games, Inc. All Rights Reserved.
@rem @echo off

set ARCHS=x86_64-unknown-linux-gnu aarch64-unknown-linux-gnueabi

set LIB_ROOT=%~dp0..\..
set ENGINE_ROOT=%~dp0..\..\..\..\..\..
set THIRDPARTY_ROOT=%ENGINE_ROOT%\Source\ThirdParty

for %%a in (%ARCHS%) do (
	set CMAKE_ADDITIONAL_ARGUMENTS=-DCMAKE_CXX_STANDARD=17 -DCMAKE_INSTALL_PREFIX=%LIB_ROOT% -DCMAKE_INSTALL_LIBDIR=lib\Unix\%%a\Release -DCMAKE_INSTALL_BINDIR=bin\Unix\%%a\Release -DgRPC_BUILD_GRPC_CPP_PLUGIN=ON -DgRPC_BUILD_GRPC_CSHARP_PLUGIN=OFF -DgRPC_BUILD_GRPC_NODE_PLUGIN=OFF -DgRPC_BUILD_GRPC_OBJECTIVE_C_PLUGIN=OFF -DgRPC_BUILD_GRPC_PHP_PLUGIN=OFF -DgRPC_BUILD_GRPC_PYTHON_PLUGIN=OFF -DgRPC_BUILD_GRPC_RUBY_PLUGIN=OFF -DgRPC_MSVC_STATIC_RUNTIME=OFF
	set CMAKE_ABSL_ARGUMENTS=-DgRPC_ABSL_PROVIDER=package -Dabsl_DIR=%THIRDPARTY_ROOT%\abseil\20240722.0\lib\Unix\%%a\Release\cmake\absl
	set CMAKE_RE2_ARGUMENTS=-DgRPC_RE2_PROVIDER=package -DRE2_INCLUDE_DIR=%THIRDPARTY_ROOT%\Re2\2022-06-01\include -DRE2_LIBRARY_RELEASE=%THIRDPARTY_ROOT%\Re2\2022-06-01\lib\Unix\%%a\Release\libre2.a
	set CMAKE_ZLIB_ARGUMENTS=-DgRPC_ZLIB_PROVIDER=package -DZLIB_INCLUDE_DIR=%THIRDPARTY_ROOT%\zlib\1.3\include -DZLIB_LIBRARY_RELEASE=%THIRDPARTY_ROOT%\zlib\1.3\lib\Unix\%%a\Release\libz.a -DZLIB_LIBRARY_DEBUG=%THIRDPARTY_ROOT%\zlib\1.3\lib\Unix\%%a\Release\libz.a
	set CMAKE_SSL_ARGUMENTS=-DgRPC_SSL_PROVIDER=package -DOPENSSL_INCLUDE_DIR=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\include\Unix -DLIB_EAY_DEBUG=%THIRDPARTY_ROOT%\OpenSSL\3.3.0\lib\Unix\%%a\libcrypto.a -DLIB_EAY_RELEASE=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libcrypto.a -DSSL_EAY_DEBUG=%THIRDPARTY_ROOT%\OpenSSL\3.3.0\lib\Unix\%%a\libssl.a -DSSL_EAY_DEBUG=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libssl.a -DSSL_EAY_RELEASE=%THIRDPARTY_ROOT%\OpenSSL\1.1.1t\lib\Unix\%%a\libssl.a
	set CMAKE_PROTOBUF_ARGUMENTS=-DgRPC_PROTOBUF_PROVIDER=package -DProtobuf_DIR=%THIRDPARTY_ROOT%\Protobuf\30.0\lib\Unix\%%a\Release\cmake\protobuf -Dutf8_range_DIR=%THIRDPARTY_ROOT%\Protobuf\30.0\lib\Unix\%%a\Release\cmake\utf8_range
	call "%ENGINE_ROOT%\Build\BatchFiles\RunUAT.bat" BuildCMakeLib -TargetPlatform=Unix -TargetArchitecture=x86_64-unknown-linux-gnu -TargetLibSourcePath=%LIB_ROOT%\src -TargetLib=gRPC -TargetLibVersion=1.72.0 -TargetConfigs=Release -LibOutputPath=lib -BinOutputPath=bin -CMakeGenerator=Makefile -CMakeAdditionalArguments="%CMAKE_ADDITIONAL_ARGUMENTS% %CMAKE_ZLIB_ARGUMENTS%" -SkipCreateChangelist -MakeTarget=INSTALL || exit /b
)
