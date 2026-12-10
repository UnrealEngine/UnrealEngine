// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaFile.h"
#include "UbaNetworkBackendMemory.h"
#include "UbaNetworkClient.h"
#include "UbaNetworkMessage.h"
#include "UbaNetworkServer.h"
#include "UbaPathUtils.h"
#include "UbaSessionServer.h"
#include "UbaStorage.h"
#include "UbaTest.h"

UBA_DEFINE_TEST_GROUP(BinaryPaths, 155)

namespace uba
{
	enum class SearchPathCacheCase { Directories, FileNameBoundary, WorkingDirectoryBoundary };

	static bool CheckSearchPathCache(LoggerWithWriter& logger, const StringBufferBase& testRootDir, SearchPathCacheCase testCase)
	{
		StringBuffer<> root;
		CHECK_TRUE(FixPath(root, testRootDir, {}));
		root.EnsureEndsWithSlash().Append(TCV("SearchPathCache"));
		CHECK_TRUE(DeleteAllFiles(logger, root.data));
		auto cleanup = MakeGuard([&]() { DeleteAllFiles(logger, root.data); });
		StringView names[2] = { TCV("library.dll"), TCV("library.dll") };
		StringBuffer<> applicationDirs[2] = { root, root };
		StringBuffer<> workingDirs[2] = { root, root };
		if (testCase == SearchPathCacheCase::FileNameBoundary)
		{
			names[0] = TCV("one\x1f" "two.dll");
			names[1] = TCV("one");
			workingDirs[1].Clear().Append(TCV("two.dll\x1f")).Append(root);
		}
		else if (testCase == SearchPathCacheCase::WorkingDirectoryBoundary)
		{
			applicationDirs[0].Append(TCV("/app"));
			applicationDirs[1].Clear().Append(TCV("\x1f")).Append(applicationDirs[0]);
			workingDirs[0].Append(TCV("/work\x1f"));
			workingDirs[1].Append(TCV("/work"));
		}
		else
		{
			applicationDirs[0].EnsureEndsWithSlash().Append(TCV("one"));
			applicationDirs[1].EnsureEndsWithSlash().Append(TCV("two"));
		}
		StringBuffer<> files[2];
		for (u32 i = 0; i != 2; ++i)
		{
			StringView directory = i && testCase == SearchPathCacheCase::WorkingDirectoryBoundary ? workingDirs[i] : applicationDirs[i];
			CHECK_TRUE(DirectoryCache().CreateDirectory(logger, directory.data));
			CHECK_TRUE(CreateTestFile(files[i], logger, directory, names[i], i ? TCV("second") : TCV("first")));
			StringBuffer<> uncached;
			CHECK_TRUE(SearchPathForFile(logger, uncached, names[i], workingDirs[i], applicationDirs[i]));
			CHECK_TRUE(uncached.Equals(files[i], false));
		}
		SearchPathCache cache;
		for (u32 attempt = 0; attempt != 4; ++attempt)
		{
			if (attempt == 2)
				for (auto& file : files)
					CHECK_TRUE(DeleteFileW(file.data));
			u32 index = attempt % 2;
			StringBuffer<> result;
			CHECK_TRUE(cache.SearchPathForFile(logger, result, names[index], workingDirs[index], applicationDirs[index]));
			CHECK_TRUE(result.Equals(files[index], false));
		}
		return true;
	}

	UBA_TEST(BinaryPaths, SearchCacheDirectories)
	{
		return CheckSearchPathCache(logger, testRootDir, SearchPathCacheCase::Directories);
	}

	UBA_TEST(BinaryPaths, SearchCacheRootNormalization)
	{
		StringBuffer<> root(testRootDir);
		root.Append(PathSeparator);
		return CheckSearchPathCache(logger, root, SearchPathCacheCase::Directories);
	}

	#if !PLATFORM_WINDOWS // Windows filenames cannot contain the old separator, 0x1f.
	UBA_TEST(BinaryPaths, SearchCacheFileNameBoundary)
	{
		return CheckSearchPathCache(logger, testRootDir, SearchPathCacheCase::FileNameBoundary);
	}

	UBA_TEST(BinaryPaths, SearchCacheWorkingDirectoryBoundary)
	{
		return CheckSearchPathCache(logger, testRootDir, SearchPathCacheCase::WorkingDirectoryBoundary);
	}
	#endif

	struct BinaryPathLogWriter : LogWriter
	{
		BinaryPathLogWriter(LogWriter& writer) : inner(writer) {}
		virtual void BeginScope() override { inner.BeginScope(); }
		virtual void EndScope() override { inner.EndScope(); }
		virtual void Log(LogEntryType type, const tchar* str, u32 strLen, const tchar* prefix, u32 prefixLen) override
		{
			if (type == LogEntryType_Error && StringView(str, strLen).StartsWith(TCV("Invalid or oversized remote library search path")))
				pathError = true;
			inner.Log(type, str, strLen, prefix, prefixLen);
		}
		LogWriter& inner;
		Atomic<bool> pathError = false;
	};

