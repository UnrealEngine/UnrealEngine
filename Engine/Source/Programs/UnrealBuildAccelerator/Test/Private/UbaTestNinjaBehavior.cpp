// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaTest.h"
#include "UbaFileAccessor.h"
#include "UbaBinaryReaderWriter.h"
#include "UbaHash.h"
#include "UbaProcess.h"
#include "UbaSessionServer.h"

#if PLATFORM_LINUX
#include <sys/stat.h>
#include <fcntl.h>

UBA_DEFINE_TEST_GROUP(NinjaBehavior, 177)

namespace uba
{
	struct NinjaFixture
	{
		LoggerWithWriter& logger;
		SessionServer& session;
		StringView dir;
		TString output;

		bool Write(const char* name, StringView text)
		{
			StringBuffer<MaxPath> path(dir);
			path.Append(name);
			// Create the fixture one component at a time; the shared recursive
			// directory helper has a separate 512-character scratch limit.
			for (u32 i = dir.count; i < path.count; ++i)
				if (path[i] == '/')
				{
					path[i] = 0;
					CHECK_TRUE(mkdir(path.data, 0755) == 0 || errno == EEXIST);
					path[i] = '/';
				}
			FileAccessor file(logger, path.data);
			CHECK_TRUE(file.CreateWrite(false, DefaultAttributes(), text.count));
			CHECK_TRUE(file.Write(text.data, text.count, 0, true));
			return file.Close();
		}

		bool Read(const char* name, TString& text)
		{
			StringBuffer<MaxPath> path(dir);
			path.Append(name);
			FileAccessor file(logger, path.data);
			CHECK_TRUE(file.OpenMemoryRead());
			text.assign((const char*)file.GetData(), file.GetSize());
			return true;
		}

		bool Run(const char* options, bool success = true)
		{
			StringBuffer<> ninja;
			CHECK_TRUE(GetDirectoryOfCurrentModule(logger, ninja));
			ninja.EnsureEndsWithSlash().Append(TCV("UbaNinja"));
			StringBuffer<4096> args(TCV("-c '\""));
			args.Append(ninja).Append(TCV("\" -C \"")).Append(dir).Append(TCV("\" ")).Append(options);
			args.Append(TCV(" all > \"")).Append(dir).Append(TCV("run.log\" 2>&1'"));
			ProcessStartInfo info;
			info.application = TC("/bin/sh");
			info.arguments = args.data;
			info.workingDir = dir.data;
			ProcessHandle process = session.RunProcess(info, true, false);
			CHECK_TRUE(process.IsValid());
			auto cancel = MakeGuard([&]() { if (!process.HasExited()) { process.Cancel(); process.WaitForExit(30'000); } });
			CHECK_TRUE(process.WaitForExit(30'000));
			CHECK_TRUE(Read("run.log", output));
			CHECK_TRUEF((process.GetExitCode() == 0) == success, TC("Ninja %s exited %u: %s"), options, process.GetExitCode(), output.c_str());
			CHECK_TRUE(success || !ToView(output).Contains(TCV("Build successful!")));
			return true;
		}
	};

	static bool TestNinjaMode(LoggerWithWriter& logger, const StringBufferBase& testRootDir, const char* options, bool commands)
	{
		return RunLocal(logger, testRootDir, [=](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("build.ninja", TCV("rule write\n  command = printf mode-sentinel > result\nbuild result: write\nbuild all: phony result\n")));
			CHECK_TRUE(f.Run("-stop-on-error"));
			TString log, deps;
			CHECK_TRUE(f.Read(".ninja_log", log) && f.Read(".ninja_deps", deps));
			StringBuffer<> result(f.dir);
			result.Append(TCV("result"));
			struct stat before, after;
			CHECK_TRUE(stat(result.data, &before) == 0);
			CHECK_TRUE(f.Run(options));
			CHECK_TRUEF(ToView(f.output).Contains(TCV("printf mode-sentinel")) == commands, TC("Unexpected command selection: %s"), f.output.c_str());
			CHECK_TRUE(stat(result.data, &after) == 0);
			CHECK_TRUE(before.st_mtim.tv_sec == after.st_mtim.tv_sec && before.st_mtim.tv_nsec == after.st_mtim.tv_nsec);
			TString nextLog, nextDeps;
			CHECK_TRUE(f.Read(".ninja_log", nextLog) && f.Read(".ninja_deps", nextDeps));
			CHECK_TRUE(log == nextLog && deps == nextDeps);
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, DryRunClean) { return TestNinjaMode(logger, testRootDir, "-dry-run -v", false); }
	UBA_TEST(NinjaBehavior, DryRunAlias) { return TestNinjaMode(logger, testRootDir, "-n -v", false); }
	UBA_TEST(NinjaBehavior, DryRebuild) { return TestNinjaMode(logger, testRootDir, "-dry-run -rebuild -v", true); }
	UBA_TEST(NinjaBehavior, Commands) { return TestNinjaMode(logger, testRootDir, "-t commands", true); }

	UBA_TEST(NinjaBehavior, Explain)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("build.ninja", TCV("rule write\n  command = printf ok > result\nbuild result: write\nbuild all: phony result\n")));
			CHECK_TRUE(f.Run(""));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("result")).data));
			CHECK_TRUE(f.Run("-n -d explain"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("UTD[missing-out]: result")));
			CHECK_TRUE(f.Run("-d", false));
			CHECK_TRUE(f.Run("-d unknown", false));
			return true;
		});
	}

