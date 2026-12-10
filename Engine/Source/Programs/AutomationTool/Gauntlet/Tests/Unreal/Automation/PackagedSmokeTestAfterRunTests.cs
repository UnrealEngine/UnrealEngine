// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;
using UE;

namespace Gauntlet.Tests.Unreal.Automation
{
	/// <summary>
	/// How the packaged smoke test ends (no session, no device): GameVer, and the checks after the run with a recording reporter that
	/// turns a passed result into an interrupt or failure the way Reporter does on a completed test
	/// </summary>
	[TestClass]
	public sealed class PackagedSmokeTestAfterRunTests
	{
		/// <summary>Records what the checks after the run reported, in order, and holds the test result</summary>
		private sealed class RecordingRun
		{
			public TestResult Result = TestResult.Passed;
			public readonly List<string> Events = new List<string>();

			public void Interrupt(string Message)
			{
				Events.Add("interrupt: " + Message);
				// Reporter.Interrupt on a completed test: only a passed result changes (Gauntlet.Utils.cs)
				Result = Result == TestResult.Passed ? TestResult.OperationalException : Result;
			}

			public void Failure(string Message)
			{
				Events.Add("failure: " + Message);
				Result = Result == TestResult.Passed ? TestResult.Failed : Result;
			}

			public void Run(bool bClientExitVerified, Action CheckGameVersion, params PackagedSmokeTestRules.PackageCheck[] PackageChecks)
			{
				PackagedSmokeTestRules.RunAfterRunChecks(false, bClientExitVerified, () => Result, Interrupt, CheckGameVersion, PackageChecks);
			}

			/// <summary>As Run, and records when the package checks begin</summary>
			public void RunRecordingBegin(bool bClientExitVerified, Action CheckGameVersion, params PackagedSmokeTestRules.PackageCheck[] PackageChecks)
			{
				PackagedSmokeTestRules.RunAfterRunChecks(false, bClientExitVerified, () => Result, Interrupt, CheckGameVersion, PackageChecks,
					() => Events.Add("begin package checks"));
			}

			/// <summary>A package check that returns Found and reports it the way the test does: messages, then the result</summary>
			public PackagedSmokeTestRules.PackageCheck Check(string Name, Func<PackageCheckResult> Found)
			{
				return new PackagedSmokeTestRules.PackageCheck(Name, Found, Checked =>
				{
					Events.Add("reported: " + Name);
					Result = PackagedSmokeTestRules.GetResultAfterPackageCheck(Checked, Result);
				});
			}
		}

		private static PackageCheckResult Found(Action<PackageCheckResult> Add)
		{
			PackageCheckResult Result = new PackageCheckResult();
			Add(Result);
			return Result;
		}

		[TestMethod]
		public void GetReportedConfiguration_SingleLineGameVer_ReturnsTheConfiguration()
		{
			// GameVer joins its parts with ", " unless -m is passed
			Assert.AreEqual("Development", PackagedSmokeTestRules.GetReportedConfiguration(
				"[2026.12.04-10.00.00:000][  0]LogEngine: Display: GameVersion Branch: ++UE5+Main, Configuration: Development, Build: ++UE5+Main-CL-12345678, CommandLine: -seconds=90"));
		}

		[TestMethod]
		public void GetReportedConfiguration_MultiLineGameVer_ReturnsNull()
		{
			// The -m form puts each part on its own line, so no single line carries the branch and the configuration
			Assert.IsNull(PackagedSmokeTestRules.GetReportedConfiguration("LogEngine: Display: Configuration: Development"));
			Assert.IsNull(PackagedSmokeTestRules.GetReportedConfiguration("LogEngine: Display: GameVersion Branch: ++UE5+Main"));
		}

		[TestMethod]
		public void DescribeConfigurationProblem_ExpectedConfiguration_ReturnsNull()
		{
			Assert.IsNull(PackagedSmokeTestRules.DescribeConfigurationProblem("Development", "Development"));
		}

		[TestMethod]
		public void DescribeConfigurationProblem_OtherConfiguration_NamesBoth()
		{
			Assert.AreEqual("client reported Configuration: Shipping, expected Development", PackagedSmokeTestRules.DescribeConfigurationProblem("Shipping", "Development"));
		}

		[TestMethod]
		public void DescribeConfigurationProblem_NoGameVerLine_SaysTheLineIsMissing()
		{
			StringAssert.StartsWith(PackagedSmokeTestRules.DescribeConfigurationProblem(null!, "Development"), "no 'GameVersion Branch:");
		}

		[TestMethod]
		public void RunAfterRunChecks_WrongConfigurationThenPackageInterrupt_IsFailed()
		{
			// GameVer runs before the package check, so a package check that could not run cannot hide a wrong configuration
			RecordingRun WrongConfiguration = new RecordingRun();
			WrongConfiguration.Run(true, () => WrongConfiguration.Failure("GameVer"),
				WrongConfiguration.Check("Package output check", () => throw new PackageVerifierException("Package output check: the client has no staged Win64 build")));
			CollectionAssert.AreEqual(new[] { "failure: GameVer", "interrupt: Package output check: the client has no staged Win64 build" }, WrongConfiguration.Events);
			Assert.AreEqual(TestResult.Failed, WrongConfiguration.Result, "a wrong configuration outranks a package check that could not run");
		}

