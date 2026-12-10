// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;
using UE;
using UnrealBuildTool;

namespace Gauntlet.Tests.Unreal.Automation
{
	/// <summary>
	/// The packaged smoke test's own rules (no session, no device): the timed run, the expected map, and how the run ends
	/// </summary>
	[TestClass]
	public sealed class PackagedSmokeTestRulesTests
	{
		[TestMethod]
		public void GetTimedExitSeconds_BootBudgetAndAliveWindow_ReturnsTheirSum()
		{
			Assert.AreEqual(90, PackagedSmokeTestRules.GetTimedExitSeconds(60, 30));
		}

		[TestMethod]
		public void GetBootDeadlineSeconds_BootBudgetAndGrace_ReturnsTheirSum()
		{
			Assert.AreEqual(120, PackagedSmokeTestRules.GetBootDeadlineSeconds(60, 60));
		}

		[TestMethod]
		public void IsSlowBoot_MapAfterTheBootBudget_IsSlow()
		{
			// Defaults: -seconds=90 (60 + 30), exit deadline 150; a map at 90 s puts the timed exit near 180 s
			Assert.IsTrue(PackagedSmokeTestRules.IsSlowBoot(90, 90, 150));
		}

		[TestMethod]
		public void IsSlowBoot_MapEarlyOrNeverSeen_IsNotSlow()
		{
			// The preflights load the map at 3 s; a run that never saw the map fails for that reason instead
			Assert.IsFalse(PackagedSmokeTestRules.IsSlowBoot(3, 90, 150));
			Assert.IsFalse(PackagedSmokeTestRules.IsSlowBoot(0, 90, 150));
		}

		[TestMethod]
		public void GetRequiredMaxDurationSeconds_LoggingClient_CoversTheTimerAndTheGrace()
		{
			// MaxDuration must outlast the timer (60 + 30) plus the grace 60
			Assert.AreEqual(150, PackagedSmokeTestRules.GetRequiredMaxDurationSeconds(false, 30, 60, 60));
		}

		[TestMethod]
		public void GetRequiredMaxDurationSeconds_NoLogClient_CoversTheAliveWindowOnly()
		{
			Assert.AreEqual(30, PackagedSmokeTestRules.GetRequiredMaxDurationSeconds(true, 30, 60, 60));
		}

		[TestMethod]
		public void CountTimerArguments_OneTimer_ReturnsOneAndNoClash()
		{
			Assert.AreEqual((1, false), PackagedSmokeTestRules.CountTimerArguments("Game -ExecCmds=GameVer -seconds=90 -log"));
		}

		[TestMethod]
		public void CountTimerArguments_TimerTwiceInAnyCase_ReturnsTwo()
		{
			Assert.AreEqual((2, false), PackagedSmokeTestRules.CountTimerArguments("Game -seconds=90 -SECONDS=10"));
		}

		[TestMethod]
		public void CountTimerArguments_OtherArgumentEndingInSeconds_ReportsAClash()
		{
			Assert.AreEqual((1, true), PackagedSmokeTestRules.CountTimerArguments("Game -seconds=90 -TimeoutSeconds=5"));
		}

		[TestMethod]
		public void HasNoEngineLog_ShippingOrTest_ReturnsTrue()
		{
			// Test drops logging like Shipping unless the target opts in, so a Test client gets the liveness-only path
			Assert.IsTrue(PackagedSmokeTestRules.HasNoEngineLog(UnrealTargetConfiguration.Shipping));
			Assert.IsTrue(PackagedSmokeTestRules.HasNoEngineLog(UnrealTargetConfiguration.Test));
		}

		[TestMethod]
		public void HasNoEngineLog_DevelopmentOrDebugGame_ReturnsFalse()
		{
			Assert.IsFalse(PackagedSmokeTestRules.HasNoEngineLog(UnrealTargetConfiguration.Development));
			Assert.IsFalse(PackagedSmokeTestRules.HasNoEngineLog(UnrealTargetConfiguration.DebugGame));
		}

		[TestMethod]
		public void ChooseExpectedMap_ExpectedMapSet_UsesItsShortName()
		{
			Assert.AreEqual(("Arena", "-ExpectedMap"), PackagedSmokeTestRules.ChooseExpectedMap("/Game/Maps/Arena.Arena", "Override", "Map"));
		}