	static bool CheckBinaryPath(LoggerWithWriter& logger, const StringBufferBase& testRootDir, u32 directoryLength, u32 pathKind, bool trailingSlash, bool expectedSuccess)
	{
		BinaryPathLogWriter logWriter(logger.m_writer);
		LoggerWithWriter fixtureLogger(logWriter);
		return RunLocal(fixtureLogger, testRootDir, [&](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
			{
				NetworkBackendMemory backend(logger.m_writer);
				NetworkServer& server = session.GetServer();
				auto stop = MakeGuard([&]() { server.DisconnectClients(); backend.StopListen(); });
				CHECK_TRUE(server.StartListen(backend, 1234));
				bool ctorSuccess = true;
				NetworkClient client(ctorSuccess, logger.m_writer);
				auto disconnect = MakeGuard([&]() { client.Disconnect(); });
				CHECK_TRUE(ctorSuccess && client.Connect(backend, TC("127.0.0.1"), 1234));

				u64 prefixLength = !IsLinux && pathKind == 0 ? TStrlen(workingDir) : 0;
				CHECK_TRUE(prefixLength < directoryLength);
				directoryLength -= u32(prefixLength);
				TString directory(directoryLength, 'x');
				directory[0] = PathSeparator;
				if (trailingSlash)
					directory.back() = PathSeparator;
				const tchar* fileName = pathKind == 2 ? TC("./missing.so") : TC("missing.so");
				StackBinaryWriter<MaxPath*6> writer;
				NetworkMessage msg(client, SessionServiceId, SessionMessageType_EnsureBinaryFile, writer);
				writer.WriteBool(IsLinux);
				writer.WriteBool(IsRunningArm());
				writer.WriteByte(u8(HostOperatingSystem));
				writer.WriteString(fileName);
				writer.WriteStringKey(StringKeyZero);
				writer.WriteString(pathKind == 1 ? directory.c_str() : workingDir);
				writer.WriteString(pathKind == 2 ? directory.c_str() : workingDir);
				writer.WriteString(pathKind == 0 ? directory.c_str() : pathKind == 1 ? TC("lib") : workingDir);
				StackBinaryReader<1024> reader;
				CHECK_TRUE(msg.Send(reader) == expectedSuccess);
				CHECK_TRUE(logWriter.pathError == !expectedSuccess);
				if (expectedSuccess)
				{
					CHECK_TRUE(reader.ReadCasKey() == CasKeyZero);
					CHECK_TRUE(reader.ReadString().empty() && !reader.GetLeft());
				}
				return true;
			});
	}

	UBA_TEST(BinaryPaths, ExactFit)
	{
		return CheckBinaryPath(logger, testRootDir, 500, 0, false, true)
			&& CheckBinaryPath(logger, testRootDir, 501, 0, true, true);
	}

	UBA_TEST(BinaryPaths, LoaderDirectoryOverflow)
	{
		return CheckBinaryPath(logger, testRootDir, 600, 0, false, true);
	}

	UBA_TEST(BinaryPaths, CombinedPathOverflow)
	{
		return CheckBinaryPath(logger, testRootDir, 501, 0, false, true);
	}

	UBA_TEST(BinaryPaths, ApplicationDirectoryOverflow)
	{
		return CheckBinaryPath(logger, testRootDir, 600, 1, false, true);
	}

	UBA_TEST(BinaryPaths, CacheFieldBoundaries)
	{
		return RunLocal(logger, testRootDir, [&](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
			{
				StringBuffer<> files[2];
				CHECK_TRUE(CreateTestFile(files[0], logger, ToView(workingDir), TCV("one/library.so"), TCV("first")));
				CHECK_TRUE(CreateTestFile(files[1], logger, ToView(workingDir), TCV("on/library.so"), TCV("second")));
				CasKey keys[2];
				for (u32 i = 0; i != 2; ++i)
					CHECK_TRUE(session.GetStorage().StoreCasFile(keys[i], files[i].data, CasKeyZero, false));
				CHECK_TRUE(keys[0] != CasKeyZero && keys[1] != CasKeyZero && keys[0] != keys[1]);

				NetworkBackendMemory backend(logger.m_writer);
				NetworkServer& server = session.GetServer();
				auto stop = MakeGuard([&]() { server.DisconnectClients(); backend.StopListen(); });
				CHECK_TRUE(server.StartListen(backend, 1234));
				bool ctorSuccess = true;
				NetworkClient client(ctorSuccess, logger.m_writer);
				auto disconnect = MakeGuard([&]() { client.Disconnect(); });
				CHECK_TRUE(ctorSuccess && client.Connect(backend, TC("127.0.0.1"), 1234));

				for (u32 attempt = 0; attempt != 4; ++attempt)
				{
					if (attempt == 2)
						for (auto& file : files)
							CHECK_TRUE(DeleteFileW(file.data));
					u32 index = attempt % 2;
					StringBuffer<> applicationDir(workingDir);
					applicationDir.Append(index ? TCV("on") : TCV("one"));
					StackBinaryWriter<4096> writer;
					NetworkMessage msg(client, SessionServiceId, SessionMessageType_EnsureBinaryFile, writer);
					writer.WriteBool(IsLinux);
					writer.WriteBool(IsRunningArm());
					writer.WriteByte(u8(HostOperatingSystem));
					writer.WriteString(TCV("library.so"));
					writer.WriteStringKey(StringKeyZero);
					writer.WriteString(applicationDir);
					writer.WriteString(index ? TCV("ex") : TCV("x")); // Both unframed directory pairs end in "onex".
					writer.WriteString(TCV("."));
					StackBinaryReader<1024> reader;
					CHECK_TRUE(msg.Send(reader));
					CHECK_TRUE(reader.ReadCasKey() == keys[index]);
					CHECK_TRUE(reader.ReadString() == files[index].data);
					CHECK_TRUE(!reader.GetLeft());
				}
				return true;
			});
	}

	UBA_TEST(BinaryPaths, CacheKeyOverflow)
	{
		return CheckBinaryPath(logger, testRootDir, MaxPath*4, 1, false, false);
	}

	#if PLATFORM_LINUX
	UBA_TEST(BinaryPaths, WorkingDirectoryOverflow)
	{
		return CheckBinaryPath(logger, testRootDir, 600, 2, false, true);
	}
	#endif
}
