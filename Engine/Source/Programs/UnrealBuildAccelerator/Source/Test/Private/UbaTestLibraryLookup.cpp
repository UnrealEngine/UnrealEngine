// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaFileAccessor.h"
#include "UbaNetworkBackendMemory.h"
#include "UbaNetworkClient.h"
#include "UbaNetworkServer.h"
#include "UbaProcess.h"
#include "UbaSessionClient.h"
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
