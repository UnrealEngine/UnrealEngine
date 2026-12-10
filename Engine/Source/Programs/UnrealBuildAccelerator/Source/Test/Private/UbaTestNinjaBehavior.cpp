// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		bool Run(const char* options, bool success = true, const char* target = "all")
		{
			StringBuffer<> ninja;
			CHECK_TRUE(GetDirectoryOfCurrentModule(logger, ninja));
			ninja.EnsureEndsWithSlash().Append(TCV("UbaNinja"));
			StringBuffer<4096> args(TCV("-c '\""));
			args.Append(ninja).Append(TCV("\" -C \"")).Append(dir).Append(TCV("\" ")).Append(options);
			args.Append(' ').Append(target).Append(TCV(" > \"")).Append(dir).Append(TCV("run.log\" 2>&1'"));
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


	static bool CheckNinjaContents(NinjaFixture& f, const char* name, const char* expected)
	{
		auto& logger = f.logger;
		TString text;
		CHECK_TRUE(f.Read(name, text));
		CHECK_TRUEF(text == expected, TC("Unexpected contents of %s: %s"), name, text.c_str());
		return true;
	}

	static bool CheckNinjaNoop(NinjaFixture& f)
	{
		auto& logger = f.logger;
		CHECK_TRUE(f.Run("-stop-on-error"));
		CHECK_TRUEF(ToView(f.output).Contains(TCV("Total processed: 0 ")), TC("Expected no work: %s"), f.output.c_str());
		return true;
	}

	UBA_TEST(NinjaBehavior, DirectoryFreshness)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("inputs/file", TCV("input")));
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule make\n  command = mkdir -p $out\n"
				"build output: make | inputs\nbuild ordered: make || inputs\nbuild all: phony output ordered\n")));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaNoop(f));
			StringBuffer<> output(f.dir), ordered(f.dir), inputs(f.dir);
			struct stat outStat, orderStat;
			CHECK_TRUE(stat(output.Append(TCV("output")).data, &outStat) == 0 && stat(ordered.Append(TCV("ordered")).data, &orderStat) == 0);
			timespec times[] = {{0, UTIME_OMIT}, {Max(outStat.st_mtim.tv_sec, orderStat.st_mtim.tv_sec) + 10, 0}};
			CHECK_TRUE(utimensat(AT_FDCWD, inputs.Append(TCV("inputs")).data, times, 0) == 0);
			CHECK_TRUE(f.Run("-n -v"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("mkdir -p output")) && !ToView(f.output).Contains(TCV("mkdir -p ordered")));
			CHECK_TRUE(DeleteAllFiles(logger, inputs.data));
			CHECK_TRUE(f.Run("-n -d explain") && ToView(f.output).Contains(TCV("UTD[missing-input]: output")));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, TargetSelection)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("input", TCV("data")));
			CHECK_TRUE(f.Write("build.ninja", TCV("rule copy\n  command = cp input $out\nbuild obj/a: copy input\nbuild obj/b: copy input\nbuild unwanted: copy input\n")));
			CHECK_TRUE(f.Run("-targets=obj/a,", false, "") && ToView(f.output).Contains(TCV("non-empty target name")));
			CHECK_TRUE(f.Run("", false, "obj/a typo") && ToView(f.output).Contains(TCV("Unknown Ninja target 'typo'")));
			CHECK_TRUE(!FileExists(logger, StringBuffer<>(f.dir).Append(TCV("obj/a")).data));
			CHECK_TRUE(f.Run("", true, "./obj/a") && CheckNinjaContents(f, "obj/a", "data"));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("obj/a")).data));
			CHECK_TRUE(f.Run("-targets=obj/a,obj/./b", true, "") && CheckNinjaContents(f, "obj/a", "data") && CheckNinjaContents(f, "obj/b", "data"));
			CHECK_TRUE(f.Run("-n", true, "input") && ToView(f.output).Contains(TCV("Would build 0 processes")));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("input")).data));
			CHECK_TRUE(f.Run("-n", false, "input"));
			CHECK_TRUE(!FileExists(logger, StringBuffer<>(f.dir).Append(TCV("unwanted")).data));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, PathExpansion)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("a'b source$", TCV("input")));
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule copy\n  command = cat $in>$out\n"
				"rule response\n  command = cat $rspfile > $out\n  rspfile = $out.rsp\n  rspfile_content = response\n"
				"src = a'b\nsrc = ${src}$ source$$\nbuild stamp: copy $src\nsrc = changed\n"
				"build $name: copy $src\n  name = stamp$$tail\n  src = a'b$ source$$\n"
				"build spaced$ $$name: response\nbuild all: phony stamp stamp$$tail spaced$ $$name\n")));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "stamp", "input") && CheckNinjaContents(f, "stamp$tail", "input"));
			CHECK_TRUE(CheckNinjaContents(f, "spaced $name", "response") && CheckNinjaNoop(f));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("stamp")).data));
			CHECK_TRUE(f.Run("-stop-on-error") && ToView(f.output).Contains(TCV("Total processed: 1 ")));
			CHECK_TRUE(CheckNinjaContents(f, "stamp", "input") && CheckNinjaNoop(f));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, ResponseFileChanges)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("first", TCV("a")) && f.Write("second", TCV("b")));
			auto manifest = [&](const char* inputs)
			{
				StringBuffer<> text(TCV("rule link\n  command = cat $rspfile > $out\n  rspfile = $out.rsp\n  rspfile_content = $in_newline\nbuild output: link "));
				return f.Write("build.ninja", text.Append(inputs).Append(TCV("\nbuild all: phony output\n")));
			};
			CHECK_TRUE(manifest("first second") && f.Run("") && CheckNinjaContents(f, "output", "first\nsecond"));
			CHECK_TRUE(manifest("first") && f.Run("-n -d explain") && ToView(f.output).Contains(TCV("UTD[cmd-hash]: output")));
			CHECK_TRUE(f.Run("") && CheckNinjaContents(f, "output", "first") && CheckNinjaNoop(f));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, PhonyFreshness)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("target", TCV("input")));
			StringBuffer<> source(f.dir);
			CHECK_TRUE(symlink("target", source.Append(TCV("source")).data) == 0);
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule make\n  command = touch $out\n"
				"build result: make middle\nbuild middle: phony | alias\nbuild alias: phony source\n"
				"build ordered: make || middle\nbuild all: phony result ordered\n")));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaNoop(f));
			StringBuffer<> result(f.dir), alias(f.dir);
			struct stat info;
			CHECK_TRUE(stat(result.Append(TCV("result")).data, &info) == 0);
			timespec newer[] = {{0, UTIME_OMIT}, {info.st_mtim.tv_sec + 10, 0}};
			CHECK_TRUE(utimensat(AT_FDCWD, source.data, newer, 0) == 0);
			CHECK_TRUE(f.Run("-n -v"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("touch result")) && !ToView(f.output).Contains(TCV("touch ordered")));
			CHECK_TRUE(symlink("target", alias.Append(TCV("alias")).data) == 0);
			timespec epoch[2]{};
			CHECK_TRUE(utimensat(AT_FDCWD, alias.data, epoch, AT_SYMLINK_NOFOLLOW) == 0);
			CHECK_TRUE(CheckNinjaNoop(f));
			CHECK_TRUE(utimensat(AT_FDCWD, alias.data, newer, AT_SYMLINK_NOFOLLOW) == 0);
			CHECK_TRUE(f.Run("-n -v") && ToView(f.output).Contains(TCV("touch result")));
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule make\n  command = touch $out\n"
				"build result: make force\nbuild force: phony\nbuild ordered: make || force\nbuild all: phony result ordered\n")));
			CHECK_TRUE(f.Run("-n -v"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("touch result")) && !ToView(f.output).Contains(TCV("touch ordered")));
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule make\n  command = touch $out\nrule virtual\n  command = touch marker\n"
				"build v: virtual\n  phony_output = true\nbuild middle: phony v\nbuild result: make middle\nbuild all: phony result\n")));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaNoop(f));
			CHECK_TRUE(f.Write("v", TCV("leftover")));
			CHECK_TRUE(utimensat(AT_FDCWD, StringBuffer<>(f.dir).Append(TCV("v")).data, epoch, 0) == 0);
			CHECK_TRUE(utimensat(AT_FDCWD, result.data, epoch, 0) == 0);
			CHECK_TRUE(f.Run("-n -v") && ToView(f.output).Contains(TCV("touch result")) && !ToView(f.output).Contains(TCV("touch marker")));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, GeneratedOrderOnly)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("input", TCV("first")));
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule generate\n  command = cat input > generated.h\n"
				"rule consume\n  command = cat generated.h > output\n"
				"build generated.h: generate input\nbuild output: consume || generated.h\nbuild all: phony output\n")));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "output", "first"));
			CHECK_TRUE(CheckNinjaNoop(f));
			CHECK_TRUE(f.Write("input", TCV("second")));
			TString oldLog, oldDeps, nextLog, nextDeps;
			CHECK_TRUE(f.Read(".ninja_log", oldLog) && f.Read(".ninja_deps", oldDeps));
			CHECK_TRUE(f.Run("-n -v"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("cat input")) && ToView(f.output).Contains(TCV("cat generated.h")));
			CHECK_TRUE(f.Read(".ninja_log", nextLog) && f.Read(".ninja_deps", nextDeps));
			CHECK_TRUE(oldLog == nextLog && oldDeps == nextDeps && CheckNinjaContents(f, "output", "first"));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "output", "second"));
			CHECK_TRUE(CheckNinjaNoop(f));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("generated.h")).data));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "generated.h", "second"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("Total processed: 2 ")));
			CHECK_TRUE(CheckNinjaNoop(f));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, GeneratedChain)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("input", TCV("first")));
			auto manifest = [&](bool bootstrap, bool cycle)
			{
				TString text = "rule generate\n  command = sleep 0.1; cat input > generated.h && touch stamp\nrule middle\n  command = cat \"";
				text += f.dir.data;
				text += "./generated.h\" > middle.h\nrule consume\n  command = cat ./middle.h > $out\nbuild stamp | generated.h: generate input";
				if (cycle) text += " output0";
				text += "\nbuild middle.h: middle";
				if (bootstrap) text += " || generated.h";
				for (u32 i = 0; i != 8; ++i)
				{
					StringBuffer<> edge;
					edge.Appendf(TC("\nbuild output%u: consume%s"), i, bootstrap ? " || middle.h" : "");
					text += edge.data;
				}
				text += "\nbuild all: phony output0 output1 output2 output3 output4 output5 output6 output7\n";
				return f.Write("build.ninja", ToView(text));
			};
			auto check = [&](const char* expected)
			{
				CHECK_TRUE(CheckNinjaContents(f, "generated.h", expected) && CheckNinjaContents(f, "middle.h", expected));
				for (u32 i = 0; i != 8; ++i)
				{
					StringBuffer<> name;
					name.Appendf(TC("output%u"), i);
					CHECK_TRUE(CheckNinjaContents(f, name.data, expected));
				}
				return true;
			};
			CHECK_TRUE(manifest(true, false) && f.Run("-stop-on-error") && check("first"));
			CHECK_TRUE(manifest(false, false) && CheckNinjaNoop(f));
			CHECK_TRUE(f.Write("input", TCV("second")));
			CHECK_TRUE(f.Run("-stop-on-error") && check("second") && CheckNinjaNoop(f));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("generated.h")).data));
			CHECK_TRUE(f.Write("input", TCV("third")));
			CHECK_TRUE(f.Run("-stop-on-error") && check("third") && CheckNinjaNoop(f));
			TString log, deps, nextLog, nextDeps;
			CHECK_TRUE(f.Read(".ninja_log", log) && f.Read(".ninja_deps", deps));
			CHECK_TRUE(manifest(false, true) && f.Run("-stop-on-error", false));
			CHECK_TRUE(ToView(f.output).Contains(TCV("Dependency cycle")) && check("third"));
			CHECK_TRUE(f.Run("-rebuild -stop-on-error", false));
			CHECK_TRUE(ToView(f.output).Contains(TCV("Dependency cycle")) && check("third"));
			CHECK_TRUE(f.Read(".ninja_log", nextLog) && f.Read(".ninja_deps", nextDeps));
			CHECK_TRUE(log == nextLog && deps == nextDeps);
			return true;
		});
	}

	// Seed standard Ninja v4 records to cover imported logs and multiple records
	// for an edge's outputs, independently of which outputs UBA records itself.
	static bool WriteNinjaDeps(NinjaFixture& f, const Vector<TString>& paths, const Vector<Vector<u32>>& records)
	{
		u8 data[4096];
		BinaryWriter writer(data, 0, sizeof(data));
		writer.WriteBytes("# ninjadeps\n", 12); writer.WriteU32(4);
		for (u32 id = 0; id != paths.size(); ++id)
		{
			const auto& path = paths[id];
			u32 len = u32(path.size()), padded = (len + 3) & ~3u;
			writer.WriteU32(padded + 4); writer.WriteBytes(path.data(), len);
			for (u32 i = len; i < padded; ++i) writer.WriteByte(0);
			writer.WriteU32(~id);
		}
		for (const auto& ids : records)
		{
			writer.WriteU32(0x80000000 | (8 + u32(ids.size()) * 4));
			writer.WriteU32(ids[0]); writer.WriteU64(0);
			for (u32 i = 1; i != ids.size(); ++i) writer.WriteU32(ids[i]);
		}
		return f.Write(".ninja_deps", StringView((const char*)data, u32(writer.GetPosition())));
	}

	UBA_TEST(NinjaBehavior, SourceSymlinkFreshness)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			auto setTime = [&](const char* name, time_t seconds)
			{
				timespec times[] = {{0, UTIME_OMIT}, {seconds, 0}};
				return utimensat(AT_FDCWD, StringBuffer<>(f.dir).Append(name).data, times, AT_SYMLINK_NOFOLLOW) == 0;
			};
			StringBuffer<> source(f.dir), logged(f.dir);
			source.Append(TCV("source"));
			logged.Append(TCV("logged"));
			CHECK_TRUE(f.Write("target", TCV("first")) && symlink("target", source.data) == 0 && symlink("target", logged.data) == 0);
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule read\n  command = cat $dep > $out\n"
				"build declared: read source\n  dep = source\nbuild discovered: read\n  dep = logged\nbuild all: phony declared discovered\n")));
			CHECK_TRUE(f.Run("-stop-on-error"));
			CHECK_TRUE(WriteNinjaDeps(f, {"discovered", "logged"}, {{0, 1}}));
			CHECK_TRUE(f.Write("target", TCV("second")) && setTime("target", 300));
			CHECK_TRUE(setTime("declared", 200) && setTime("discovered", 200) && setTime("source", 100) && setTime("logged", 100));
			CHECK_TRUE(f.Run("-stop-on-error"));
			CHECK_TRUE(CheckNinjaContents(f, "declared", "second") && CheckNinjaContents(f, "discovered", "second") && CheckNinjaNoop(f));

			CHECK_TRUE(f.Write("older", TCV("third")) && setTime("older", 100));
			CHECK_TRUE(DeleteFileW(logged.data) && symlink("older", logged.data) == 0 && setTime("logged", 300));
			CHECK_TRUE(setTime("discovered", 200) && WriteNinjaDeps(f, {"discovered", "logged"}, {{0, 1}}));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "discovered", "third"));

			StringBuffer<> manifest(TCV("rule read\n  command = cat source > $out\nrule link\n  command = ln -sf target source\n"
				"build source: link\nbuild generated: read source\nbuild absolute: read "));
			for (u32 i = 0; i != source.count; ++i)
			{
				tchar c = source[i];
				if (c == ' ' || c == '$' || c == ':') manifest.Append('$');
				manifest.Append(c);
			}
			manifest.Append(TCV("\nbuild all: phony generated absolute\n"));
			CHECK_TRUE(f.Write("build.ninja", manifest) && f.Run("-stop-on-error"));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV(".ninja_deps")).data));
			CHECK_TRUE(setTime("generated", 200) && setTime("absolute", 200) && setTime("source", 100));
			CHECK_TRUE(f.Run("-n -v"));
			CHECK_TRUE(!ToView(f.output).Contains(TCV("cat source > generated")) && ToView(f.output).Contains(TCV("cat source > absolute")));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, RemovedDiscoveredInput)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("header", TCV("present")));
			CHECK_TRUE(f.Write("render.sh", TCV("if test -f header; then cat header; else printf removed; fi > result\n")));
			CHECK_TRUE(f.Write("build.ninja", TCV("rule render\n  command = sh render.sh\nbuild result: render render.sh\nbuild all: phony result\n")));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "result", "present") && CheckNinjaNoop(f));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("header")).data));
			CHECK_TRUE(f.Run("-stop-on-error") && CheckNinjaContents(f, "result", "removed") && CheckNinjaNoop(f));
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, EpochFreshness)
	{
		return RunLocal(logger, testRootDir, [](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			CHECK_TRUE(f.Write("declared", TCV("input")) && f.Write("logged", TCV("input")));
			CHECK_TRUE(f.Write("build.ninja", TCV(
				"rule write\n  command = touch result side\n"
				"rule link\n  command = ln -s result linkout\n"
				"rule directory\n  command = mkdir -p dirout\n"
				"build result | side: write\nbuild dirout: directory | declared\nbuild linkout: link\nbuild all: phony result dirout linkout\n")));
			CHECK_TRUE(f.Run("-stop-on-error"));
			CHECK_TRUE(WriteNinjaDeps(f, {"dirout", "logged"}, {{0, 1}}));
			timespec epoch[2]{};
			for (const char* name : {"result", "side", "dirout", "declared", "logged", "linkout"})
				CHECK_TRUE(utimensat(AT_FDCWD, StringBuffer<>(f.dir).Append(name).data, epoch, AT_SYMLINK_NOFOLLOW) == 0);
			CHECK_TRUE(CheckNinjaNoop(f));
			StringBuffer<> declared(f.dir);
			declared.Append(TCV("declared"));
			CHECK_TRUE(f.Write("target", TCV("newer")) && DeleteFileW(declared.data));
			CHECK_TRUE(symlink("target", declared.data) == 0 && utimensat(AT_FDCWD, declared.data, epoch, AT_SYMLINK_NOFOLLOW) == 0);
			CHECK_TRUE(f.Run("-n -v") && ToView(f.output).Contains(TCV("mkdir -p dirout")));
			CHECK_TRUE(DeleteFileW(declared.data) && f.Write("declared", TCV("input")));
			CHECK_TRUE(utimensat(AT_FDCWD, declared.data, epoch, 0) == 0);
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("side")).data));
			CHECK_TRUE(DeleteFileW(StringBuffer<>(f.dir).Append(TCV("logged")).data));
			CHECK_TRUE(f.Run("-n -d explain"));
			CHECK_TRUE(ToView(f.output).Contains(TCV("UTD[missing-out]: result")) && ToView(f.output).Contains(TCV("UTD[missing-dep]: dirout")));
			return true;
		});
	}

	static bool TestNinjaImportedDeps(LoggerWithWriter& logger, const StringBufferBase& testRootDir, u32 scenario)
	{
		return RunLocal(logger, testRootDir, [=](LoggerWithWriter& logger, SessionServer& session, const tchar* workingDir, const RunProcessFunction&, uintptr_t)
		{
			NinjaFixture f{logger, session, ToView(workingDir), {}};
			const char* manifest =
				"rule first\n  command = printf first > first\nrule second\n  command = printf second > second\n"
				"rule consume\n  command = cat first second > left && cp left right\n"
				"build first: first\nbuild second: second\nbuild left | right: consume\nbuild all: phony left\n";
			Vector<TString> paths = {"left", "right", "first", "second"};
			Vector<Vector<u32>> records = {{0, 2}, {1, 3}};
			if (scenario == 1) records = {{0, 2, 2, 0, 1, 3}}; // duplicates and own outputs
			if (scenario == 2)
			{
				paths[0] = TString(f.dir.data) + "./left";
				paths[2] = "./first";
				paths[3] = TString(f.dir.data) + "second";
			}
			if (scenario == 3) records = {{0, 2}, {2, 0}}; // selected discovered cycle
			if (scenario == 4)
			{
				manifest = "rule write\n  command = printf independent > result\nbuild first: write\nbuild second: write\nbuild result: write\nbuild all: phony result\n";
				records = {{2, 3}, {3, 2}}; // cycle outside the requested target
			}
			if (scenario == 5 || scenario == 6)
			{
				manifest = scenario == 5 ?
					"target = first\nrule first\n  command = printf first > first\nrule second\n  command = printf second > second\nrule consume\n  command = cat first second > left && cp left right\nbuild $target: first\nbuild second: second\nbuild left | right: consume\nbuild all: phony left\n" :
					"rule first\n  command = printf first > 'first$$keep'\nrule second\n  command = printf second > second\nrule consume\n  command = cat 'first$$keep' second > left && cp left right\nbuild first$$keep: first\nbuild second: second\nbuild left | right: consume\nbuild all: phony left\n";
				if (scenario == 6) paths[2] = "first$keep";
			}
			CHECK_TRUE(f.Write("build.ninja", ToView(manifest)) && WriteNinjaDeps(f, paths, records));
			CHECK_TRUE(f.Run("-n -no-up-to-date -v", scenario != 3));
			if (scenario == 3) CHECK_TRUE(ToView(f.output).Contains(TCV("Dependency cycle")));
			else if (scenario == 4) CHECK_TRUE(ToView(f.output).Contains(TCV("printf independent")));
			else
			{
				CHECK_TRUEF(ToView(f.output).Contains(TCV("printf first")) && ToView(f.output).Contains(TCV("printf second")), TC("Missing discovered producer: %s"), f.output.c_str());
				CHECK_TRUE(f.Run("-stop-on-error -no-up-to-date"));
				CHECK_TRUE(CheckNinjaContents(f, "left", "firstsecond") && CheckNinjaContents(f, "right", "firstsecond"));
			}
			return true;
		});
	}

	UBA_TEST(NinjaBehavior, GeneratedMultiOutput) { return TestNinjaImportedDeps(logger, testRootDir, 0); }
	UBA_TEST(NinjaBehavior, GeneratedDuplicateSelf) { return TestNinjaImportedDeps(logger, testRootDir, 1); }
	UBA_TEST(NinjaBehavior, GeneratedAliases) { return TestNinjaImportedDeps(logger, testRootDir, 2); }
	UBA_TEST(NinjaBehavior, GeneratedCycle) { return TestNinjaImportedDeps(logger, testRootDir, 3); }
	UBA_TEST(NinjaBehavior, GeneratedUnselectedCycle) { return TestNinjaImportedDeps(logger, testRootDir, 4); }
	UBA_TEST(NinjaBehavior, GeneratedVariables) { return TestNinjaImportedDeps(logger, testRootDir, 5); }
	UBA_TEST(NinjaBehavior, GeneratedLiteralDollar) { return TestNinjaImportedDeps(logger, testRootDir, 6); }
}
#endif
