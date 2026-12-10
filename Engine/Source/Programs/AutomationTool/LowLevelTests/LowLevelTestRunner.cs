// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using AutomationTool;
using EpicGames.Core;
using Gauntlet;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool;

namespace LowLevelTests
{
	using Log = Gauntlet.Log;
	using LogLevel = Gauntlet.LogLevel;

	/// <summary>
	/// Typed options for one low level tests run: what the RunLowLevelTests command reads from its command line.
	/// </summary>
	public sealed class LowLevelTestRunOptions
	{
		/// <summary>
		/// The test app, a test project that extends the LowLevelTests module, e.g. FoundationTests (-testapp=).
		/// </summary>
		public required string TestApp { get; init; }

		/// <summary>
		/// The directory of the test executable and its resources (-build=).
		/// </summary>
		public required DirectoryReference Build { get; init; }

		/// <summary>
		/// The platform to run on (-platform=). Null runs on the host platform.
		/// </summary>
		public UnrealTargetPlatform? Platform { get; init; }

		/// <summary>
		/// The configuration of the build (-configuration=).
		/// </summary>
		public UnrealTargetConfiguration Configuration { get; init; } = UnrealTargetConfiguration.Development;

		/// <summary>
		/// The key the test data is submitted to Horde under (-HordeTestDataKey=). Null or empty: none.
		/// </summary>
		public string HordeTestDataKey { get; init; }

		/// <summary>
		/// The Catch2 reporter, e.g. console or xml (-reporttype=). Null: the test app's default, and no report is read.
		/// </summary>
		public string ReportType { get; init; }

		/// <summary>
		/// The Catch2 tag filter, e.g. ~[Slow]~[Perf]~[.] (-tags=). Null: every test.
		/// </summary>
		public string Tags { get; init; }

		/// <summary>
		/// Only these Catch2 test names (-testnames=, repeated). Empty: every test.
		/// </summary>
		public IReadOnlyList<string> TestNames { get; init; } = [];

		/// <summary>
		/// Timeout in minutes (-timeout=): the test app's per-test timeout, and how long the run may go without a test event.
		/// 0: none.
		/// </summary>
		public int Timeout { get; init; }

		/// <summary>
		/// Send the session to the low level tests telemetry (-LowLevelTestsTelemetry).
		/// </summary>
		public bool Telemetry { get; init; }

		/// <summary>
		/// Very verbose logging for the run (-VeryVerbose).
		/// </summary>
		public bool VeryVerbose { get; init; }

		/// <summary>
		/// Run as a build machine (-buildmachine): the IsBuildMachine environment variable is 1 for the run.
		/// </summary>
		public bool BuildMachine { get; init; }

		/// <summary>
		/// Seconds the test app sleeps before it runs (-Sleep=). 0: none.
		/// </summary>
		public int Sleep { get; init; }

		/// <summary>
		/// The test app waits for a debugger (-attachtodebugger).
		/// </summary>
		public bool AttachToDebugger { get; init; }

		/// <summary>
		/// Verify the device's online login before installing (-verifylogin).
		/// </summary>
		public bool VerifyLogin { get; init; }

		/// <summary>
		/// Android: do not use Play Protect (-no-play-protect).
		/// </summary>
		public bool NoPlayProtect { get; init; }

		/// <summary>
		/// Do not stage the build (-skipstage).
		/// </summary>
		public bool SkipStage { get; init; }

		/// <summary>
		/// Extra arguments passed straight to the test app (-extra-args=). Null: none.
		/// </summary>
		public string TestExtraArgs { get; init; }

		/// <summary>
		/// Where Gauntlet writes the logs (-LogDir=). Null: Gauntlet's log directory.
		/// </summary>
		public DirectoryReference LogDir { get; init; }

		/// <summary>
		/// A specific device to run on (-device=). Null: a local one. Without Platform, a device of the host platform.
		/// </summary>
		public string Device { get; init; }

		/// <summary>
		/// The device service to reserve devices from (-DeviceURL=). Null: none.
		/// </summary>
		public string DeviceURL { get; init; }

		/// <summary>
		/// Details recorded with the device reservation (-JobDetails=). Null: none.
		/// </summary>
		public string JobDetails { get; init; }

		/// <summary>
		/// Run under Docker (-containerized).
		/// </summary>
		public bool Containerized { get; init; }

		/// <summary>
		/// Collect code coverage and merge a report after a passing run (-codecoverage).
		/// </summary>
		public bool CodeCoverage { get; init; }

		/// <summary>
		/// The build was instrumented for method-only coverage (-codecoveragemethodonly).
		/// </summary>
		public bool CodeCoverageMethodOnly { get; init; }

