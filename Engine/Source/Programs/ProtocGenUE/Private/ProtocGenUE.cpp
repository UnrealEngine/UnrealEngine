// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// protoc-gen-ue: a protoc compiler plugin that emits Unreal-native (.pb.h / .pb.cc)
// message code built on the ProtoCore runtime module. Invoked by protoc over
// stdin/stdout using CodeGeneratorRequest / CodeGeneratorResponse.

#include "ProtocGenUE.h"

#include "UeCodeGenerator.h"
#include "ProtobufIncludes.h"
#include "HAL/PlatformMisc.h"
#include "Modules/ModuleManager.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>

#if PLATFORM_WINDOWS
	#include "Windows/AllowWindowsPlatformTypes.h"
	#include <io.h>
	#include <fcntl.h>
	#include "Windows/HideWindowsPlatformTypes.h"
#else
	#include <fcntl.h>
	#include <poll.h>
	#include <unistd.h>
#endif

IMPLEMENT_PROGRAM_MODULE(ProtocGenUE, "ProtocGenUE");

namespace
{
	// Give up waiting on a stalled pipe after this long.
	constexpr int32 MaxWaitMs = 120 * 1000;

#if !PLATFORM_WINDOWS
	// Waits up to 1s for the descriptor to become ready. Returns false once the overall limit is hit.
	bool WaitForFd(int Fd, short Events, int32& WaitedMs)
	{
		pollfd Pfd;
		Pfd.fd = Fd;
		Pfd.events = Events;
		Pfd.revents = 0;
		const int Rc = poll(&Pfd, 1, 1000);
		if (Rc == 0)
		{
			WaitedMs += 1000;
		}
		else if (Rc < 0 && errno != EINTR)
		{
			// poll itself failed; avoid spinning.
			WaitedMs += 100;
		}
		return WaitedMs < MaxWaitMs;
	}
#endif

	// Reads all of stdin. Returns false on a hard error (diagnostic already printed).
	bool ReadAllStdin(std::string& Out, bool& bWasNonBlocking, int& LastErrno)
	{
#if PLATFORM_WINDOWS
		char Buffer[65536];
		for (;;)
		{
			const size_t Count = fread(Buffer, 1, sizeof(Buffer), stdin);
			if (Count > 0)
			{
				Out.append(Buffer, Count);
			}
			if (Count < sizeof(Buffer))
			{
				if (ferror(stdin))
				{
					LastErrno = errno;
					fprintf(stderr, "protoc-gen-ue: error reading stdin, errno %d\n", LastErrno);
					return false;
				}
				return true;
			}
		}
#else
		const int Flags = fcntl(STDIN_FILENO, F_GETFL);
		if (Flags != -1 && (Flags & O_NONBLOCK))
		{
			bWasNonBlocking = true;
			fcntl(STDIN_FILENO, F_SETFL, Flags & ~O_NONBLOCK);
		}

		char Buffer[65536];
		int32 WaitedMs = 0;
		for (;;)
		{
			const ssize_t Count = read(STDIN_FILENO, Buffer, sizeof(Buffer));
			if (Count > 0)
			{
				Out.append(Buffer, static_cast<size_t>(Count));
				WaitedMs = 0;
			}
			else if (Count == 0)
			{
				return true;
			}
			else
			{
				LastErrno = errno;
				if (errno == EINTR)
				{
					continue;
				}
				if (errno == EAGAIN || errno == EWOULDBLOCK)
				{
					if (!WaitForFd(STDIN_FILENO, POLLIN, WaitedMs))
					{
						fprintf(stderr, "protoc-gen-ue: timed out waiting for stdin after %zu bytes\n", Out.size());
						return false;
					}
					continue;
				}
				fprintf(stderr, "protoc-gen-ue: error reading stdin after %zu bytes, errno %d\n", Out.size(), errno);
				return false;
			}
		}
#endif
	}

