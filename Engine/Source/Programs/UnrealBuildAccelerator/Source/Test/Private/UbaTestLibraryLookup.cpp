// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaApplicationRules.h"
#include "UbaFileAccessor.h"
#include "UbaNetworkBackendMemory.h"
#include "UbaNetworkClient.h"
#include "UbaNetworkMessage.h"
#include "UbaNetworkServer.h"
#include "UbaProcess.h"
#include "UbaSessionClient.h"
#include "UbaSessionCreateInfo.h"
#include "UbaStorage.h"
#include "UbaTest.h"

UBA_DEFINE_TEST_GROUP(LibraryLookup, 156)

namespace uba
{
	enum class LibraryFailure { Request, Retrieve, Copy };

	static bool TestLibraryLookupRetry(LoggerWithWriter& logger, const StringBufferBase& testRootDir, LibraryFailure failure)
	{
		bool hasLibrary = failure != LibraryFailure::Request;
		NetworkBackendMemory backend(logger.m_writer);
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logger.m_writer);
		NetworkClient client(ctorSuccess, logger.m_writer);
		CHECK_TRUE(ctorSuccess);
		Atomic<u32> requests = 0;
		CasKey casKey = CasKeyZero;
		StringBuffer<> sourceName;
		server.RegisterService(SessionServiceId, [&](const ConnectionInfo&, const WorkContext&, MessageInfo& messageInfo, BinaryReader&, BinaryWriter& writer)
			{
				CHECK_TRUE(messageInfo.type == SessionMessageType_EnsureBinaryFile);
				++requests;
				writer.WriteCasKey(casKey);
				writer.WriteString(sourceName);
				return true;
			});
		auto disconnect = MakeGuard([&]() { client.Disconnect(); server.DisconnectClients(); backend.StopListen(); });
		CHECK_TRUE(server.StartListen(backend, 1234));

		StringBuffer<> root;
		root.Append(testRootDir).Append(TCV("LibraryLookup"));
		CHECK_TRUE(DeleteAllFiles(logger, root.data));
		struct TestStorage : StorageImpl
		{
			using StorageImpl::StorageImpl;
			bool failRetrieve = false;
			bool failCopy = false;
			u32 retrieves = 0;
			u32 copies = 0;
			virtual bool RetrieveCasFile(RetrieveResult& out, const CasKey& key, StringKey, const tchar*, FileMappingBuffer*, bool, u64, bool, u32) override
			{
				out.casKey = key;
				if (++retrieves <= 2 && failRetrieve)
					return false;
				StringBuffer<> name;
				if (!GetCasFileName(name, key))
					return false;
				FileAccessor file(m_logger, name.data);
				if (!file.OpenMemoryRead())
					return false;
				out.size = file.GetSize();
				return true;
			}
			virtual bool CopyOrLink(const CasKey& key, const tchar* destination, u32 attributes, bool compressed, u32 clientId, const FormattingFunc& formatting, bool isTemp, bool allowHardLink) override
			{
				if (++copies <= 2 && failCopy)
					return false;
				return StorageImpl::CopyOrLink(key, destination, attributes, compressed, clientId, formatting, isTemp, allowHardLink);
			}
		};
		StorageCreateInfo storageInfo(root.data, logger.m_writer, client);
		storageInfo.storeCompressed = false;
		TestStorage storage(storageInfo);
		storage.failRetrieve = failure == LibraryFailure::Retrieve;
		storage.failCopy = failure == LibraryFailure::Copy;
		CHECK_TRUE(storage.LoadCasTable(false));
		const u8 contents[] = { 'l', 'i', 'b' };
		if (hasLibrary)
		{
			sourceName.Append(root).EnsureEndsWithSlash().Append(TCV("source-library.so"));
			FileAccessor source(logger, sourceName.data);
			CHECK_TRUE(source.CreateWrite());
			CHECK_TRUE(source.Write(contents, sizeof(contents)));
			CHECK_TRUE(source.Close());
			CHECK_TRUE(storage.StoreCasFile(casKey, sourceName.data, CasKeyZero, false));
			CHECK_TRUE(casKey != CasKeyZero);
		}
		SessionClientCreateInfo sessionInfo(storage, client, logger.m_writer);
		sessionInfo.rootDir = root.data;
		SessionClient sessionClient(sessionInfo);
		ProcessStartInfo startInfo;
		startInfo.application = GetSystemApplication();
		startInfo.workingDir = root.data;