		/// <summary>
		/// The coverage report type: html, lcov, both or none (-coveragereporttype=). Null: html.
		/// </summary>
		public string CoverageReportType { get; init; }

		/// <summary>
		/// Log the contents of the test report (-printreport).
		/// </summary>
		public bool PrintReport { get; init; }

		/// <summary>
		/// Keep the test app's output for the report (-captureoutput).
		/// </summary>
		public bool CaptureOutput { get; init; }

		/// <summary>
		/// Delete Gauntlet's temp directory after the run (-clean).
		/// </summary>
		public bool Clean { get; init; }

		/// <summary>
		/// Other Gauntlet switches with no option here, e.g. "SkipInstall" or "UseTestDataV1", without a leading dash.
		/// </summary>
		public IReadOnlyList<string> AdditionalArguments { get; init; } = [];

		/// <summary>
		/// The arguments the RunLowLevelTests command would get for these options, without leading dashes, in the form
		/// Gauntlet reads them. Gauntlet reads some of them from its global parameters, so a run needs them as well as the
		/// parsed options.
		/// </summary>
		public IReadOnlyList<string> ToArguments()
		{
			if (String.IsNullOrEmpty(TestApp))
			{
				throw new ArgumentException("TestApp is required.", nameof(TestApp));
			}
			if (Build == null)
			{
				throw new ArgumentException("Build is required.", nameof(Build));
			}

			List<string> Arguments = new List<string>();
			Arguments.Add("test=LowLevelTests");
			Arguments.Add($"testapp={TestApp}");
			if (Platform != null)
			{
				Arguments.Add($"platform={Platform.Value}");
			}
			else if (!String.IsNullOrEmpty(Device))
			{
				// The executor options ignore -device= without -platform=, so name the host platform the run defaults to.
				Arguments.Add($"platform={BuildHostPlatform.Current.Platform}");
			}
			Arguments.Add($"build={Build.FullName}");
			Arguments.Add($"configuration={Configuration}");
			AddValue(Arguments, "HordeTestDataKey", HordeTestDataKey);
			AddSwitch(Arguments, "VeryVerbose", VeryVerbose);
			AddValue(Arguments, "reporttype", ReportType);
			AddSwitch(Arguments, "LowLevelTestsTelemetry", Telemetry);
			AddValue(Arguments, "tags", Tags);
			foreach (string TestName in TestNames ?? [])
			{
				AddValue(Arguments, "testnames", TestName);
			}
			if (Timeout != 0)
			{
				Arguments.Add($"timeout={Timeout}");
			}
			AddSwitch(Arguments, "buildmachine", BuildMachine);
			if (Sleep != 0)
			{
				Arguments.Add($"Sleep={Sleep}");
			}
			AddSwitch(Arguments, "attachtodebugger", AttachToDebugger);
			AddSwitch(Arguments, "verifylogin", VerifyLogin);
			AddSwitch(Arguments, "no-play-protect", NoPlayProtect);
			AddSwitch(Arguments, "skipstage", SkipStage);
			AddValue(Arguments, "extra-args", TestExtraArgs);
			AddValue(Arguments, "LogDir", LogDir?.FullName);
			AddValue(Arguments, "device", Device);
			AddValue(Arguments, "DeviceURL", DeviceURL);
			AddValue(Arguments, "JobDetails", JobDetails);
			AddSwitch(Arguments, "containerized", Containerized);
			AddSwitch(Arguments, "codecoverage", CodeCoverage);
			AddSwitch(Arguments, "codecoveragemethodonly", CodeCoverageMethodOnly);
			AddValue(Arguments, "coveragereporttype", CoverageReportType);
			AddSwitch(Arguments, "printreport", PrintReport);
			AddSwitch(Arguments, "captureoutput", CaptureOutput);
			AddSwitch(Arguments, "clean", Clean);
			foreach (string Argument in AdditionalArguments ?? [])
			{
				Arguments.Add(Argument.TrimStart('-'));
			}
			return Arguments;
		}

		private static void AddValue(List<string> Arguments, string Name, string Value)
		{
			if (!String.IsNullOrEmpty(Value))
			{
				Arguments.Add($"{Name}={Value}");
			}
		}

		private static void AddSwitch(List<string> Arguments, string Name, bool bValue)
		{
			if (bValue)
			{
				Arguments.Add(Name);
			}
		}
	}

	/// <summary>
	/// The outcome of a low level tests run.
	/// </summary>
	/// <param name="ExitCode">Success, Error_TestFailure when tests failed, or Error_Arguments when the options were invalid.</param>
	public sealed record LowLevelTestRunResult(ExitCode ExitCode)
	{
		/// <summary>
		/// Whether every test passed.
		/// </summary>
		public bool Succeeded => ExitCode == ExitCode.Success;
	}