	bool WriteAllStdout(const std::string& Data)
	{
#if PLATFORM_WINDOWS
		if (!Data.empty() && fwrite(Data.data(), 1, Data.size(), stdout) != Data.size())
		{
			fprintf(stderr, "protoc-gen-ue: error writing stdout, errno %d\n", errno);
			return false;
		}
		fflush(stdout);
		return true;
#else
		size_t Offset = 0;
		int32 WaitedMs = 0;
		while (Offset < Data.size())
		{
			const ssize_t Count = write(STDOUT_FILENO, Data.data() + Offset, Data.size() - Offset);
			if (Count >= 0)
			{
				Offset += static_cast<size_t>(Count);
				WaitedMs = 0;
			}
			else if (errno == EINTR)
			{
				continue;
			}
			else if (errno == EAGAIN || errno == EWOULDBLOCK)
			{
				if (!WaitForFd(STDOUT_FILENO, POLLOUT, WaitedMs))
				{
					fprintf(stderr, "protoc-gen-ue: timed out writing stdout after %zu bytes\n", Offset);
					return false;
				}
			}
			else
			{
				fprintf(stderr, "protoc-gen-ue: error writing stdout after %zu bytes, errno %d\n", Offset, errno);
				return false;
			}
		}
		return true;
#endif
	}

	std::string HexPrefix(const std::string& Data, size_t MaxBytes)
	{
		static const char Digits[] = "0123456789abcdef";
		std::string Hex;
		const size_t Count = Data.size() < MaxBytes ? Data.size() : MaxBytes;
		for (size_t i = 0; i < Count; ++i)
		{
			const unsigned char Byte = static_cast<unsigned char>(Data[i]);
			Hex += Digits[Byte >> 4];
			Hex += Digits[Byte & 0xF];
			if (i + 1 < Count)
			{
				Hex += ' ';
			}
		}
		return Hex;
	}
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	// protoc plugins communicate with a binary CodeGeneratorResponse on stdout. Do not initialize
	// FEngineLoop here: its startup and shutdown logging corrupts that response. This program uses
	// only the C++ protobuf compiler APIs, so engine-loop initialization is unnecessary.
	// Never write anything except the response to stdout.

	// protoc sends the request on stdin and reads the response from stdout. We do the I/O ourselves
	// (instead of PluginMain) so non-blocking or partial reads on stdin are handled.
#if PLATFORM_WINDOWS
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
#endif

	std::string Input;
	bool bWasNonBlocking = false;
	int LastErrno = 0;
	const bool bReadOk = ReadAllStdin(Input, bWasNonBlocking, LastErrno);
	if (!bReadOk)
	{
		return 1;
	}

	google::protobuf::compiler::CodeGeneratorRequest Request;
	if (!Request.ParseFromString(Input))
	{
		fprintf(stderr,
			"protoc-gen-ue: failed to parse CodeGeneratorRequest: %zu bytes read, stdin was non-blocking: %s, last errno: %d, first bytes: %s\n",
			Input.size(), bWasNonBlocking ? "yes" : "no", LastErrno, HexPrefix(Input, 32).c_str());
		return 1;
	}

	ProtocGenUE::FUeCodeGenerator Generator;
	google::protobuf::compiler::CodeGeneratorResponse Response;
	std::string Error;
	if (!google::protobuf::compiler::GenerateCode(Request, Generator, &Response, &Error))
	{
		fprintf(stderr, "protoc-gen-ue: %s\n", Error.c_str());
		return 1;
	}

	std::string Output;
	if (!Response.SerializeToString(&Output))
	{
		fprintf(stderr, "protoc-gen-ue: failed to serialize CodeGeneratorResponse\n");
		return 1;
	}
	if (!WriteAllStdout(Output))
	{
		return 1;
	}

	if (!FPlatformMisc::GetEnvironmentVariable(TEXT("PROTOC_GEN_UE_DEBUG")).IsEmpty())
	{
		fprintf(stderr, "protoc-gen-ue: read %zu bytes, wrote %zu bytes, stdin was non-blocking: %s\n",
			Input.size(), Output.size(), bWasNonBlocking ? "yes" : "no");
	}

	return 0;
}