		[TestMethod]
		public void ChooseExpectedMap_NoExpectedMap_UsesTheLaunchMap()
		{
			Assert.AreEqual(("Override", "the client's launch map"), PackagedSmokeTestRules.ChooseExpectedMap("", "/Game/Override.Override", "Map"));
			Assert.AreEqual(("Lvl_FirstPerson", "the client's launch map"), PackagedSmokeTestRules.ChooseExpectedMap(null!, "", " \"Lvl_FirstPerson?game=/Script/Foo\" "));
		}

		[TestMethod]
		public void ChooseExpectedMap_NoMapNamed_ReturnsNull()
		{
			// None of them names a map: the test then reads GameDefaultMap
			Assert.AreEqual(((string?)null, (string?)null), PackagedSmokeTestRules.ChooseExpectedMap("", "", "None"));
		}

		[TestMethod]
		public void EvaluateClientExit_ProcessExitCode_DecidesOverTheBaseExitCode()
		{
			// The process's own exit code wins over the base class's 0 for any requested exit
			Assert.IsTrue(PackagedSmokeTestRules.EvaluateClientExit(UnrealProcessResult.ExitOk, 0, false, 0).bClean);
			Assert.IsFalse(PackagedSmokeTestRules.EvaluateClientExit(UnrealProcessResult.ExitOk, 0, false, 3).bClean);
		}

		[TestMethod]
		public void EvaluateClientExit_ClientKilled_IsNotClean()
		{
			Assert.IsFalse(PackagedSmokeTestRules.EvaluateClientExit(UnrealProcessResult.ExitOk, 0, true, 0).bClean);
		}

		[TestMethod]
		public void EvaluateClientExit_NoProcessExitCode_IsCleanAndShownAsNotChecked()
		{
			// With no process exit code, it is "not checked", never 0
			PackagedSmokeTestRules.ClientExitVerdict NoProcessCode = PackagedSmokeTestRules.EvaluateClientExit(UnrealProcessResult.ExitOk, 0, false, null);
			Assert.IsTrue(NoProcessCode.bClean);
			StringAssert.StartsWith(NoProcessCode.ProcessExitCodeText, "not checked");
		}

		[TestMethod]
		public void ShouldRemovePackage_BeforeTheLastPass_ReturnsFalse()
		{
			Assert.IsFalse(PackagedSmokeTestRules.ShouldRemovePackage(0, 3, false));
		}

		[TestMethod]
		public void ShouldRemovePackage_LastPassOrReinstallPerPass_ReturnsTrue()
		{
			// The package is removed after the last pass, or after every pass that reinstalls
			Assert.IsTrue(PackagedSmokeTestRules.ShouldRemovePackage(2, 3, false));
			Assert.IsTrue(PackagedSmokeTestRules.ShouldRemovePackage(0, 3, true));
		}

		[TestMethod]
		public void GetResultAfterPackageFailure_PassedOrInterrupted_ReturnsFailed()
		{
			// A package failure outranks an interrupt
			Assert.AreEqual(TestResult.Failed, PackagedSmokeTestRules.GetResultAfterPackageFailure(TestResult.Passed));
			Assert.AreEqual(TestResult.Failed, PackagedSmokeTestRules.GetResultAfterPackageFailure(TestResult.OperationalException));
		}

		[TestMethod]
		public void GetResultAfterPackageFailure_TimedOut_KeepsTimedOut()
		{
			// ...but not an earlier failure or timeout
			Assert.AreEqual(TestResult.TimedOut, PackagedSmokeTestRules.GetResultAfterPackageFailure(TestResult.TimedOut));
		}

		[TestMethod]
		public void Redact_DeviceAndAgentDetails_AreMasked()
		{
			// Printed client log lines and device output are masked
			Assert.AreEqual("adb -s <ip> -DeviceTag=<redacted> LogInit: Computer: <redacted>", PackagedSmokeTestRules.Redact("adb -s 10.1.2.3:5555 -DeviceTag=Pixel7-Lab2 LogInit: Computer: BUILD-AGENT-42"));
		}
	}
}
