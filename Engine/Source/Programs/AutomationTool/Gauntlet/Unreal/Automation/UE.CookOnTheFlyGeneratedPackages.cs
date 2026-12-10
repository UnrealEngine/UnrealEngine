// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using UnrealBuildTool;

namespace UE
{
	/// <summary>
	/// Verifies that a cook-on-the-fly session can provide cook-time-generated packages -
	/// specifically compiled Verse packages (e.g. VNI packages '/Plugin/_Verse/VNI/Module') that
	/// exist only in memory in the cook server and are absent from the asset registry.
	///
	/// Runs a cook-on-the-fly server (editor role) plus a deferred client from the loose workspace
	/// binaries, and passes when the client loads its VNI packages through the on-demand path with
	/// no failed cook requests. Must be run against a project containing Verse content, e.g.:
	///
	///   RunUAT RunUnreal -project=FortniteGame -platform=Win64 -configuration=Development
	///       -build=cotf -test=UE.CookOnTheFlyGeneratedPackages -log -NoP4
	///
	/// The test fails rather than passing vacuously if the cook server registers no Verse packages.
	/// </summary>
	public class CookOnTheFlyGeneratedPackages : UnrealTestNode<UnrealTestConfiguration>
	{
		/// <summary>
		/// Cook server log line reporting how many in-memory Verse packages it registered for COTF requests.
		/// This is the subject of the test - whether generated packages are resolvable - so it is a better
		/// signal than watching for a compile, which only happens when the packages are not already built.
		/// </summary>
		const string VersePackagesRegisteredString = "in-memory Verse packages for cook-on-the-fly requests";

		/// <summary>Client log line for a VNI package load attempt (LogSolaris, Log verbosity).</summary>
		const string VniLoadString = "Loading VNI package";

		/// <summary>Client log fragments that indicate the on-demand path failed to provide a VNI package.</summary>
		static readonly string[] VniFailureStrings =
		{
			"was not found",          // "VNI package `<name>` was not found."
			"failed to load",         // "VNI package `<name>` failed to load."
			"Failed to cook package"  // client-side report of a rejected cook request
		};

		/// <summary>
		/// Budget for the part of the test this node actually drives: the client boot and its VNI loads.
		/// The clock starts when the cook server reports ready, because the wait for that is a cook of the
		/// whole startup set - over 20 minutes on a cold oplog - and is governed by -CookServerReadyTimeout.
		/// </summary>
		const int TimeoutMinutes = 15;

		DateTime StartTime = DateTime.MinValue;
		bool ServerStarted = false;
		bool ClientStarted = false;
		bool VersePackagesRegisteredSeen = false;
		UnrealLogStreamParser EditorLogParser = null;
		UnrealLogStreamParser ClientLogParser = null;

		public CookOnTheFlyGeneratedPackages(Gauntlet.UnrealTestContext InContext)
			: base(InContext)
		{
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();

			// -build=cotf already runs the cook server as an implicit support role. Declaring one here as
			// well boots a second editor, which on Fortnite doubles the memory footprint and roughly
			// triples time-to-ready. Only stand one up when the session has not provided it.
			if (!Context.BuildInfo.IsCookOnTheFly)
			{
				UnrealTestRole EditorRole = Config.RequireRole(UnrealTargetRole.Editor);
				EditorRole.CommandLine += " -run=cook -cookonthefly -zenstore -log";
			}

			UnrealTestRole ClientRole = Config.RequireRole(UnrealTargetRole.Client);
			ClientRole.DeferredLaunch = true;
			ClientRole.CommandLine += " -CookOnTheFlyServerWaitTime=120 -log -LogCmds=\"LogCookOnTheFly Verbose, LogSolaris Log\"";

			// Under -build=cotf the session points the client at the cook server on the port it allocated.
			// Supplying our own -filehostip here would override that with a portless address, sending the
			// client to the default port and leaving it unable to connect.
			if (!Context.BuildInfo.IsCookOnTheFly)
			{
				string HostIP = UnrealHelpers.GetHostIpAddress();
				if (HostIP == null)
				{
					throw new AutomationTool.AutomationException("Could not find local IP address");
				}

				ClientRole.CommandLine += string.Format(" -cookonthefly -filehostip=\"{0}\"", HostIP);
			}

			return Config;
		}