		[TestMethod]
		public void RunAfterRunChecks_RightConfigurationThenPackageInterrupt_IsInterrupted()
		{
			RecordingRun RightConfiguration = new RecordingRun();
			RightConfiguration.Run(true, () => RightConfiguration.Events.Add("GameVer ok"),
				RightConfiguration.Check("Package output check", () => throw new PackageVerifierException("Package output check: no findings")));
			Assert.AreEqual(TestResult.OperationalException, RightConfiguration.Result);
		}

		[TestMethod]
		public void RunAfterRunChecks_CheckThrowsAnyOtherException_InterruptsAndRunsTheNextCheck()
		{
			RecordingRun Run = new RecordingRun();
			Run.Run(true, () => { },
				Run.Check("Package output check", () => throw new InvalidOperationException("adb -s 10.1.2.3:5555 went away")),
				Run.Check("Package removal check", () => Found(Result => Result.AddInfo("Uninstalled"))));

			CollectionAssert.AreEqual(new[]
			{
				"interrupt: Package output check could not run: InvalidOperationException: adb -s <ip> went away",
				"reported: Package removal check",
			}, Run.Events);
			Assert.AreEqual(TestResult.OperationalException, Run.Result);
		}

		[TestMethod]
		public void RunAfterRunChecks_PackageWarning_KeepsThePassedResult()
		{
			RecordingRun Warned = new RecordingRun();
			Warned.Run(true, () => { }, Warned.Check("Package output check", () => Found(Result => Result.AddWarning("1 empty file"))));
			Assert.AreEqual(TestResult.Passed, Warned.Result);
		}

		[TestMethod]
		public void RunAfterRunChecks_PackageFailure_SetsFailedBeforeTheReport()
		{
			// RunAfterRunChecks returns before the report is built, with the package result already set
			RecordingRun Failed = new RecordingRun();
			Failed.Run(true, () => { }, Failed.Check("Package output check", () => Found(Result => Result.AddFailure("global.utoc is missing"))));
			Assert.AreEqual(TestResult.Failed, Failed.Result);
		}

		[TestMethod]
		public void GetResultAfterPackageCheck_FailureAfterAnInterrupt_ReturnsFailed()
		{
			// A package failure also outranks an earlier interrupt
			Assert.AreEqual(TestResult.Failed, PackagedSmokeTestRules.GetResultAfterPackageCheck(Found(Result => Result.AddFailure("missing")), TestResult.OperationalException));
		}

		[TestMethod]
		public void RunAfterRunChecks_ClientExitNotVerified_InterruptsAndSkipsGameVer()
		{
			// No client role result (saving the artifacts failed): the harness lost the result
			RecordingRun Lost = new RecordingRun();
			bool bGameVerRan = false;
			Lost.Run(false, () => bGameVerRan = true);
			CollectionAssert.AreEqual(new[] { "interrupt: Client exit could not be verified: no client role result was created (see the 'Failed to save artifacts' warning above)" }, Lost.Events);
			Assert.AreEqual(TestResult.OperationalException, Lost.Result);
			Assert.IsFalse(bGameVerRan, "no client role result means no client log to read");
		}

		[TestMethod]
		public void RunAfterRunChecks_NoLogClient_ReportsNothing()
		{
			// Shipping never verifies the exit (it has no log); its liveness verdict comes from GetExitCodeAndReason
			RecordingRun Shipping = new RecordingRun();
			PackagedSmokeTestRules.RunAfterRunChecks(true, false, () => Shipping.Result, Shipping.Interrupt, () => Shipping.Events.Add("GameVer"), Array.Empty<PackagedSmokeTestRules.PackageCheck>());
			Assert.AreEqual(0, Shipping.Events.Count);
			Assert.AreEqual(TestResult.Passed, Shipping.Result);
		}

		[TestMethod]
		public void RunAfterRunChecks_PackageChecks_BeginOnceAfterGameVer()
		{
			// The test starts its package check step here, so GameVer stays in the run's step
			RecordingRun Run = new RecordingRun();
			Run.RunRecordingBegin(true, () => Run.Events.Add("GameVer"),
				Run.Check("Package output check", () => Found(Result => Result.AddInfo("ok"))),
				Run.Check("Package removal check", () => Found(Result => Result.AddInfo("Uninstalled"))));
			CollectionAssert.AreEqual(new[] { "GameVer", "begin package checks", "reported: Package output check", "reported: Package removal check" }, Run.Events);
		}

		[TestMethod]
		public void RunAfterRunChecks_NoPackageChecks_DoesNotBeginThem()
		{
			// No verifier (the test never started): no package check step is opened
			RecordingRun Run = new RecordingRun();
			Run.RunRecordingBegin(true, () => Run.Events.Add("GameVer"));
			CollectionAssert.AreEqual(new[] { "GameVer" }, Run.Events);
		}

		[TestMethod]
		public void GetCompletedResult_StepInterrupted_ReturnsOperationalException()
		{
			// A clashing -seconds= from the job arguments is an InterruptStep: the run keeps going and ends as an interrupt
			Assert.AreEqual(TestResult.OperationalException, PackagedSmokeTestRules.GetCompletedResult(false, true));
		}

		[TestMethod]
		public void GetCompletedResult_StepFailedAndInterrupted_ReturnsFailed()
		{
			Assert.AreEqual(TestResult.Failed, PackagedSmokeTestRules.GetCompletedResult(true, true));
		}

		[TestMethod]
		public void GetCompletedResult_NoStepProblem_ReturnsPassed()
		{
			Assert.AreEqual(TestResult.Passed, PackagedSmokeTestRules.GetCompletedResult(false, false));
		}
	}
}
