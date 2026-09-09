// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaBinaryReaderWriter.h"
#include "UbaFile.h"
#include "UbaFileAccessor.h"
#include "UbaNetworkServer.h"
#include "UbaProcess.h"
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

	// Exercise real scheduler callbacks without depending on a network outage or
	// memory pressure to cancel the local copy at exactly the wrong moment.
	struct SchedulerTestAccess
	{
		enum ReturnOrder { LocalFirst, RemoteFirst, Overlapping };

		class ReturningProcess final : public Process
		{
		public:
			ReturningProcess(Scheduler& scheduler, const ProcessStartInfo& info, bool remote, Event* atTransfer = nullptr, Event* allowTransfer = nullptr)
			: m_scheduler(scheduler), m_info(info), m_remote(remote), m_atTransfer(atTransfer), m_allowTransfer(allowTransfer) {}

			const ProcessStartInfo& GetStartInfo() const override { return m_info; }
			const Vector<ProcessLogLine>& GetLogLines() const override { return m_logLines; }
			const Vector<u8>& GetTrackedInputs() const override { return m_files; }
			const Vector<u8>& GetTrackedOutputs() const override { return m_files; }
			u32 GetExitCode() override { return ProcessCancelExitCode; }
			bool HasExited() override { return m_exited; }
			bool IsRemote() const override
			{
				// ProcessExited queries IsRemote a second time after decrementing
				// processCount, just before taking m_racingProcessesLock.
				if (m_remote && ++m_remoteQueries == 2 && m_atTransfer)
				{
					m_atTransfer->Set();
					m_allowTransfer->IsSet();
				}
				return m_remote;
			}
			bool Cancel() override
			{
				// A remote cancellation calls back inline. A local cancellation
				// completes after ProcessReturned releases m_wasReturnedLock.
				if (m_remote)
					Complete();
				return true;
			}
			bool WaitForExit(u32) override { Complete(); return true; }

		private:
			void Complete()
			{
				if (m_exited)
					return;
				ProcessHandle handle(this);
				m_scheduler.ProcessExited((Scheduler::ExitProcessInfo*)m_info.userData, handle);
				m_exited = true;
			}

			Scheduler& m_scheduler;
			ProcessStartInfo m_info;
			bool m_remote;
			bool m_exited = false;
			mutable u32 m_remoteQueries = 0;
			Event* m_atTransfer;
			Event* m_allowTransfer;
			Vector<ProcessLogLine> m_logLines;
			Vector<u8> m_files;
		};

		static bool RunReturnedRace(LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, ReturnOrder order)
		{
			SchedulerCreateInfo createInfo(session);
			createInfo.memWatchdog = false;
			createInfo.maxRacingPercent = 0;
			Scheduler scheduler(createInfo);

			ProcessStartInfo processInfo;
			processInfo.application = GetSystemApplication();
			processInfo.arguments = GetSystemArguments();
			processInfo.workingDir = workingDir;
			processInfo.description = TC("Disconnect racing regression");
			EnqueueProcessInfo enqueueInfo(processInfo);
			u32 index = scheduler.EnqueueProcess(enqueueInfo);
			auto& entry = scheduler.m_processEntries[index];
			scheduler.EraseFromQueue(scheduler.GetReadyToRunQueue(entry), index);
			entry.runStatus = Scheduler::RunStatus_Running;
			scheduler.TransitionStats(entry, Scheduler::StatsState_Active, 1.0f);
			scheduler.StatsRunning(scheduler.m_stats, Scheduler::Category_Remote, 1, 1.0f);
			scheduler.m_activeRacingProcessWeight = 1.0f;

			// Keep one reference ourselves, in addition to the two exit callbacks.
			Scheduler::ExitProcessInfo exitInfo;
			exitInfo.scheduler = &scheduler;
			exitInfo.startInfo = entry.info;
			exitInfo.refCount = 3;
			exitInfo.processIndex = index;
			exitInfo.processCount = 2;
			exitInfo.runningCategory = Scheduler::Category_Remote;
			processInfo.userData = &exitInfo;

			// Make a RED failure report normally instead of asserting during Stop.
			auto cleanup = MakeGuard([&]() { entry.runStatus = Scheduler::RunStatus_Skipped; });
			Event atTransfer(EventResetType_Manual);
			Event allowTransfer(EventResetType_Manual);
			auto localProcess = new ReturningProcess(scheduler, processInfo, false);
			auto remoteProcess = new ReturningProcess(scheduler, processInfo, true,
				order == Overlapping ? &atTransfer : nullptr, &allowTransfer);
			ProcessHandle local(localProcess);
			ProcessHandle remote(remoteProcess);

			bool localReturned = false;
			bool remoteReturned = false;
			if (order == Overlapping)
			{
				// The memory/racing watchdog holds this lock until local
				// ProcessReturned finishes. Pause the disconnect's first exit
				// callback while the local callback consumes the last process.
				SCOPED_FUTEX(scheduler.m_racingProcessesLock, lock);
				Thread disconnect([&]() { remoteReturned = scheduler.ProcessReturned(*remoteProcess, false); return 0; }, TC("UbaTestDisconnect"));
				atTransfer.IsSet();
				localReturned = scheduler.ProcessReturned(*localProcess, true);
				lock.Leave();
				allowTransfer.Set();
				disconnect.Wait();
			}
			else if (order == LocalFirst)
			{
				localReturned = scheduler.ProcessReturned(*localProcess, true);
				remoteReturned = scheduler.ProcessReturned(*remoteProcess, false);
			}
			else
			{
				remoteReturned = scheduler.ProcessReturned(*remoteProcess, false);
				localReturned = scheduler.ProcessReturned(*localProcess, true);
			}

			CHECK_TRUE(localReturned && remoteReturned);
			CHECK_TRUE(exitInfo.processCount == 0);
			CHECK_TRUE(exitInfo.refCount == 1);
			CHECK_TRUE(entry.runStatus == Scheduler::RunStatus_QueuedForRun);
			CHECK_TRUE(scheduler.GetQueueCount(scheduler.GetReadyToRunQueue(entry)) == 1);
			CHECK_TRUE(scheduler.m_activeLocalProcessWeight == 0.0f);
			CHECK_TRUE(scheduler.m_activeRacingProcessWeight == 0.0f);
			CHECK_TRUE(scheduler.m_stats.runningLocalCount == 0);
			CHECK_TRUE(scheduler.m_stats.runningRemoteCount == 0);
			CHECK_TRUE(scheduler.m_updateThreadWakeup.IsSet(0));
			scheduler.m_updateThreadWakeup.Set(); // Restore the auto-reset wakeup consumed by the check.

			// Finally run the returned entry for real and require exactly one
			// completion, rather than merely checking an internal queue flag.
			cleanup.Cancel();
			Event finished(EventResetType_Manual);
			Atomic<u32> completionCount = 0;
			scheduler.SetProcessFinishedCallback([&](u32, const ProcessHandle&) { ++completionCount; finished.Set(); });
			scheduler.Start();
			finished.IsSet();
			scheduler.Stop();
			CHECK_TRUE(completionCount == 1);
			CHECK_TRUE(scheduler.m_finishedProcesses == 1);
			return true;
		}
	};

	UBA_TEST(Scheduler, DisconnectRacingLocalFirst)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
			{ return SchedulerTestAccess::RunReturnedRace(logger, session, workingDir, SchedulerTestAccess::LocalFirst); });
	}

	UBA_TEST(Scheduler, DisconnectRacingRemoteFirst)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
			{ return SchedulerTestAccess::RunReturnedRace(logger, session, workingDir, SchedulerTestAccess::RemoteFirst); });
	}

	UBA_TEST(Scheduler, DisconnectRacingOverlapping)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
			{ return SchedulerTestAccess::RunReturnedRace(logger, session, workingDir, SchedulerTestAccess::Overlapping); });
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
