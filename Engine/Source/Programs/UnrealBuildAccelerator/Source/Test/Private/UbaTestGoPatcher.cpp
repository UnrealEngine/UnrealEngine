// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaFileAccessor.h"
#include "UbaStaticPatcher.h"
#include "UbaNetworkServer.h"
#include "UbaSessionCreateInfo.h"
#include "UbaSession.h"
#include "UbaStorage.h"

#if PLATFORM_LINUX
UBA_DEFINE_TEST_GROUP(GoPatcher, 121)

namespace uba
{
	namespace
	{
		template<typename T>
		void PutGoElf(Vector<u8>& bytes, u64 offset, T value)
		{
			memcpy(bytes.data() + offset, &value, sizeof(value));
		}

		// Stripped ELF: .text, .gopclntab, .shstrtab, no .symtab.
		// Three funcs let us verify syscall, exit, and fork slots, not just detection.
		Vector<u8> MakeGoElf(u32 magic, const char* syscallName, bool zeroTextStart)
		{
			Vector<u8> b;
			b.resize(0x800, 0);
			memcpy(b.data(), "\x7f" "ELF\x02\x01\x01", 7);
			PutGoElf<u16>(b, 16, 2);
			PutGoElf<u16>(b, 18, 62);
			PutGoElf<u32>(b, 20, 1);
			PutGoElf<u64>(b, 24, 0x400100);
			PutGoElf<u64>(b, 32, 64);
			PutGoElf<u64>(b, 40, 0x600);
			PutGoElf<u16>(b, 52, 64);
			PutGoElf<u16>(b, 54, 56);
			PutGoElf<u16>(b, 56, 1);
			PutGoElf<u16>(b, 58, 64);
			PutGoElf<u16>(b, 60, 4);
			PutGoElf<u16>(b, 62, 3);
			PutGoElf<u32>(b, 64, 1); // PT_LOAD
			PutGoElf<u32>(b, 68, 5); // RX
			PutGoElf<u64>(b, 80, 0x400000);
			PutGoElf<u64>(b, 96, b.size());
			PutGoElf<u64>(b, 104, b.size());
			PutGoElf<u64>(b, 112, 4096);

			constexpr u64 p = 0x200;
			PutGoElf<u32>(b, p, magic);
			b[p + 6] = 1;
			b[p + 7] = 8;
			PutGoElf<u64>(b, p + 8, 3); // nfunc
			PutGoElf<u64>(b, p + 24, zeroTextStart ? 0 : 0x400100);
			PutGoElf<u64>(b, p + 32, 72); // funcnametab
			PutGoElf<u64>(b, p + 40, 0x100); // cu table / end of names
			PutGoElf<u64>(b, p + 64, 0x180); // functab and _func records
			const char* names[] = { syscallName, "runtime.exit", "syscall.rawVforkSyscall" };
			u32 nameOff = 0;
			for (u32 i = 0; i != 3; ++i)
			{
				memcpy(b.data() + p + 72 + nameOff, names[i], strlen(names[i]) + 1);
				PutGoElf<u32>(b, p + 0x180 + i * 8, i * 16);
				PutGoElf<u32>(b, p + 0x184 + i * 8, 32 + i * 44);
				PutGoElf<u32>(b, p + 0x1a0 + i * 44, i * 16);
				PutGoElf<u32>(b, p + 0x1a4 + i * 44, nameOff);
				nameOff += u32(strlen(names[i])) + 1;
			}
			PutGoElf<u32>(b, p + 0x198, 48); // terminal PC

			const char sectionNames[] = "\0.text\0.gopclntab\0.shstrtab";
			memcpy(b.data() + 0x500, sectionNames, sizeof(sectionNames));
			auto section = [&](u32 i, u32 name, u32 type, u64 addr, u64 off, u64 size)
				{
					u64 s = 0x600 + i * 64;
					PutGoElf<u32>(b, s, name);
					PutGoElf<u32>(b, s + 4, type);
					PutGoElf<u64>(b, s + 16, addr);
					PutGoElf<u64>(b, s + 24, off);
					PutGoElf<u64>(b, s + 32, size);
				};
			section(1, 1, 1, 0x400100, 0x100, 64);
			section(2, 7, 1, 0x400200, p, 0x300);
			section(3, 17, 3, 0, 0x500, sizeof(sectionNames));
			return b;
		}

		Vector<u8> MakeGoStub()
		{
			Vector<u8> stub;
			stub.resize(64, 0);
			PutGoElf<u64>(stub, 0, 0xDEADBEEFCAFEBABEULL);
			PutGoElf<u64>(stub, 16, 0xDEADBEEFC0FFEE00ULL);
			PutGoElf<u64>(stub, 24, 0xFEEDFACE12345678ULL);
			PutGoElf<u64>(stub, 32, 0xDEADBEEFEEEEE500ULL);
			PutGoElf<u64>(stub, 40, 0xCAFEBABE87654321ULL);
			PutGoElf<u64>(stub, 48, 0xDEADBEEF7AC0FFEEULL);
			PutGoElf<u64>(stub, 56, 0xBADCAFE0BADCAFE1ULL);
			return stub;
		}
	}

