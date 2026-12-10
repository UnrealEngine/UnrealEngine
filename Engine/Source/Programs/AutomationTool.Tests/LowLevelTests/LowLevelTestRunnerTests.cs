// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Gauntlet;
using LowLevelTests;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace AutomationTool.Tests.LowLevelTests
{
	[TestClass]
	public sealed class LowLevelTestRunnerTests
	{
		/// <summary>
		/// The arguments the RunLowLevelTests command gets from DevStreams.xml's "Incremental LowLevelTests Platforms - Win64"
		/// node on a build machine, as AutomationTool hands them to it: split, with one leading dash removed.
		/// </summary>
		private static readonly string[] DevStreamsWin64Arguments =
		[
			"test=LowLevelTests",
			"testapp=FoundationTests",
			"platform=Win64",
			"build=Engine/Binaries/Win64/FoundationTests",
			"configuration=Development",
			"HordeTestDataKey=Foundation Tests - Incremental",
			"VeryVerbose",
			"-reporttype=console",
			"LowLevelTestsTelemetry",
			"tags=~[Slow]~[Perf]~[.]",
			"timeout=5",
			"buildmachine",
		];

		private Params? SavedParams;

		[TestInitialize]
		public void SaveParams()
		{
			SavedParams = Globals.Params;
		}

		[TestCleanup]
		public void RestoreParams()
		{
			Globals.Params = SavedParams!;
		}

		private static LowLevelTestRunOptions FoundationTestsOptions(UnrealTargetPlatform Platform)
		{
			return new LowLevelTestRunOptions
			{
				TestApp = "FoundationTests",
				Build = DirectoryReference.Combine(new DirectoryReference(Globals.UnrealRootDir), "Engine", "Binaries", Platform.ToString(), "FoundationTests"),
				Platform = Platform,
				Configuration = UnrealTargetConfiguration.Development,
				HordeTestDataKey = "Foundation Tests - Incremental",
				VeryVerbose = true,
				ReportType = "console",
				Telemetry = true,
				Tags = "~[Slow]~[Perf]~[.]",
				Timeout = 5,
				BuildMachine = true,
			};
		}

		[TestMethod]
		public void FoundationTestsArgumentsMatchTheDevStreamsCommandLine()
		{
			LowLevelTestRunOptions Options = FoundationTestsOptions(UnrealTargetPlatform.Win64);

			string[] Expected =
			[
				"test=LowLevelTests",
				"testapp=FoundationTests",
				"platform=Win64",
				$"build={Options.Build.FullName}",
				"configuration=Development",
				"HordeTestDataKey=Foundation Tests - Incremental",
				"VeryVerbose",
				"reporttype=console",
				"LowLevelTestsTelemetry",
				"tags=~[Slow]~[Perf]~[.]",
				"timeout=5",
				"buildmachine",
			];
			CollectionAssert.AreEqual(Expected, Options.ToArguments().ToArray());
		}

		[TestMethod]
		public void TypedOptionsParseLikeTheCommandLine()
		{
			LowLevelTestExecutorOptions FromCommandLine = LowLevelTestRunner.ParseExecutorOptions(DevStreamsWin64Arguments);
			Assert.IsTrue(LowLevelTestRunner.ValidateExecutorOptions(FromCommandLine));
			string[] CommandLineGlobals = Globals.Params.AllArguments;

			LowLevelTestExecutorOptions FromTyped = LowLevelTestRunner.ParseExecutorOptions(FoundationTestsOptions(UnrealTargetPlatform.Win64).ToArguments());
			Assert.IsTrue(LowLevelTestRunner.ValidateExecutorOptions(FromTyped));
			string[] TypedGlobals = Globals.Params.AllArguments;

			Assert.AreEqual("FoundationTests", FromTyped.TestApp);
			Assert.AreEqual(FromCommandLine.TestApp, FromTyped.TestApp);
			Assert.AreEqual(Path.GetFullPath(FromCommandLine.Build), Path.GetFullPath(FromTyped.Build));
			Assert.AreEqual(UnrealTargetPlatform.Win64, FromTyped.Platform);
			Assert.AreEqual(FromCommandLine.Platform, FromTyped.Platform);
			Assert.AreEqual(FromCommandLine.Configuration, FromTyped.Configuration);
			Assert.AreEqual("Foundation Tests - Incremental", FromTyped.HordeTestDataKey);
			Assert.AreEqual(FromCommandLine.HordeTestDataKey, FromTyped.HordeTestDataKey);
			Assert.AreEqual("console", FromTyped.ReportType);
			Assert.AreEqual(FromCommandLine.ReportType, FromTyped.ReportType);
			Assert.AreEqual("~[Slow]~[Perf]~[.]", FromTyped.Tags);
			Assert.AreEqual(FromCommandLine.Tags, FromTyped.Tags);
			Assert.AreEqual(5, FromTyped.Timeout);
			Assert.AreEqual(FromCommandLine.Timeout, FromTyped.Timeout);
			Assert.AreEqual(FromCommandLine.Device, FromTyped.Device);
			Assert.AreEqual(FromCommandLine.TestExtraArgs, FromTyped.TestExtraArgs);
			Assert.AreEqual(FromCommandLine.SkipStage, FromTyped.SkipStage);
			Assert.AreEqual(FromCommandLine.Containerized, FromTyped.Containerized);
			Assert.AreEqual(FromCommandLine.CodeCoverage, FromTyped.CodeCoverage);
			Assert.AreEqual(FromCommandLine.CoverageReportType, FromTyped.CoverageReportType);
			Assert.AreEqual(FromCommandLine.LogReportContents, FromTyped.LogReportContents);
			Assert.AreEqual(FromCommandLine.CaptureOutput, FromTyped.CaptureOutput);
			CollectionAssert.AreEqual(FromCommandLine.TestNames, FromTyped.TestNames);

			// Gauntlet reads switches such as LowLevelTestsTelemetry from its global parameters: the same ones are there.
			// Only the build path differs in its spelling, relative against absolute.
			CollectionAssert.AreEquivalent(WithoutBuild(CommandLineGlobals), WithoutBuild(TypedGlobals));
			CollectionAssert.AreEquivalent(WithoutBuild(FromCommandLine.Params.AllArguments), WithoutBuild(FromTyped.Params.AllArguments));
		}

		[TestMethod]
		public void EveryOptionReachesTheExecutorOptions()
		{
			LowLevelTestRunOptions Options = new LowLevelTestRunOptions
			{
				TestApp = "CoreTests",
				Build = new DirectoryReference(Path.Combine(Path.GetTempPath(), "LowLevelTestsBuild")),
				Platform = UnrealTargetPlatform.Linux,
				Configuration = UnrealTargetConfiguration.Debug,
				TestNames = ["First", "Second, with comma"],
				Sleep = 3,
				AttachToDebugger = true,
				VerifyLogin = true,
				NoPlayProtect = true,
				SkipStage = true,
				TestExtraArgs = "-one -two",
				Device = "MyDevkit",
				DeviceURL = "https://devices",
				JobDetails = "details",
				Containerized = true,
				CodeCoverage = true,
				CodeCoverageMethodOnly = true,
				CoverageReportType = "lcov",
				PrintReport = true,
				CaptureOutput = true,
				Clean = true,
				AdditionalArguments = ["-SkipInstall"],
			};

			LowLevelTestExecutorOptions Parsed = LowLevelTestRunner.ParseExecutorOptions(Options.ToArguments());

			Assert.AreEqual("CoreTests", Parsed.TestApp);
			Assert.AreEqual(Options.Build.FullName, Parsed.Build);
			Assert.AreEqual(UnrealTargetPlatform.Linux, Parsed.Platform);
			Assert.AreEqual(UnrealTargetConfiguration.Debug, Parsed.Configuration);
			CollectionAssert.AreEqual(new[] { "First", "Second, with comma" }, Parsed.TestNames);
			Assert.AreEqual(3, Parsed.Sleep);
			Assert.IsTrue(Parsed.AttachToDebugger);
			Assert.IsTrue(Parsed.VerifyLogin);
			Assert.IsTrue(Parsed.NoPlayProtect);
			Assert.IsTrue(Parsed.SkipStage);
			Assert.AreEqual("-one -two", Parsed.TestExtraArgs);
			Assert.AreEqual("MyDevkit", Parsed.Device);
			Assert.AreEqual("https://devices", Parsed.DeviceURL);
			Assert.AreEqual("details", Parsed.JobDetails);
			Assert.IsTrue(Parsed.Containerized);
			Assert.IsTrue(Parsed.CodeCoverage);
			Assert.IsTrue(Parsed.CodeCoverageMethodOnly);
			Assert.AreEqual("lcov", Parsed.CoverageReportType);
			Assert.IsTrue(Parsed.LogReportContents);
			Assert.IsTrue(Parsed.CaptureOutput);
			Assert.IsTrue(Parsed.Params.ParseParam("clean"));
			Assert.IsTrue(Globals.Params.ParseParam("SkipInstall"));
			Assert.IsFalse(Globals.Params.ParseParam("LowLevelTestsTelemetry"));
		}

		[TestMethod]
		public void DeviceWithoutPlatformRunsOnThatDeviceOfTheHost()
		{
			LowLevelTestRunOptions Options = new LowLevelTestRunOptions
			{
				TestApp = "FoundationTests",
				Build = new DirectoryReference(Path.Combine(Path.GetTempPath(), "FoundationTests")),
				Device = "MyDevkit",
			};

			LowLevelTestExecutorOptions Parsed = LowLevelTestRunner.ParseExecutorOptions(Options.ToArguments());

			Assert.AreEqual("MyDevkit", Parsed.Device);
			Assert.AreEqual(BuildHostPlatform.Current.Platform, Parsed.Platform);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public void RunPutsGauntletStateBackWhenItThrows(bool bLogDirAsAdditionalArgument)
		{
			Params Before = Globals.Params;
			string LogDirBefore = Globals.LogDir;
			string? IsBuildMachineBefore = Environment.GetEnvironmentVariable("IsBuildMachine");
			global::Gauntlet.LogLevel LevelBefore = global::Gauntlet.Log.Level;
			DirectoryReference Missing = new DirectoryReference(Path.Combine(Path.GetTempPath(), "LowLevelTestsMissingBuild", Guid.NewGuid().ToString(), "Win64", "FoundationTests"));
			DirectoryReference RunLogDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "LowLevelTestsRunLogs"));

			// Fails before any device is set up: no build is there.
			Assert.Throws<Exception>(() => LowLevelTestRunner.Run(new LowLevelTestRunOptions
			{
				TestApp = "FoundationTests",
				Build = Missing,
				Platform = UnrealTargetPlatform.Win64,
				LogDir = bLogDirAsAdditionalArgument ? null! : RunLogDir,
				AdditionalArguments = bLogDirAsAdditionalArgument ? [$"-LogDir={RunLogDir.FullName}"] : [],
				BuildMachine = true,
			}));

			Assert.AreSame(Before, Globals.Params);
			Assert.AreEqual(LogDirBefore, Globals.LogDir);
			Assert.AreEqual(IsBuildMachineBefore, Environment.GetEnvironmentVariable("IsBuildMachine"));
			Assert.AreEqual(LevelBefore, global::Gauntlet.Log.Level);
		}

		[TestMethod]
		public void UnsetOptionsAreLeftOut()
		{
			LowLevelTestRunOptions Options = new LowLevelTestRunOptions
			{
				TestApp = "FoundationTests",
				Build = new DirectoryReference(Path.Combine(Path.GetTempPath(), "FoundationTests")),
			};

			CollectionAssert.AreEqual(
				new[] { "test=LowLevelTests", "testapp=FoundationTests", $"build={Options.Build.FullName}", "configuration=Development" },
				Options.ToArguments().ToArray());
		}

		[TestMethod]
		public void MissingTestAppOrBuildIsRejected()
		{
			Assert.ThrowsExactly<ArgumentException>(() => new LowLevelTestRunOptions { TestApp = "", Build = new DirectoryReference(Path.GetTempPath()) }.ToArguments());
			Assert.ThrowsExactly<ArgumentException>(() => new LowLevelTestRunOptions { TestApp = "FoundationTests", Build = null! }.ToArguments());
		}

		[TestMethod]
		public void CommandLineWithoutTestAppOrBuildFailsValidation()
		{
			Assert.IsFalse(LowLevelTestRunner.ValidateExecutorOptions(LowLevelTestRunner.ParseExecutorOptions(["build=Engine/Binaries/Win64/FoundationTests"])));
			Assert.IsFalse(LowLevelTestRunner.ValidateExecutorOptions(LowLevelTestRunner.ParseExecutorOptions(["testapp=FoundationTests"])));
		}

		private static List<string> WithoutBuild(IEnumerable<string> Arguments)
		{
			return Arguments.Where(Argument => !Argument.StartsWith("build=", StringComparison.OrdinalIgnoreCase)).ToList();
		}
	}
}
