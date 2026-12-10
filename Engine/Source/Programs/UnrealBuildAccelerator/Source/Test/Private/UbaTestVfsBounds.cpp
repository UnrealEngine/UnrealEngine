// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaConfig.h"
#include "UbaLlvmDtLto.h"
#include "UbaProcess.h"

UBA_DEFINE_TEST_GROUP(VfsBounds, 175)

namespace uba
{
#if PLATFORM_LINUX
	static bool RunVfsBounds(LoggerWithWriter& logger, SessionServer&, const tchar* workingDir,
		const RunProcessFunction& runProcess, uintptr_t mode)
	{
		// Runtime VFS registration uses the preload export; StaticStub/VfsBounds.py covers the stub.
		StringBuffer<MaxPath> app;
		GetDirectoryOfCurrentModule(logger, app);
		app.EnsureEndsWithSlash().Append(TCV("UbaTestApp"));
		StringBuffer<> args;
		args.Append(TCV("-vfsBounds ")).AppendValue(mode);
		TString arguments = args.ToString();
		CHECK_TRUE(AppendLlvmDtLtoArgument(arguments, workingDir, TStrlen(workingDir)));
		ProcessStartInfo info;
		info.application = app.data;
		info.workingDir = workingDir;
		info.arguments = arguments.c_str();
		info.logLineUserData = &logger;
		info.logLineFunc = [](void* context, const tchar* line, u32, LogEntryType) { ((LoggerWithWriter*)context)->Info(TC("%s"), line); };
		ProcessHandle process = runProcess(info);
		CHECK_TRUE(process.IsValid() && process.WaitForExit(~0u));
		for (auto& line : process.GetLogLines())
			logger.Info(TC("%s"), line.text.c_str());
		CHECK_TRUEF(process.GetExitCode() == 0, TC("VfsBounds exit code %u"), process.GetExitCode());
		return true;
	}

	UBA_TEST(VfsBounds, Native) { return RunLocal(logger, testRootDir, RunVfsBounds, 5, false); }
	UBA_TEST(VfsBounds, FitLocal) { return RunLocal(logger, testRootDir, RunVfsBounds, 0); }
	UBA_TEST(VfsBounds, FitRemote) { return RunRemote(logger, testRootDir, Config{}, RunVfsBounds, 0); }
	UBA_TEST(VfsBounds, TerminatorLocal) { return RunLocal(logger, testRootDir, RunVfsBounds, 1); }
	UBA_TEST(VfsBounds, TerminatorRemote) { return RunRemote(logger, testRootDir, Config{}, RunVfsBounds, 1); }
	UBA_TEST(VfsBounds, OverflowLocal) { return RunLocal(logger, testRootDir, RunVfsBounds, 2); }
	UBA_TEST(VfsBounds, OverflowRemote) { return RunRemote(logger, testRootDir, Config{}, RunVfsBounds, 2); }
	UBA_TEST(VfsBounds, LargeLocal) { return RunLocal(logger, testRootDir, RunVfsBounds, 3); }
	UBA_TEST(VfsBounds, LargeRemote) { return RunRemote(logger, testRootDir, Config{}, RunVfsBounds, 3); }
	UBA_TEST(VfsBounds, ChainLocal) { return RunLocal(logger, testRootDir, RunVfsBounds, 4); }
	UBA_TEST(VfsBounds, ChainRemote) { return RunRemote(logger, testRootDir, Config{}, RunVfsBounds, 4); }
#endif
}