		for (u32 attempt = 0; attempt != (hasLibrary ? 5u : 4u); ++attempt)
		{
			if (attempt == (hasLibrary ? 0u : 2u))
				CHECK_TRUE(client.Connect(backend, TC("127.0.0.1"), 1234));
			if (attempt == 4)
				startInfo.workingDir = testRootDir.data; // New name lookup, same staged binary.
			ProcessImpl process(sessionClient, attempt + 1, nullptr, true);
			process.m_startInfo = ProcessStartInfoHolder(startInfo);
			StackBinaryWriter<128> request;
			request.WriteString(TCV("missing-library.so"));
			request.WriteStringKey(StringKeyZero);
			request.WriteU16(0);
			BinaryReader reader(request.GetData(), 0, request.GetPosition());
			StackBinaryWriter<4096> response;
			CHECK_TRUE(process.HandleGetFullFileName(reader, response));
			if (storage.failRetrieve && attempt < 2)
				CHECK_TRUE(storage.copies == 0);
			CHECK_TRUE(process.HasFailedMessage() == (attempt < 2));
			u32 expectedRequests = hasLibrary ? Min(attempt + 1, 3u) : u32(attempt >= 2);
			if (attempt == 4)
				++expectedRequests;
			CHECK_TRUE(requests == expectedRequests);
			BinaryReader result(response.GetData(), 0, response.GetPosition());
			TString fileName = result.ReadString();
			if (hasLibrary)
			{
				CHECK_TRUE(storage.retrieves == expectedRequests);
				CHECK_TRUE(storage.copies == (storage.failCopy ? Min(attempt + 1, 3u) : u32(attempt >= 2)));
				if (storage.failRetrieve && attempt < 2)
					CHECK_TRUE(fileName.empty());
				else
					CHECK_TRUE(FileExists(logger, fileName.c_str()) == (attempt >= 2));
				if (attempt >= 2)
				{
					FileAccessor file(logger, fileName.c_str());
					CHECK_TRUE(file.OpenMemoryRead());
					CHECK_TRUE(file.GetSize() == sizeof(contents));
					CHECK_TRUE(!memcmp(file.GetData(), contents, sizeof(contents)));
				}
			}
			else
				CHECK_TRUE(fileName == (attempt >= 2 ? TC("missing-library.so") : TC("")));
			CHECK_TRUE(result.ReadString() == sourceName.data);
			result.ReadU32();
			CHECK_TRUE(!result.GetLeft());
		}

