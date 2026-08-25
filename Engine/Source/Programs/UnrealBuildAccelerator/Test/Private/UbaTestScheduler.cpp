// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaBinaryReaderWriter.h"
#include "UbaFile.h"
#include "UbaFileAccessor.h"
#include "UbaNetworkServer.h"
#include "UbaScheduler.h"
#include "UbaSessionServer.h"
#include "UbaTest.h"

UBA_DEFINE_TEST_GROUP(Scheduler, 140)

namespace uba
{
	static bool WriteUtf8TestFile(Logger& logger, const tchar* fileName, StringView contents)
	{
		Vector<u8> data;
		data.resize(GetUtf8WrittenBytes(contents.data, contents.count));
		BinaryWriter writer(data.data(), 0, data.size());
		writer.WriteUtf8String(contents.data, contents.count);

		FileAccessor file(logger, fileName);
		if (!file.CreateMemoryWrite(false, DefaultAttributes(), data.size()))
			return false;
		memcpy(file.GetData(), data.data(), data.size());
		return file.Close();
	}

	UBA_TEST(Scheduler, Local)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction& runProcess, uintptr_t extraData)
			{
				SchedulerCreateInfo info(session);
				Scheduler scheduler(info);

				ProcessStartInfo processInfo;
				processInfo.application = GetSystemApplication();
				processInfo.workingDir = workingDir;
				processInfo.arguments = GetSystemArguments();

				EnqueueProcessInfo epi(processInfo);
				scheduler.EnqueueProcess(epi);
				scheduler.Start();

				u32 queued, activeLocal, activeRemote, finished;
				do { scheduler.GetStats(queued, activeLocal, activeRemote, finished); } while (finished != 1);

				scheduler.Stop();
				return true;
			});
	}

	UBA_TEST(Scheduler, EnqueueFromFileKnownInputs)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
			{
				StringBuffer<> knownInputsFile;
				knownInputsFile.Append(workingDir).EnsureEndsWithSlash().Append(TCV("KnownInputs.txt"));
				CHECK_TRUE(WriteUtf8TestFile(logger, knownInputsFile.data, TCV("First.h\nSecond.hpp\n")));
				StringBuffer<> commonKnownInputsFile;
				commonKnownInputsFile.Append(workingDir).EnsureEndsWithSlash().Append(TCV("CommonKnownInputs.txt"));
				StringBuffer<> commonKnownInputs;
				commonKnownInputs.Append(knownInputsFile).Append('\n');
				CHECK_TRUE(WriteUtf8TestFile(logger, commonKnownInputsFile.data, commonKnownInputs));

				StringBuffer<> yamlFile;
				yamlFile.Append(workingDir).EnsureEndsWithSlash().Append(TCV("Actions.yaml"));
				StringBuffer<16 * 1024> yaml;
				yaml.Append(TCV("knowninputsfile: ")).Append(commonKnownInputsFile).Append('\n');
				yaml.Append(TCV("processes:\n"));
				for (u32 i = 0; i != 2; ++i)
				{
					yaml.Appendf(TC("  - id: %u\n"), i);
					yaml.Append(TCV("    app: ")).Append(GetSystemApplication()).Append('\n');
					yaml.Append(TCV("    dir: ")).Append(workingDir).Append('\n');
					yaml.Append(TCV("    knowninputsfile: ")).Append(knownInputsFile).Append('\n');
				}
				CHECK_TRUE(WriteUtf8TestFile(logger, yamlFile.data, yaml));

				SchedulerCreateInfo info(session);
				Scheduler scheduler(info);
				u32 enqueueCount = 0;
				bool callbackSucceeded = true;
				CHECK_TRUE(scheduler.EnqueueFromFile(yamlFile.data, [&](EnqueueProcessInfo& epi)
					{
						callbackSucceeded &= epi.knownInputsCount == 2;
						callbackSucceeded &= epi.knownInputsBytes == (TStrlen(TC("First.h")) + TStrlen(TC("Second.hpp")) + 3) * sizeof(tchar);
						const tchar* knownInput = (const tchar*)epi.knownInputs;
						callbackSucceeded &= knownInput && Equals(knownInput, TC("First.h"));
						if (knownInput)
						{
							knownInput += TStrlen(knownInput) + 1;
							callbackSucceeded &= Equals(knownInput, TC("Second.hpp"));
							knownInput += TStrlen(knownInput) + 1;
							callbackSucceeded &= *knownInput == 0;
						}

						// Changing the source list after the first action proves that the second
						// action reuses the already parsed list instead of reading the file again.
						if (enqueueCount++ == 0)
							callbackSucceeded &= WriteUtf8TestFile(logger, knownInputsFile.data, TCV("Changed.h\n"));
					}));
				CHECK_TRUE(callbackSucceeded);
				CHECK_TRUE(enqueueCount == 2);
				scheduler.Cancel();
				return true;
			});
	}

	bool RunSchedulerReuseTest(LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, bool isLocal)
	{
		SchedulerCreateInfo info(session);
		info.enableProcessReuse = true;
		info.maxLocalProcessors = isLocal ? 1 : 0;
		Scheduler scheduler(info);

		StringBuffer<> testApp;
		GetTestAppPath(logger, testApp);

		ProcessStartInfo processInfo;
		processInfo.application = testApp.data;
		processInfo.workingDir = workingDir;
		processInfo.arguments = TC("-reuse");

		EnqueueProcessInfo epi(processInfo);
		scheduler.EnqueueProcess(epi);
		scheduler.Start();

		u32 queued, activeLocal, activeRemote, finished;
		bool addSecond = true;
		do
		{
			scheduler.GetStats(queued, activeLocal, activeRemote, finished);
			if (finished == 1 && addSecond)
			{
				Sleep(100);
				scheduler.EnqueueProcess(epi);
				addSecond = false;
			}
		} while (finished != 2);

		if (!isLocal)
			session.GetServer().DisconnectClients();

		scheduler.Stop();

		return true;
	}

	UBA_TEST(Scheduler, LocalReuse)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction& runProcess, uintptr_t extraData)
			{
				return RunSchedulerReuseTest(logger, session, workingDir, true);
			});
	}

	UBA_TEST(Scheduler, RemoteReuse)
	{
		return RunRemote(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction& runProcess, uintptr_t extraData)
			{
				return RunSchedulerReuseTest(logger, session, workingDir, false);
			});
	}
}