	UBA_TEST(GoPatcher, StubReadFailure)
	{
		struct PatchSession : Session
		{
			PatchSession(const SessionCreateInfo& info, WorkManager& work) : Session(info, TC(""), false, work) {}
			using Session::Create;
			using Session::TryPatchBinary;
			using Session::m_stubBinary;
		};
		StringBuffer<> root(testRootDir);
		root.Append(TCV("StubReadFailure"));
		CHECK_TRUE(DeleteAllFiles(logger, root.data));
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logger.m_writer);
		CHECK_TRUE(ctorSuccess);
		StorageCreateInfo storageInfo(root.data, logger.m_writer, server);
		StorageImpl storage(storageInfo);
		SessionCreateInfo sessionInfo(storage, logger.m_writer);
		sessionInfo.rootDir = root.data;
		PatchSession session(sessionInfo, server);
		CHECK_TRUE(session.Create(sessionInfo));

		StringBuffer<> stubPath(root), appPath(root), output;
		stubPath.Append(TCV("/stub"));
		appPath.Append(TCV("/app"));
		session.m_stubBinary[IsHostArm] = stubPath.ToString();
		auto original = MakeGoElf(0xfffffff1, "internal/runtime/syscall/linux.Syscall6", true);
		auto writeFile = [&](StringView path, const Vector<u8>& data)
			{
				FileAccessor file(logger, path.CheckTerminated());
				return file.CreateWrite(false, DefaultAttributes(), data.size()) &&
					(data.empty() || file.Write(data.data(), data.size(), 0, true)) && file.Close();
			};
		CHECK_TRUE(writeFile(appPath, original));
		for (u32 attempt = 0; attempt != 2; ++attempt)
			CHECK_TRUE(!session.TryPatchBinary(output, appPath));
		CHECK_TRUE(writeFile(stubPath, {}));
		CHECK_TRUE(!session.TryPatchBinary(output, appPath));
		CHECK_TRUE(writeFile(stubPath, MakeGoStub()));
		CHECK_TRUE(session.TryPatchBinary(output, appPath));
		CHECK_TRUE(!output.IsEmpty() && !output.Equals(appPath) && FileExists(logger, output.data));
		StringBuffer<> cached;
		CHECK_TRUE(session.TryPatchBinary(cached, appPath));
		CHECK_TRUE(cached.Equals(output));
		return true;
	}

	UBA_TEST(GoPatcher, StrippedFunctions)
	{
		const char* names[] = {
			"runtime/internal/syscall.Syscall6",
			"internal/runtime/syscall.Syscall6",
			"internal/runtime/syscall/linux.Syscall6",
		};
		for (u32 magic : { 0xfffffff0u, 0xfffffff1u })
			for (const char* name : names)
				for (bool zeroTextStart : { false, true })
				{
					auto b = MakeGoElf(magic, name, zeroTextStart);
					CHECK_TRUE(IsGoStaticBinary(logger, TCV("stripped-go"), b.data(), u32(b.size())));
					CHECK_TRUE(BinaryRequiresPatching(logger, TCV("stripped-go"), b.data(), u32(b.size())));
				}

		auto original = MakeGoElf(0xfffffff1, names[2], true);
		// Reject truncated images and invalid pclntab offsets.
		for (u32 size = 0; size < 0x700; ++size)
			CHECK_TRUE(!IsGoStaticBinary(logger, TCV("truncated-go"), original.data(), size));
		// Keep the ELF section table intact while truncating the Go metadata.
		for (u32 size = 0; size < 0x1a8; ++size)
		{
			auto bad = original;
			PutGoElf<u64>(bad, 0x6a0, size); // .gopclntab sh_size
			CHECK_TRUE(!IsGoStaticBinary(logger, TCV("truncated-pclntab"), bad.data(), u32(bad.size())));
		}
		for (u32 offset : { 0x200u, 0x220u, 0x240u, 0x384u, 0x3a4u })
		{
			auto bad = original;
			PutGoElf<u32>(bad, offset, ~0u);
			CHECK_TRUE(!IsGoStaticBinary(logger, TCV("invalid-go"), bad.data(), u32(bad.size())));
		}

		// A synthetic stub isolates patcher slot resolution from executable stub
		// availability and tests the pclntab names without ELF .abi0 suffixes.
		auto stub = MakeGoStub();
		StringBuffer<> stubPath(testRootDir);
		stubPath.Append(TCV("go-stub.bin"));
		{
			FileAccessor file(logger, stubPath.data);
			CHECK_TRUE(file.CreateWrite(false, DefaultAttributes(), stub.size()));
			CHECK_TRUE(file.Write(stub.data(), stub.size(), 0, true));
			CHECK_TRUE(file.Close());
		}
		Vector<u8> snapshot;
		CHECK_TRUE(ReadStaticStub(logger, stubPath, snapshot));
		CHECK_TRUE(DeleteFileW(stubPath.data)); // Patching must use the loaded bytes, not reopen the path.
		StringBuffer<> outPath(testRootDir);
		outPath.Append(TCV("go-patched"));
		CHECK_TRUE(PatchStaticBinary(logger, TCV("stripped-go"), original.data(), u32(original.size()), outPath, snapshot));
		FileAccessor patched(logger, outPath.data);
		CHECK_TRUE(patched.OpenMemoryRead());
		constexpr u64 blobOff = 0x1000 + 2 * 56;
		CHECK_TRUE(patched.GetSize() == blobOff + stub.size());
		for (u32 i = 0; i != 3; ++i)
		{
			u64 address = 0;
			memcpy(&address, (const u8*)patched.GetData() + blobOff + 16 + i * 16, 8);
			CHECK_TRUE(address == 0x400100 + i * 16);
		}
		return true;
	}
}
#endif