		ProcessImpl process(sessionClient, 6, nullptr, true);
		process.m_startInfo = ProcessStartInfoHolder(startInfo);
		StringBuffer<> writtenName(root);
		writtenName.EnsureEndsWithSlash().Append(TCV("written-library.so"));
		StringBuffer<> backedName(root);
		backedName.EnsureEndsWithSlash().Append(TCV("backing-file"));
		StringKey key = CaseInsensitiveFs ? ToStringKeyLower(writtenName) : ToStringKey(writtenName);
		process.m_shared.writtenFiles[key].backedName = backedName.data;
		for (u32 attempt = 0; attempt != 2; ++attempt)
		{
			StackBinaryWriter<2048> request;
			request.WriteString(writtenName);
			request.WriteStringKey(key);
			request.WriteU16(0);
			BinaryReader reader(request.GetData(), 0, request.GetPosition());
			StackBinaryWriter<4096> response;
			CHECK_TRUE(process.HandleGetFullFileName(reader, response));
			CHECK_TRUE(!process.HasFailedMessage() && requests == (hasLibrary ? 4u : 1u));
			BinaryReader result(response.GetData(), 0, response.GetPosition());
			CHECK_TRUE(result.ReadString() == backedName.data);
			CHECK_TRUE(result.ReadString() == writtenName.data);
			result.ReadU32();
			CHECK_TRUE(!result.GetLeft());
			process.m_shared.writtenFiles.clear();
		}
		return true;
	}

	UBA_TEST(LibraryLookup, RetryFailedRequest)
	{
		return TestLibraryLookupRetry(logger, testRootDir, LibraryFailure::Request);
	}

	UBA_TEST(LibraryLookup, RetryFailedCopy)
	{
		return TestLibraryLookupRetry(logger, testRootDir, LibraryFailure::Copy);
	}

	UBA_TEST(LibraryLookup, RetryFailedRetrieve)
	{
		return TestLibraryLookupRetry(logger, testRootDir, LibraryFailure::Retrieve);
	}

	static bool CheckFailedLibraryReuse(LoggerWithWriter& logger, ProcessImpl& process)
	{
		process.m_runningRemote = true;
		process.m_trackedInputs.push_back(1);
		auto childCount = process.m_childProcesses.size();
		StackBinaryWriter<1024> request;
		request.WriteU32(0);
		request.WriteU32(0);
		ProcessStats().Write(request);
		KernelStats().Write(request);
		BinaryReader reader(request.GetData(), 0, request.GetPosition());
		StackBinaryWriter<16> response;
		CHECK_TRUE(process.HandleGetNextProcess(reader, response));
		BinaryReader result(response.GetData(), 0, response.GetPosition());
		CHECK_TRUE(!result.ReadBool());
		CHECK_TRUE(result.ReadBool());
		CHECK_TRUE(!result.GetLeft());
		CHECK_TRUE(process.HasFailedMessage());
		CHECK_TRUE(process.m_trackedInputs.size() == 1);
		CHECK_TRUE(process.m_childProcesses.size() == childCount);
		return true;
	}

	static bool CheckLibraryRequestCapacity(LoggerWithWriter& logger, const StringBufferBase& testRootDir, u32 extraBytes, bool oversizedFields, bool unicode)
	{
		NetworkBackendMemory backend(logger.m_writer);
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logger.m_writer);
		NetworkClient client(ctorSuccess, logger.m_writer);
		CHECK_TRUE(ctorSuccess);
		StackBinaryWriter<4096> expected;
		Atomic<u32> requests = 0;
		server.RegisterService(SessionServiceId, [&](const ConnectionInfo&, const WorkContext&, MessageInfo& messageInfo, BinaryReader& reader, BinaryWriter& writer)
			{
				++requests;
				CHECK_TRUE(messageInfo.type == SessionMessageType_EnsureBinaryFile);
				CHECK_TRUE(reader.GetLeft() == expected.GetPosition() - client.GetMessageHeaderSize());
				CHECK_TRUE(!memcmp(reader.GetPositionData(), expected.GetData() + client.GetMessageHeaderSize(), reader.GetLeft()));
				writer.WriteCasKey(CasKeyZero);
				writer.WriteString(TCV(""));
				return true;
			});
		auto disconnect = MakeGuard([&]() { client.Disconnect(); server.DisconnectClients(); backend.StopListen(); });
		CHECK_TRUE(server.StartListen(backend, 1234));
		CHECK_TRUE(client.Connect(backend, TC("127.0.0.1"), 1234));
		StringBuffer<> root(testRootDir);
		root.Append(TCV("LibraryRequest"));
		CHECK_TRUE(DeleteAllFiles(logger, root.data));
		StorageCreateInfo storageInfo(root.data, logger.m_writer, client);
		StorageImpl storage(storageInfo);
		SessionClientCreateInfo sessionInfo(storage, client, logger.m_writer);
		sessionInfo.rootDir = root.data;
		SessionClient session(sessionInfo);
		TString workingDir = IsWindows ? TC("C:\\LibraryRequest\\") : TC("/LibraryRequest/");
		if (oversizedFields)
			workingDir.append(TString(1100, 'a'));
		if (unicode)
			for (u32 i = 0; i != 100; ++i)
				workingDir.append(TC("\u20ac"));
		ProcessStartInfoHolder startInfo;
		startInfo.applicationStr = GetSystemApplication();
		startInfo.application = startInfo.applicationStr.c_str();
		startInfo.workingDirStr = workingDir;
		startInfo.workingDir = startInfo.workingDirStr.c_str();
		StringBuffer<> applicationDir;
		applicationDir.AppendDir(startInfo.application);
		for (u32 attempt = 0; attempt != (extraBytes ? 2u : 1u); ++attempt)
		{
			expected.Reset();
			NetworkMessage message(client, SessionServiceId, SessionMessageType_EnsureBinaryFile, expected);
			expected.WriteBool(IsLinux);
			expected.WriteBool(IsRunningArm());
			expected.WriteByte(u8(HostOperatingSystem));
			expected.WriteString(TCV("missing-library.so"));
			expected.WriteStringKey(StringKeyZero);
			expected.WriteString(applicationDir);
			expected.WriteString(workingDir);
			StackBinaryWriter<2048> paths;
			if (!oversizedFields)
			{
				CHECK_TRUE(expected.GetPosition() + 2 <= 1024);
				u32 remaining = u32(1024 - expected.GetPosition()) + (attempt == 0 ? extraBytes : 0);
				TString path(63, 'a');
				while (remaining)
				{
					u32 bytes = Min(remaining, 64u);
					if (remaining - bytes == 1)
						--bytes;
					CHECK_TRUE(bytes >= 2);
					paths.WriteString(path.data(), bytes - 1);
					remaining -= bytes;
				}
			}
			expected.WriteBytes(paths.GetData(), paths.GetPosition());
			bool fits = expected.GetPosition() <= 1024;
			ProcessImpl process(session, attempt + 1, nullptr, true);
			process.m_startInfo = startInfo;
			StackBinaryWriter<4096> request;
			request.WriteString(TCV("missing-library.so"));
			request.WriteStringKey(StringKeyZero);
			request.WriteU16(u16(paths.GetPosition()));
			request.WriteBytes(paths.GetData(), paths.GetPosition());
			BinaryReader reader(request.GetData(), 0, request.GetPosition());
			StackBinaryWriter<1024> response;
			CHECK_TRUE(process.HandleGetFullFileName(reader, response));
			CHECK_TRUE(process.HasFailedMessage() == !fits);
			CHECK_TRUE(requests == u32(fits));
			BinaryReader result(response.GetData(), 0, response.GetPosition());
			CHECK_TRUE(result.ReadString() == (fits ? TC("missing-library.so") : TC("")));
			CHECK_TRUE(result.ReadString().empty());
			result.ReadU32();
			CHECK_TRUE(!result.GetLeft());
			if (!fits)
			{
				CHECK_TRUE(CheckFailedLibraryReuse(logger, process));
				ProcessImpl parent(session, 10, nullptr, true);
				auto& child = *new ProcessImpl(session, 11, &parent, true);
				ProcessHandle childHandle(&child);
				child.CallSession(process.m_firstMessageError, false);
				CHECK_TRUE(child.m_waitForParent.Create(EventResetType_Manual));
				child.m_messageThreadDone.Set();
				parent.m_childProcesses.push_back(childHandle);
				parent.WaitForChildrenExit();
				CHECK_TRUE(parent.m_firstMessageError == process.m_firstMessageError);
				CHECK_TRUE(CheckFailedLibraryReuse(logger, parent));
				CHECK_TRUE(requests == 0);
			}
		}
		return true;
	}

	UBA_TEST(LibraryLookup, RequestExactFit)
	{
		return CheckLibraryRequestCapacity(logger, testRootDir, 0, false, false);
	}

	UBA_TEST(LibraryLookup, RequestExactFitUnicode)
	{
		return CheckLibraryRequestCapacity(logger, testRootDir, 0, false, true);
	}

	UBA_TEST(LibraryLookup, RequestTooLarge)
	{
		return CheckLibraryRequestCapacity(logger, testRootDir, 1, false, false);
	}

	UBA_TEST(LibraryLookup, RequestTooLargeUnicode)
	{
		return CheckLibraryRequestCapacity(logger, testRootDir, 1, false, true);
	}

	UBA_TEST(LibraryLookup, RequestFieldsTooLarge)
	{
		return CheckLibraryRequestCapacity(logger, testRootDir, 0, true, false);
	}

	static bool CheckLibraryFailureOutputs(LoggerWithWriter& logger, const StringBufferBase& testRootDir, bool early, bool childFailure, bool ownFailure, bool writeOnFail)
	{
		struct OutputRules : ApplicationRules
		{
			bool early = false;
			virtual bool ShouldWriteFilesBeforeWaitOnExit() const override { return early; }
		};
		struct OutputSession : Session
		{
			OutputSession(const SessionCreateInfo& info, WorkManager& work) : Session(info, TC(""), false, work) {}
			using Session::Create;
			using Session::m_detoursLibrary;
			OutputRules rules;
			bool childFailure = false;
			bool ownFailure = false;
			u32 writes = 0;
			bool wroteBeforeWait = false;
			virtual bool ProcessThreadStart(ProcessImpl& process) override
			{
				rules.index = process.m_startInfo.rules->index;
				process.m_startInfo.rules = &rules;
				if (ownFailure)
					process.CallSession(MessageType_GetFullFileName, false);
				else
				{
					auto& child = *new ProcessImpl(*this, 100, &process, true);
					ProcessHandle handle(&child);
					if (!child.m_waitForParent.Create(EventResetType_Manual))
						return false;
					child.CallSession(MessageType_GetFullFileName, !childFailure);
					child.m_messageThreadDone.Set();
					process.m_childProcesses.push_back(handle);
				}
				return true;
			}
			virtual bool WriteFilesToDisk(ProcessImpl& process, WrittenFile**, u32) override
			{
				++writes;
				wroteBeforeWait = process.m_nativeProcessHandle != InvalidProcHandle;
				return true;
			}
		};
		StringBuffer<> root(testRootDir);
		root.Append(TCV("LibraryFailureOutputs"));
		CHECK_TRUE(DeleteAllFiles(logger, root.data));
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logger.m_writer);
		CHECK_TRUE(ctorSuccess);
		StorageCreateInfo storageInfo(root.data, logger.m_writer, server);
		StorageImpl storage(storageInfo);
		SessionCreateInfo sessionInfo(storage, logger.m_writer);
		sessionInfo.rootDir = root.data;
		OutputSession session(sessionInfo, server);
		StringBuffer<> detoursLib;
		CHECK_TRUE(GetDirectoryOfCurrentModule(logger, detoursLib));
		detoursLib.EnsureEndsWithSlash().Append(UBA_DETOURS_LIBRARY);
		char detoursPath[MaxPath];
		detoursLib.Parse(detoursPath, sizeof_array(detoursPath));
		session.m_detoursLibrary[u32(HostOperatingSystem)][IsHostArm] = detoursPath;
		CHECK_TRUE(session.Create(sessionInfo));
		session.rules.early = early;
		session.childFailure = childFailure;
		session.ownFailure = ownFailure;
		StringBuffer<> testApp;
		GetTestAppPath(logger, testApp);
		ProcessStartInfo startInfo;
		startInfo.application = testApp.data;
		startInfo.arguments = TC("write=library-output,contents");
		startInfo.workingDir = root.data;
		startInfo.writeOutputFilesOnFail = writeOnFail;
		ProcessHandle handle = session.RunProcess(startInfo, false);
		CHECK_TRUE(handle.IsValid());
		u32 expectedExitCode = childFailure || ownFailure ? UBA_EXIT_CODE(1) : 0;
		if (handle.GetExitCode() != expectedExitCode)
			for (auto& line : handle.GetLogLines())
				logger.Info(TC("%s"), line.text.c_str());
		CHECK_TRUEF(handle.GetExitCode() == expectedExitCode, TC("Unexpected exit code %u"), handle.GetExitCode());
		bool shouldWrite = writeOnFail || !(childFailure || ownFailure);
		CHECK_TRUE(session.writes == u32(shouldWrite));
		CHECK_TRUE(session.wroteBeforeWait == (early && shouldWrite));
		return true;
	}

	UBA_TEST(LibraryLookup, OutputEarlyControl)
	{
		return CheckLibraryFailureOutputs(logger, testRootDir, true, false, false, false);
	}

	UBA_TEST(LibraryLookup, OutputFailedChild)
	{
		return CheckLibraryFailureOutputs(logger, testRootDir, false, true, false, false);
	}

	UBA_TEST(LibraryLookup, OutputFailedChildEarly)
	{
		return CheckLibraryFailureOutputs(logger, testRootDir, true, true, false, false);
	}

	UBA_TEST(LibraryLookup, OutputFailedParentEarly)
	{
		return CheckLibraryFailureOutputs(logger, testRootDir, true, false, true, false);
	}

	UBA_TEST(LibraryLookup, OutputFailureOptIn)
	{
		return CheckLibraryFailureOutputs(logger, testRootDir, true, true, false, true);
	}

	UBA_TEST(LibraryLookup, RetryFailedDirectory)
	{
		StringBuffer<> root(testRootDir);
		root.Append(TCV("LibraryLookupDirectory"));
		CHECK_TRUE(DeleteAllFiles(logger, root.data));
		CHECK_TRUE(CreateDirectoryW(root.data));
		auto cleanup = MakeGuard([&]() { DeleteAllFiles(logger, root.data); });
		for (bool nested : {false, true})
		{
			StringBuffer<> blocker(root);
			blocker.EnsureEndsWithSlash().Append(TCV("blocker"));
			CHECK_TRUE(CreateTestFile(logger, root, TCV("blocker"), TCV("")));
			StringBuffer<> directory(blocker);
			directory.EnsureEndsWithSlash();
			if (nested)
				directory.Append(TCV("parent")).Append(PathSeparator);
			directory.Append(TCV("leaf"));
			DirectoryCache cache;
			CHECK_TRUE(!cache.CreateDirectory(logger, directory.data));
			CHECK_TRUE(!cache.CreateDirectory(logger, directory.data));
			CHECK_TRUE(DeleteFileW(blocker.data));
			CHECK_TRUE(CreateDirectoryW(blocker.data));
			bool alreadyExists = true;
			CHECK_TRUE(cache.CreateDirectory(logger, directory.data, &alreadyExists));
			u32 attributes = GetFileAttributesW(directory.data);
			CHECK_TRUE(!alreadyExists && attributes != INVALID_FILE_ATTRIBUTES && IsDirectory(attributes));
			CHECK_TRUE(cache.CreateDirectory(logger, directory.data, &alreadyExists));
			CHECK_TRUE(alreadyExists);
			CHECK_TRUE(DeleteAllFiles(logger, blocker.data));
		}
		return true;
	}
}
