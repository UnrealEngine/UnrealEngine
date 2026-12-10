// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;
using System;
using System.Collections.Generic;
using System.Linq;
using UnrealBuildTool;

namespace UE
{
	/// <summary>
	/// Verifies the cook-on-the-fly package-existence contract (UE-309330) by running the
	/// 'System.Engine.Loading.CookOnTheFly.PackageExistence' client automation test inside a live
	/// cook-on-the-fly session: FPackageName::DoesPackageExist must answer true for on-disk,
	/// already-cooked and generated packages the session can provide, and false for unknown names.
	///
	/// Runs a cook-on-the-fly server (editor role) plus a deferred client from the loose workspace
	/// binaries; the client executes the automation test and quits. Example:
	///
	///   RunUAT RunUnreal -project=Lyra -platform=Win64 -configuration=Development
	///       -build=cotf -test=UE.CookOnTheFlyPackageExistence -log -NoP4
	///
	/// Run against FortniteGame to additionally cover the generated (Verse) package case.
	/// </summary>
	public class CookOnTheFlyPackageExistence : UnrealTestNode<UnrealTestConfiguration>
	{
		/// <summary>Automation test executed inside the COTF client.</summary>
		const string AutomationTestName = "System.Engine.Loading.CookOnTheFly.PackageExistence";

		/// <summary>Per-test result line from LogAutomationController; proves our test actually ran.</summary>
		const string TestCompletedString = "Test Completed. Result={";

		/// <summary>Logged by the automation commandline when the pass finishes with no failures.</summary>
		const string PassCompleteString = "**** TEST COMPLETE. EXIT CODE: 0 ****";

		/// <summary>Client log fragments that indicate a failed automation run.</summary>
		static readonly string[] FailureStrings =
		{
			"Result={Fail",
			"**** TEST COMPLETE. EXIT CODE: -1 ****"
		};

		const int TimeoutMinutes = 15;

		DateTime StartTime = DateTime.Now;
		bool ServerStarted = false;
		bool ClientStarted = false;
		UnrealLogStreamParser EditorLogParser = null;
		UnrealLogStreamParser ClientLogParser = null;

		public CookOnTheFlyPackageExistence(Gauntlet.UnrealTestContext InContext)
			: base(InContext)
		{
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();

			UnrealTestRole EditorRole = Config.RequireRole(UnrealTargetRole.Editor);
			EditorRole.CommandLine += " -run=cook -cookonthefly -zenstore -log";

			UnrealTestRole ClientRole = Config.RequireRole(UnrealTargetRole.Client);
			string HostIP = UnrealHelpers.GetHostIpAddress();
			if (HostIP == null)
			{
				throw new AutomationTool.AutomationException("Could not find local IP address");
			}

			ClientRole.DeferredLaunch = true;
			ClientRole.CommandLine += string.Format(
				" -cookonthefly -filehostip=\"{0}\" -CookOnTheFlyServerWaitTime=120 -log -LogCmds=\"LogCookOnTheFly Verbose\"" +
				" -ExecCmds=\"Automation RunTests {1}; Quit\" -unattended -nullrhi",
				HostIP, AutomationTestName);

			return Config;
		}

		public override void TickTest()
		{
			base.TickTest();

			if ((DateTime.Now - StartTime).TotalMinutes > TimeoutMinutes)
			{
				ReportError("Test did not complete within {0} minutes. Ending test", TimeoutMinutes);
				MarkTestComplete();
				SetUnrealTestResult(TestResult.TimedOut);
				return;
			}

			if (EditorLogParser == null)
			{
				if (TestInstance.EditorApp == null)
				{
					return;
				}
				EditorLogParser = new UnrealLogStreamParser(TestInstance.EditorApp.GetLogBufferReader());
			}

			EditorLogParser.ReadStream();

			if (!ServerStarted)
			{
				if (EditorLogParser.GetLogLinesContaining(UnrealSession.CookServerReadyString).Any())
				{
					ReportInfo("Cook server is ready");
					ServerStarted = true;
				}
				else if (TestInstance.EditorApp.HasExited)
				{
					ReportError("Cook server exited before becoming ready");
					MarkTestComplete();
					SetUnrealTestResult(TestResult.Failed);
					return;
				}
				return;
			}

			// -build=cotf launches the deferred client automatically once the cook server is ready;
			// when run against a staged build, launch it ourselves.
			if (!ClientStarted)
			{
				if (TestInstance.ClientApps.Any(App => App != null))
				{
					ClientStarted = true;
				}
				else if (TestInstance.DeferredRoles.Any(R => R.Role.RoleType.IsClient()))
				{
					if (!CookHelpers.TryLaunchDeferredRole(TestInstance, UnrealTargetRole.Client))
					{
						ReportError("Failed to launch the deferred client role");
						MarkTestComplete();
						SetUnrealTestResult(TestResult.Failed);
					}
					return;
				}
				else
				{
					return;
				}
			}

			IAppInstance ClientApp = TestInstance.ClientApps.FirstOrDefault(App => App != null);
			if (ClientLogParser == null)
			{
				if (ClientApp == null)
				{
					return;
				}
				ClientLogParser = new UnrealLogStreamParser(ClientApp.GetLogBufferReader());
			}

			ClientLogParser.ReadStream();

			IEnumerable<string> FailureLines = FailureStrings
				.SelectMany(Fail => ClientLogParser.GetLogLinesContaining(Fail))
				.Distinct();

			if (FailureLines.Any())
			{
				foreach (string Line in FailureLines.Take(10))
				{
					ReportError("Automation failure: {0}", Line.Trim());
				}
				MarkTestComplete();
				SetUnrealTestResult(TestResult.Failed);
				return;
			}

			// Pass requires the automation pass to finish cleanly AND our test to have actually run -
			// a filter matching zero tests would otherwise pass vacuously.
			bool TestRan = ClientLogParser.GetLogLinesContaining(TestCompletedString)
				.Any(Line => Line.Contains("PackageExistence", StringComparison.OrdinalIgnoreCase));
			bool PassComplete = ClientLogParser.GetLogLinesContaining(PassCompleteString).Any();

			if (PassComplete)
			{
				if (TestRan)
				{
					ReportInfo("Package-existence automation test passed inside the cook-on-the-fly client");
					MarkTestComplete();
					SetUnrealTestResult(TestResult.Passed);
				}
				else
				{
					ReportError("Automation pass completed but the '{0}' test never ran - check the test filter", AutomationTestName);
					MarkTestComplete();
					SetUnrealTestResult(TestResult.Failed);
				}
				return;
			}

			if (ClientApp != null && ClientApp.HasExited)
			{
				ReportError("Client exited before the automation pass completed");
				MarkTestComplete();
				SetUnrealTestResult(TestResult.Failed);
			}
		}

		// The cook server is an editor commandlet and never logs the standard engine-init line
		protected override string GetEngineInitializedPattern(UnrealSessionRole InRole)
		{
			return InRole.RoleType == UnrealTargetRole.Editor ? UnrealSession.CookServerReadyString : base.GetEngineInitializedPattern(InRole);
		}

		protected override UnrealProcessResult GetExitCodeAndReason(StopReason InReason, UnrealLog InLog, UnrealRoleArtifacts InArtifacts, out string ExitReason, out int ExitCode)
		{
			// The client quits itself (or is stopped) after the automation pass succeeded
			if (InArtifacts.SessionRole.RoleType.IsClient() && GetTestResult() == TestResult.Passed)
			{
				ExitReason = "Client completed the automation pass";
				ExitCode = 0;
				return UnrealProcessResult.ExitOk;
			}

			return base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);
		}
	}
}