		public override void TickTest()
		{
			base.TickTest();

			if (StartTime != DateTime.MinValue && (DateTime.Now - StartTime).TotalMinutes > TimeoutMinutes)
			{
				ReportError("Test did not complete within {0} minutes of the cook server becoming ready. Ending test", TimeoutMinutes);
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

			// The cook server logs its readiness before it registers the in-memory Verse packages, so this
			// is checked as its own milestone rather than at the moment the ready line appears.
			if (!VersePackagesRegisteredSeen)
			{
				string RegisteredLine = EditorLogParser.GetLogLinesContaining(VersePackagesRegisteredString).FirstOrDefault();
				if (RegisteredLine != null)
				{
					VersePackagesRegisteredSeen = true;

					Match Count = Regex.Match(RegisteredLine, @"Registered (\d+) in-memory Verse packages");
					if (!Count.Success || int.Parse(Count.Groups[1].Value) == 0)
					{
						ReportError("Cook server registered no in-memory Verse packages - this project has no Verse " +
							"content. Run this test against a Verse-containing project such as FortniteGame.");
						MarkTestComplete();
						SetUnrealTestResult(TestResult.Failed);
						return;
					}

					ReportInfo("Cook server registered in-memory Verse packages: {0}", RegisteredLine.Trim());
				}
			}

			if (!ServerStarted)
			{
				if (EditorLogParser.GetLogLinesContaining(UnrealSession.CookServerReadyString).Any())
				{
					ReportInfo("Cook server is ready");
					ServerStarted = true;
					StartTime = DateTime.Now;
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

			if (ClientLogParser == null)
			{
				IAppInstance ClientApp = TestInstance.ClientApps.FirstOrDefault(App => App != null);
				if (ClientApp == null)
				{
					return;
				}
				ClientLogParser = new UnrealLogStreamParser(ClientApp.GetLogBufferReader());
			}

			ClientLogParser.ReadStream();

			// Any VNI failure line is a hard fail: the on-demand path could not provide a generated package
			IEnumerable<string> FailureLines = VniFailureStrings
				.SelectMany(Fail => ClientLogParser.GetLogLinesContaining(Fail))
				.Where(Line => Line.Contains("_Verse", StringComparison.OrdinalIgnoreCase))
				.Distinct();

			if (FailureLines.Any())
			{
				foreach (string Line in FailureLines.Take(10))
				{
					ReportError("Generated package failure: {0}", Line.Trim());
				}
				MarkTestComplete();
				SetUnrealTestResult(TestResult.Failed);
				return;
			}

			// Pass once at least one VNI package loaded through the on-demand path and the client
			// has received cooked packages (proving the COTF pipeline is live end to end).
			bool VniLoaded = ClientLogParser.GetLogLinesContaining(VniLoadString).Any();
			bool PackagesReceived = ClientLogParser.GetLogLinesContaining("Received 'PackagesCooked' message").Any();

			if (VniLoaded && PackagesReceived && VersePackagesRegisteredSeen)
			{
				ReportInfo("Client loaded VNI packages via cook-on-the-fly with no failures");
				MarkTestComplete();
				SetUnrealTestResult(TestResult.Passed);
			}
		}

		// The cook server is an editor commandlet and never logs the standard engine-init line
		protected override string GetEngineInitializedPattern(UnrealSessionRole InRole)
		{
			return InRole.RoleType == UnrealTargetRole.Editor ? UnrealSession.CookServerReadyString : base.GetEngineInitializedPattern(InRole);
		}

		protected override UnrealProcessResult GetExitCodeAndReason(StopReason InReason, UnrealLog InLog, UnrealRoleArtifacts InArtifacts, out string ExitReason, out int ExitCode)
		{
			// The client is expected to be killed at test end while still in its frontend
			if (InArtifacts.SessionRole.RoleType.IsClient()
				&& GetTestResult() == TestResult.Passed
				&& InArtifacts.AppInstance.WasKilled)
			{
				ExitReason = "Client was intentionally stopped after test success";
				ExitCode = 0;
				return UnrealProcessResult.ExitOk;
			}

			return base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);
		}
	}
}