	/// <summary>
	/// Runs low level tests (Catch2 test apps) through Gauntlet: sets up the devices, runs the test node, submits the test
	/// data, writes the Horde step and job summaries, and merges code coverage. The RunLowLevelTests command and C# BuildGraph
	/// graphs both run tests through it.
	/// </summary>
	/// <remarks>
	/// Gauntlet keeps process-wide state (its global parameters, the device pool, the Horde summaries, which are written once
	/// per process), so run one low level tests run per process, as a BuildGraph node does.
	/// </remarks>
	public static class LowLevelTestRunner
	{
		/// <summary>
		/// The name runs report as the command that launched them, in "how to run locally".
		/// </summary>
		private const string CommandName = "RunLowLevelTests";

		private const string IsBuildMachineVariable = "IsBuildMachine";

		/// <summary>
		/// Runs low level tests in this process with typed options. Gauntlet's global parameters, log levels and the
		/// environment variables the run sets are put back afterwards.
		/// </summary>
		public static LowLevelTestRunResult Run(LowLevelTestRunOptions Options)
		{
			ArgumentNullException.ThrowIfNull(Options);
			IReadOnlyList<string> Arguments = Options.ToArguments();

			Params PreviousParams = Globals.Params;
			// Parsing a LogDir sets Gauntlet's log directory. Read it only then: reading it fixes its default.
			// LogDir or AdditionalArguments can set it, so look at the arguments themselves.
			bool bSetsLogDir = Arguments.Any(Argument => Argument.StartsWith("LogDir=", StringComparison.OrdinalIgnoreCase));
			string PreviousLogDir = bSetsLogDir ? Globals.LogDir : null;
			LogLevel PreviousGauntletLevel = Log.Level;
			LogEventType PreviousOutputLevel = EpicGames.Core.Log.OutputLevel;
			string PreviousIsBuildMachine = Environment.GetEnvironmentVariable(IsBuildMachineVariable);
			string PreviousProfileFile = Environment.GetEnvironmentVariable("LLVM_PROFILE_FILE");
			try
			{
				Log.Level = LogLevel.VeryVerbose;
				if (Options.VeryVerbose)
				{
					EpicGames.Core.Log.OutputLevel = LogEventType.VeryVerbose;
				}
				if (Options.BuildMachine)
				{
					Environment.SetEnvironmentVariable(IsBuildMachineVariable, "1");
				}

				LowLevelTestExecutorOptions ExecutorOptions = ParseExecutorOptions(Arguments);
				if (!ValidateExecutorOptions(ExecutorOptions))
				{
					return new LowLevelTestRunResult(ExitCode.Error_Arguments);
				}
				return Run(ExecutorOptions);
			}
			finally
			{
				Environment.SetEnvironmentVariable("LLVM_PROFILE_FILE", PreviousProfileFile);
				Environment.SetEnvironmentVariable(IsBuildMachineVariable, PreviousIsBuildMachine);
				EpicGames.Core.Log.OutputLevel = PreviousOutputLevel;
				Log.Level = PreviousGauntletLevel;
				Globals.Params = PreviousParams;
				if (PreviousLogDir != null)
				{
					Globals.LogDir = PreviousLogDir;
				}
			}
		}

		/// <summary>
		/// Makes the arguments Gauntlet's global parameters and parses the executor options from them.
		/// </summary>
		/// <param name="Arguments">The command's arguments, with or without leading dashes.</param>
		public static LowLevelTestExecutorOptions ParseExecutorOptions(IEnumerable<string> Arguments)
		{
			Globals.Params = new Params(Arguments);

			LowLevelTestExecutorOptions Options = new LowLevelTestExecutorOptions();
			AutoParam.ApplyParamsAndDefaults(Options, Globals.Params.AllArguments);
			return Options;
		}

		/// <summary>
		/// Checks the options a run needs and makes a relative build path relative to the root directory. Logs an error for
		/// what is missing.
		/// </summary>
		/// <returns>Whether the options can be run.</returns>
		public static bool ValidateExecutorOptions(LowLevelTestExecutorOptions Options)
		{
			if (Options.TestApp == string.Empty)
			{
				Log.Error("Error: -testapp flag is missing on the command line. Expected test project that extends LowLevelTests module.");
				return false;
			}

			if (string.IsNullOrEmpty(Options.Build))
			{
				Log.Error("No build path specified. Set -build= to test executable and resources directory.");
				return false;
			}

			if (!Path.IsPathRooted(Options.Build))
			{
				Options.Build = Path.Combine(Globals.UnrealRootDir, Options.Build);
			}
			return true;
		}

