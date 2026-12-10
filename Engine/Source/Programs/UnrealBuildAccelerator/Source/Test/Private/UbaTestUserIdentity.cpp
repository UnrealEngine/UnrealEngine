// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaConfig.h"
#include "UbaLlvmDtLto.h"
#include "UbaProcess.h"
#include "UbaSessionServer.h"
#include "UbaStorageServer.h"

#if PLATFORM_LINUX
#include <pwd.h>
#endif

UBA_DEFINE_TEST_GROUP(UserIdentity, 175)

namespace uba
{
#if PLATFORM_LINUX
	static bool RunUserIdentityProcess(LoggerWithWriter& logger, const tchar* workingDir,
		const RunProcessFunction& runProcess, uintptr_t mapHome)
	{
		Vector<char> buffer(32768);
		struct passwd entry, *found;
		CHECK_TRUE(getpwuid_r(getuid(), &entry, buffer.data(), buffer.size(), &found) == 0 && found);
		struct passwd missing, *missingResult;
		Vector<char> scratch(32768);
		CHECK_TRUE(getpwnam_r("uba-missing-user-7982e75c", &missing, scratch.data(), scratch.size(), &missingResult) == 0 && !missingResult);
		CHECK_TRUE(entry.pw_dir && entry.pw_dir[0] == '/');
		u32 ids[] = { getuid(), getgid(), entry.pw_uid, entry.pw_gid };
		TString expected((const char*)ids, sizeof(ids));
		for (const char* value : { entry.pw_name, entry.pw_dir, entry.pw_shell, entry.pw_gecos })
			expected.append(value ? value : "").push_back(0);
		StringBuffer<MaxPath> expectedFile;
		CHECK_TRUE(CreateTestFile(expectedFile, logger, ToView(workingDir), TCV("user-info"), expected));
		StringBuffer<MaxPath> app;
		GetDirectoryOfCurrentModule(logger, app);
		app.EnsureEndsWithSlash().Append(TCV("UbaTestApp"));
		ProcessStartInfo info;
		info.application = app.data;
		info.workingDir = workingDir;
		TString arguments = mapHome == 2 ? "-userIdentityNative" : mapHome ? "-userIdentityVfs" : "-userIdentity";
		CHECK_TRUE(AppendLlvmDtLtoArgument(arguments, expectedFile.data, expectedFile.count));
		info.arguments = arguments.c_str();
		info.logLineUserData = &logger;
		info.logLineFunc = [](void* context, const tchar* line, u32, LogEntryType) { ((LoggerWithWriter*)context)->Info(TC("%s"), line); };
		ProcessHandle process = runProcess(info);
		CHECK_TRUE(process.IsValid() && process.WaitForExit(30000));
		for (auto& line : process.GetLogLines())
			logger.Info(TC("%s"), line.text.c_str());
		CHECK_TRUEF(process.GetExitCode() == 0, TC("UserIdentity exit code %u"), process.GetExitCode());
		return true;
	}

	static bool RunUserIdentity(LoggerWithWriter& logger, SessionServer&, const tchar* workingDir,
		const RunProcessFunction& runProcess, uintptr_t mapHome)
	{
		return RunUserIdentityProcess(logger, workingDir, runProcess, mapHome);
	}

	UBA_TEST(UserIdentity, RequestBounds)
	{
		bool success = true;
		NetworkServer server(success, {logger.m_writer});
		CHECK_TRUE(success);
		StorageCreateInfo storageInfo(testRootDir.data, logger.m_writer, server);
		StorageImpl storage(storageInfo);
		SessionCreateInfo sessionInfo(storage, logger.m_writer);
		sessionInfo.rootDir = testRootDir.data;
		struct UserSession : Session
		{
			UserSession(const SessionCreateInfo& info, WorkManager& work) : Session(info, TC(""), false, work) {}
			using Session::Create;
			using Session::GetUserInfo;
		} session(sessionInfo, server);
		CHECK_TRUE(session.Create(sessionInfo));
		StackBinaryWriter<64> request;
		StackBinaryWriter<UserInfoMaxSize> response;
		for (u32 size = 0; size != 5; ++size)
		{
			request.WriteByte(0);
			BinaryReader reader(request.GetData(), 0, size);
			CHECK_TRUE(!session.GetUserInfo(reader, response));
			CHECK_TRUE(response.GetPosition() == 0);
		}
		for (u32 mode = 0; mode != 4; ++mode)
		{
			request.Reset().WriteBool(true);
			request.WriteU32(0);
			if (mode == 0) request.Write7BitEncoded(~u64(0));
			if (mode == 1) request.Write7BitEncoded(UserInfoMaxSize + 1);
			if (mode == 2) request.Write7BitEncoded(1); // Missing payload.
			if (mode == 3) request.WriteString("a\0b", 3);
			BinaryReader reader(request.GetData(), 0, request.GetPosition());
			CHECK_TRUE(!session.GetUserInfo(reader, response));
			CHECK_TRUE(response.GetPosition() == 0);
		}
		request.Reset().WriteBool(false);
		request.WriteU32(getuid());
		request.WriteString("");
		BinaryReader reader(request.GetData(), 0, request.GetPosition());
		CHECK_TRUE(session.GetUserInfo(reader, response));
		CHECK_TRUE(response.GetPosition() > 9 && response.GetData()[0] == u8(UserInfoResult::Found));
		// A transport limit cannot be repaired by increasing the caller's passwd buffer.
		BinaryReader reader2(request.GetData(), 0, request.GetPosition());
		StackBinaryWriter<1> shortResponse;
		CHECK_TRUE(session.GetUserInfo(reader2, shortResponse));
		CHECK_TRUE(shortResponse.GetPosition() == 1 && shortResponse.GetData()[0] == u8(UserInfoResult::TooLarge));
		return true;
	}

	UBA_TEST(UserIdentity, Native) { return RunLocal(logger, testRootDir, RunUserIdentity, 2, false); }
	UBA_TEST(UserIdentity, Local) { return RunLocal(logger, testRootDir, RunUserIdentity); }
	UBA_TEST(UserIdentity, Remote) { return RunRemote(logger, testRootDir, Config{}, RunUserIdentity); }
	UBA_TEST(UserIdentity, VfsLocal) { return RunLocal(logger, testRootDir, RunUserIdentity, 1); }
	UBA_TEST(UserIdentity, VfsRemote) { return RunRemote(logger, testRootDir, Config{}, RunUserIdentity, 1); }
#endif
}
