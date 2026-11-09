// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;
using Gauntlet;

namespace UE
{
	/// <summary>
	/// Runs an incremental cook and a game twice
	/// </summary>
	public class IncrementalCookByTheBook : CookByTheBookEditors
	{
		private const string ClientStartedKey = "The client is started";
		private static readonly TimeSpan ClientStartTimeout = TimeSpan.FromMinutes(2);
		private UnrealLogStreamParser ClientLogParser;
		private DateTime ClientStartDeadline;

		// The deferred client is launched once cooking completes, but an incremental cook exits
		// only ~1s later. Without this wait the session ends before the client has had time to
		// report that it started, which the first cook run avoids by gating RestartEditorRole.
		private bool IsWaitingForClientStartup =>
			CookRunIndex == CookRuns.Length - 1
			&& !Checker.HasValidated(ClientStartedKey)
			&& DateTime.Now < ClientStartDeadline;

		// A client that never reports startup would otherwise end the session through role-exit
		// accounting alone, leaving only the indirect "expected events have not occurred" summary.
		// Not restricted to the last cook run: the first run benefits from the same explicit report.
		private bool HasClientStartupTimedOut =>
			ClientStartDeadline != default
			&& !Checker.HasValidated(ClientStartedKey)
			&& DateTime.Now >= ClientStartDeadline;

		public IncrementalCookByTheBook(UnrealTestContext InContext) : base(InContext)
		{
			CookRuns = [
				new CookRunConfig { IsZenStoreUsed = true, IsIncrementalCook = true },
				new CookRunConfig { IsZenStoreUsed = true, IsIncrementalCook = true }
			];
			BaseEditorCommandLine += $" -userdir={Context.Options.ProjectPath.Directory.FullName} -CookIncrementalAllowAllClasses -CookIncrementallyModifiedDiagnostics";
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();

			SetClientRoles(Config);

			return Config;
		}

		public override void TickTest()
		{
			ReadClientLogStream();

			base.TickTest();

			// Evaluated after base.TickTest() so this tick's validations have already run against the
			// log lines read above - otherwise the boundary tick could time out a client that did report.
			if (CookRunIndex == 0 && Checker.HasValidated(ClientStartedKey))
			{
				RestartEditorRole();
			}
			else if (HasClientStartupTimedOut)
			{
				ClientStartDeadline = default; // report once, even if another tick follows
				ReportError($"The client did not report that it started within {ClientStartTimeout.TotalSeconds} seconds of launch. See the client log in the test artifacts.");
				CompleteTest(TestResult.Failed);
			}
		}

		public override bool IsTestRunning() => IsWaitingForClientStartup || base.IsTestRunning();

		protected override void InitTest()
		{
			base.InitTest();

			ClientLogParser = new UnrealLogStreamParser();
			ClientStartDeadline = default;
			Checker.AddValidation(ClientStartedKey, IsClientStarted);

			if (CookRunIndex == 0)
			{
				Checker.AddValidation("Full cook is detected", IsFullCook);
				Checker.AddValidation("Cooked Packages number is greater than 0", AreCookedPackages);
			}
			else
			{
				Checker.AddValidation("Incremental cook is detected", IsIncrementalCook);
				Checker.AddValidation("Cooked Packages number is equal to 0 and Incrementally Skipped Packages number is greater than 0", NoCookedPackages);
			}
		}

		protected override UnrealProcessResult GetExitCodeAndReason(StopReason InReason, UnrealLog InLog, UnrealRoleArtifacts InArtifacts,
			out string ExitReason, out int ExitCode)
		{
			if (InArtifacts.SessionRole.RoleType == UnrealTargetRole.Client)
			{
				InLog.EngineInitializedPattern = "Starting Game";
			}

			return base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);
		}

		protected override bool IsCookingComplete()
		{
			bool IsCookingComplete = base.IsCookingComplete();

			if (IsCookingComplete)
			{
				if (CookHelpers.TryLaunchDeferredRole(UnrealApp.SessionInstance, UnrealTargetRole.Client))
				{
					ClientStartDeadline = DateTime.Now + ClientStartTimeout;
				}
				else
				{
					ReportError($"Couldn't launch the deferred role {UnrealTargetRole.Client}");
					CompleteTest(TestResult.Failed);
				}
			}

			return IsCookingComplete;
		}

		private static void SetClientRoles(UnrealTestConfiguration Config)
		{
			UnrealTestRole[] ClientRoles = Config.RequireRoles(UnrealTargetRole.Client, 2).ToArray();

			foreach (UnrealTestRole ClientRole in ClientRoles)
			{
				ClientRole.DeferredLaunch = true;
				ClientRole.CommandLine += @" -log -ExecCmds=""Automation SoftQuit""";
			}
		}

		private void ReadClientLogStream()
		{
			// The client is launched with "Automation SoftQuit" and so exits shortly after starting.
			// GetRunningInstance skips exited instances, so fall back to the last client we launched
			// to keep reading its buffer, otherwise a client that quits between ticks is never parsed.
			IAppInstance ClientApp = CookHelpers.GetRunningInstance(UnrealApp, UnrealTargetRole.Client)
				?? UnrealApp.SessionInstance?.RunningRoles
					.LastOrDefault(R => R.Role.RoleType == UnrealTargetRole.Client && !R.AppInstance.WasKilled)
					?.AppInstance;

			if (ClientApp is null)
			{
				return;
			}

			ClientLogParser.ReadStream(ClientApp.GetLogBufferReader());
		}

		private bool IsClientStarted() => ClientLogParser.GetLogLinesContaining("Starting Game").Any();
		private bool AreCookedPackages() => GetPackageStatistics() is { Cooked: > 0 };
		private bool NoCookedPackages() => GetPackageStatistics() is { Cooked: 0, Skipped: > 0 }; // nothing cooked, some packages skipped
		// "INCREMENTAL COOK DEPENDENCIES: Enabled" is logged by every -cookincremental run, so match the line that confirms the previous results were kept
		private bool IsIncrementalCook() => EditorLogParser.GetLogLinesContaining("INCREMENTAL COOK: Global settings are still valid").Any();
		private bool IsFullCook() => EditorLogParser.GetLogLinesContaining("FULL COOK: -cookincremental was specified").Any();
	}
}
 