		/// <summary>
		/// Runs the tests of validated options, then writes the Horde step and job summaries.
		/// Gauntlet's global parameters must hold the arguments the options were parsed from (see ParseExecutorOptions).
		/// </summary>
		public static LowLevelTestRunResult Run(LowLevelTestExecutorOptions Options)
		{
			ExitCode Result = RunTests(Options);

			Gauntlet.Horde.GenerateStepSummary();
			Gauntlet.Horde.GenerateJobSummary();

			return new LowLevelTestRunResult(Result);
		}

		/// <summary>
		/// Runs the tests of validated options, and merges code coverage when asked and the tests passed.
		/// </summary>
		public static ExitCode RunTests(LowLevelTestExecutorOptions ContextOptions)
		{
			UnrealTargetPlatform TestPlatform = ContextOptions.Platform;

			LowLevelTestRoleContext RoleContext = new LowLevelTestRoleContext();
			RoleContext.Platform = TestPlatform;

			LowLevelTestsBuildSource BuildSource = new LowLevelTestsBuildSource(
				ContextOptions.TestApp,
				ContextOptions.Build,
				ContextOptions.Platform,
				ContextOptions.Configuration,
				ContextOptions.SkipStage);

			bool TestPassed;
			try
			{
				SetupDevices(TestPlatform, ContextOptions);

				LowLevelTestContext TestContext = new LowLevelTestContext(BuildSource, RoleContext, ContextOptions);

				ITestNode NewTest = Gauntlet.Utils.TestConstructor.ConstructTest<ITestNode, LowLevelTestContext>(ContextOptions.TestApp, TestContext, new string[] { "LowLevelTests" });

				if (!(NewTest is LowLevelTests))
				{
					throw new AutomationException("Expected ITestNode type of LowLevelTests");
				}

				TestPassed = ExecuteTest(ContextOptions, NewTest);
			}
			finally
			{
				// Also when setting up the test throws: a caller in the same process may carry on.
				DevicePool.Instance.Dispose();
			}

			if (ContextOptions.CodeCoverage && TestPassed)
			{
				string ExecutablePath = Path.Combine(ContextOptions.Build, ((LowLevelTestsBuild)BuildSource.DiscoveredBuild).ExecutablePath);

				CoverageMerger.BuildInput[] Builds = { new CoverageMerger.BuildInput(ExecutablePath, ContextOptions.Build) };
				CoverageMerger.MergeAndGenerateReport(Builds, Path.Combine(ContextOptions.Build, "CodeCoverage"), ContextOptions.CoverageReportType, ContextOptions.CodeCoverageMethodOnly, out _);
			}

			return TestPassed ? ExitCode.Success : ExitCode.Error_TestFailure;
		}

		private static bool ExecuteTest(LowLevelTestExecutorOptions Options, ITestNode LowLevelTestNode)
		{
			TestExecutor Executor = new TestExecutor(CommandName);

			try
			{
				bool Result = Executor.ExecuteTests(Options, new List<ITestNode>() { LowLevelTestNode });
				return Result;
			}
			catch (Exception ex)
			{
				Log.Info("");
				Log.Error("{0}.\r\n\r\n{1}", ex.Message, ex.StackTrace);

				return false;
			}
			finally
			{
				Executor.Dispose();

				if (!string.IsNullOrEmpty(Options.Device))
				{
					(LowLevelTestNode as LowLevelTests)
						.LowLevelTestsApp?
						.UnrealDeviceReservation?
						.ReleaseDevices();
				}

				DevicePool.Instance.Dispose();

				// The command's arguments, as BuildCommand.ParseParam read them: -clean or -clean=<value>.
				if (CommandUtils.ParseParam(Globals.Params.AllArguments, "clean"))
				{
					EpicGames.Core.Log.Logger.LogInformation("Deleting temp dir {Arg0}", Options.TempDir);
					DirectoryInfo TempDirInfo = new DirectoryInfo(Options.TempDir);
					if (TempDirInfo.Exists)
					{
						TempDirInfo.Delete(true);
					}
				}

				GC.Collect();
			}
		}

		private static void SetupDevices(UnrealTargetPlatform TestPlatform, LowLevelTestExecutorOptions Options)
		{
			AutomationTool.DeviceReservation.Reservation.ReservationDetails = Options.JobDetails;

			DevicePool.Instance.SetLocalOptions(Options.TempDir, Options.Parallel > 1, Options.DeviceURL);
			DevicePool.Instance.AddLocalDevices(1);
			DevicePool.Instance.AddVirtualDevices(2);

			if (!string.IsNullOrEmpty(Options.Device))
			{
				DevicePool.Instance.AddDevices(TestPlatform, Options.Device);
			}
		}
	}
}