	static bool TestNinjaBadLog(LoggerWithWriter& logger, const StringBufferBase& testRootDir, const char* name, StringView contents)
	{
		return RunLocal(logger, testRootDir, [=](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("build.ninja", TCV("rule write\n  command = printf changed > result\nbuild result: write\nbuild all: phony result\n")));
			CHECK_TRUE(f.Write("result", TCV("preserve")));
			CHECK_TRUE(f.Write(name, contents));
			for (const char* mode : { "-stop-on-error", "-dry-run", "-clean", "-rebuild" })
			{
				CHECK_TRUE(f.Run(mode, false));
				TString bytes;
				CHECK_TRUE(f.Read(name, bytes));
				CHECK_TRUE(bytes.size() == contents.count && !memcmp(bytes.data(), contents.data, contents.count));
				CHECK_TRUE(f.Read("result", bytes) && bytes == "preserve");
			}
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, BadLog) { return TestNinjaBadLog(logger, testRootDir, ".ninja_log", TCV("not a ninja log\n")); }
	UBA_TEST(NinjaBehavior, BadDeps) { return TestNinjaBadLog(logger, testRootDir, ".ninja_deps", TCV("not ninja deps\n")); }
	UBA_TEST(NinjaBehavior, TruncatedDeps)
	{
		const char bytes[] = "# ninjadeps\n\x04\0\0\0\x10\0\0\x80\0";
		return TestNinjaBadLog(logger, testRootDir, ".ninja_deps", StringView(bytes, sizeof(bytes) - 1));
	}

	static bool TestNinjaSaveFailure(LoggerWithWriter& logger, const StringBufferBase& testRootDir, const char* name)
	{
		return RunLocal(logger, testRootDir, [=](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			TString manifest = TString("rule write\n  command = printf ok > result && mkdir ") + name + "\nbuild result: write\nbuild all: phony result\n";
			CHECK_TRUE(f.Write("build.ninja", ToView(manifest)));
			CHECK_TRUE(f.Run("-stop-on-error", false));
			CHECK_TRUE(ToView(f.output).Contains(TCV("Failed to create")));
			// The next invocation must also reject a log that cannot be read.
			CHECK_TRUE(f.Run("-dry-run", false));
			return true;
		});
	}
	UBA_TEST(NinjaBehavior, SaveDepsFailure) { return TestNinjaSaveFailure(logger, testRootDir, ".ninja_deps"); }
	UBA_TEST(NinjaBehavior, SaveLogFailure) { return TestNinjaSaveFailure(logger, testRootDir, ".ninja_log"); }

	UBA_TEST(NinjaBehavior, LongLogPaths)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			TString prefix;
			for (u32 i = 0; i != 12; ++i) prefix += TString(60, 'a') + "/";
			TString source = prefix + "source", result = prefix + "result";
			CHECK_TRUE(f.Write(source.c_str(), TCV("input")) && f.Write(result.c_str(), TCV("output")));
			const char* command = "printf long-path-sentinel";
			TString manifest = TString("rule write\n  command = ") + command + "\nbuild " + result + ": write\nbuild all: phony " + result + "\n";
			CHECK_TRUE(f.Write("build.ninja", ToView(manifest)));
			// Seed standard Ninja logs without executing through the separate
			// shared detours path limits; exercise loading and dirty selection.
			StringBuffer<MaxPath> fullResult(f.dir), fullSource(f.dir);
			fullResult.Append(result); fullSource.Append(source);
			struct stat outputStat;
			CHECK_TRUE(stat(fullResult.data, &outputStat) == 0);
			u64 mtime = u64(outputStat.st_mtim.tv_sec) * 10'000'000 + u64(outputStat.st_mtim.tv_nsec / 100);
			StringBuffer<4096> log;
			log.Appendf(TC("# ninja log v5\n0\t0\t%llu\t%s\t%llx\n"), mtime, result.c_str(), ToStringKeyNoCheck(command, TStrlen(command)).a);
			CHECK_TRUE(f.Write(".ninja_log", log));
			u8 data[4096];
			BinaryWriter writer(data, 0, sizeof(data));
			writer.WriteBytes("# ninjadeps\n", 12); writer.WriteU32(4);
			u32 id = 0;
			for (const TString* path : { &result, &source })
			{
				u32 len = u32(path->size()), padded = (len + 3) & ~3u;
				writer.WriteU32(padded + 4); writer.WriteBytes(path->data(), len);
				for (u32 i = len; i < padded; ++i) writer.WriteByte(0);
				writer.WriteU32(~id++);
			}
			writer.WriteU32(0x80000010); writer.WriteU32(0);
			writer.WriteU32(u32(mtime)); writer.WriteU32(u32(mtime >> 32)); writer.WriteU32(1);
			CHECK_TRUE(f.Write(".ninja_deps", StringView((const char*)data, u32(writer.GetPosition()))));
			CHECK_TRUE(f.Run("-dry-run -v"));
			CHECK_TRUE(!ToView(f.output).Contains(TCV("printf long-path-sentinel")));
			timespec changed[] = {outputStat.st_mtim, outputStat.st_mtim};
			changed[1].tv_sec += 10;
			CHECK_TRUE(utimensat(AT_FDCWD, fullSource.data, changed, 0) == 0);
			CHECK_TRUE(f.Run("-dry-run -v"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("printf long-path-sentinel")));
			return true;
		});
	}

}
#endif
