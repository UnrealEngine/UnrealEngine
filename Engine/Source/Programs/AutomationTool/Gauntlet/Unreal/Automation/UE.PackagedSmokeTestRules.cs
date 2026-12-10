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
	/// The pure rules of <see cref="PackagedSmokeTest"/>: deadlines, the command-line timer check, the expected-map choice, the exit
	/// verdict, when to remove the package, the result after a package failure, and log masking. Plain values in and out, so unit tests
	/// drive them without a session.
	/// </summary>
	internal static class PackagedSmokeTestRules
	{
		/// IPv4 with an optional port, e.g. wireless adb serials. Also masks 4-part version numbers.
		private static readonly Regex IpAddressPattern = new Regex(@"\b\d{1,3}(?:\.\d{1,3}){3}(?::\d+)?\b");

		/// Device name Gauntlet adds to the client command line (Gauntlet.UnrealSession.cs)
		private static readonly Regex DeviceTagPattern = new Regex(@"-DeviceTag=\S+", RegexOptions.IgnoreCase);

		/// Agent machine and account name the client logs at startup (LogInit "Computer: " and "User: ")
		private static readonly Regex MachineUserPattern = new Regex(@"(LogInit: (?:Computer|User): ).*$");

		/// An argument other than -seconds= whose name ends in "seconds=" (for example -TimeoutSeconds=). The engine reads SECONDS= as a
		/// substring match, so it could take that value as the timer.
		private static readonly Regex OtherSecondsArgPattern = new Regex(@"[\w.]seconds=", RegexOptions.IgnoreCase);

		/// Every -seconds= on the command line; there must be exactly the one this test adds
		private static readonly Regex SecondsArgPattern = new Regex(@"(?<![\w.])-?seconds=", RegexOptions.IgnoreCase);

		/// Logged by GameVer in its single-line form; do not pass -m to GameVer
		internal const string GameVersionPattern = @"GameVersion Branch: .*?, Configuration: (?<configuration>\w+), Build: ";

		/// <summary>One package check after the run: what it checks, and how its result is reported</summary>
		internal sealed class PackageCheck
		{
			public readonly string Name;
			public readonly Func<PackageCheckResult> Check;
			public readonly Action<PackageCheckResult> Report;

			public PackageCheck(string InName, Func<PackageCheckResult> InCheck, Action<PackageCheckResult> InReport)
			{
				Name = InName;
				Check = InCheck;
				Report = InReport;
			}
		}

		/// <summary>
		/// The checks after the run, in order:
		/// 1. Non-Shipping: the clean-exit check runs only on a client role result, and none is created when saving the artifacts fails.
		///    A passed run without it is an interrupt (the harness lost the result; nothing shows the client misbehaved).
		/// 2. Non-Shipping, on a passed run: GameVer, before the package checks, so a package check that can't run (an interrupt)
		///    does not hide a wrong configuration. A failure outranks a later interrupt (Reporter.Interrupt changes only a passed result).
		/// 3. Each package check (<see cref="RunPackageCheck"/>), after BeginPackageChecks, which runs once and only when there is a check.
		/// Interrupt reports an interrupt; on a completed test it turns a passed result into OperationalException.
		/// </summary>
		internal static void RunAfterRunChecks(bool bNoLog, bool bClientExitVerified, Func<TestResult> GetResult, Action<string> Interrupt,
			Action CheckGameVersion, IEnumerable<PackageCheck> PackageChecks, Action BeginPackageChecks = null)
		{
			if (!bNoLog && GetResult() == TestResult.Passed && !bClientExitVerified)
			{
				Interrupt("Client exit could not be verified: no client role result was created (see the 'Failed to save artifacts' warning above)");
			}

			if (!bNoLog && GetResult() == TestResult.Passed)
			{
				CheckGameVersion();
			}

			List<PackageCheck> Checks = PackageChecks.ToList();
			if (Checks.Count > 0)
			{
				BeginPackageChecks?.Invoke();
			}

			foreach (PackageCheck Check in Checks)
			{
				RunPackageCheck(Check, Interrupt);
			}
		}

		/// <summary>
		/// Runs one package check and reports its result. A check that can't run is the harness, not the package, so it is an interrupt:
		/// a <see cref="PackageVerifierException"/> (no build or install of its kind, unreadable folder, no findings, adb could not list
		/// packages), and any other exception too, which would otherwise escape StopTest before the report is written
		/// (Gauntlet.UnrealTestNode.cs StopTest calls OnRoleResultsSettled outside its try). Messages can carry device output, so they are masked.
		/// </summary>
		internal static void RunPackageCheck(PackageCheck Check, Action<string> Interrupt)
		{
			PackageCheckResult Result;
			try
			{
				Result = Check.Check();
			}
			catch (PackageVerifierException Ex)
			{
				Interrupt(Redact(Ex.Message));
				return;
			}
			catch (Exception Ex)
			{
				Interrupt(Redact($"{Check.Name} could not run: {Ex.GetType().Name}: {Ex.Message}"));
				return;
			}
			Check.Report(Result);
		}

		/// <summary>The configuration a GameVer line reports, or null when the line is not GameVer's single-line output</summary>
		internal static string GetReportedConfiguration(string LogLine)
		{
			Match GameVersion = Regex.Match(LogLine ?? "", GameVersionPattern);
			return GameVersion.Success ? GameVersion.Groups["configuration"].Value : null;
		}

		/// <summary>
		/// What is wrong with the configuration GameVer reported, or null when it is the expected one. Reported is null when the client
		/// log has no GameVer line.
		/// </summary>
		internal static string DescribeConfigurationProblem(string Reported, string Expected)
		{
			if (Reported == null)
			{
				return "no 'GameVersion Branch: ..., Configuration: ...' line in the client log";
			}
			return string.Equals(Reported, Expected, StringComparison.Ordinal) ? null : $"client reported Configuration: {Reported}, expected {Expected}";
		}

		/// <summary>
		/// The result of a run that reached its end: Failed when a step failed, else OperationalException when a step hit a setup or
		/// harness problem, else Passed
		/// </summary>
		internal static TestResult GetCompletedResult(bool bStepFailed, bool bStepInterrupted)
		{
			return bStepFailed ? TestResult.Failed : bStepInterrupted ? TestResult.OperationalException : TestResult.Passed;
		}

		/// <summary>
		/// Whether a client of this configuration writes no engine log by default: Shipping, and Test, which drops logging like Shipping
		/// unless the target sets bUseLoggingInShipping. Such a client is only checked to stay running for AliveSeconds.
		/// </summary>
		internal static bool HasNoEngineLog(UnrealTargetConfiguration Configuration)
		{
			return Configuration == UnrealTargetConfiguration.Shipping || Configuration == UnrealTargetConfiguration.Test;
		}

		/// <summary>The -seconds= value a non-Shipping client is launched with</summary>
		internal static int GetTimedExitSeconds(int BootBudgetSeconds, int AliveSeconds)
		{
			return BootBudgetSeconds + AliveSeconds;
		}

		/// <summary>Seconds after launch by which the expected map must have loaded</summary>
		internal static int GetBootDeadlineSeconds(int BootBudgetSeconds, int ExitGraceSeconds)
		{
			return BootBudgetSeconds + ExitGraceSeconds;
		}

		/// <summary>
		/// The test's own deadline, which MaxDuration must exceed: the alive window for Shipping, the timed exit plus the grace otherwise
		/// </summary>
		internal static int GetRequiredMaxDurationSeconds(bool bNoLog, int AliveSeconds, int BootBudgetSeconds, int ExitGraceSeconds)
		{
			return bNoLog ? AliveSeconds : GetTimedExitSeconds(BootBudgetSeconds, AliveSeconds) + ExitGraceSeconds;
		}

		/// <summary>
		/// True when a client that loaded its map MapSeenSeconds after launch could not reach the exit deadline on its timer: the engine's
		/// -seconds= timer counts from about the map load (the preflights show the map at 3 s and the exit at 94 s with -seconds=90), so
		/// the exit lands near MapSeenSeconds + TimedExitSeconds. A run that never saw the map (0) is not a slow boot.
		/// </summary>
		internal static bool IsSlowBoot(double MapSeenSeconds, int TimedExitSeconds, int ExitDeadlineSeconds)
		{
			return MapSeenSeconds > 0 && MapSeenSeconds + TimedExitSeconds > ExitDeadlineSeconds;
		}

		/// <summary>
		/// How many -seconds= arguments the command line holds, and whether another argument ends in "seconds="
		/// </summary>
		internal static (int TimerArgCount, bool bOtherSecondsArg) CountTimerArguments(string CommandLine)
		{
			string Line = CommandLine ?? "";
			return (SecondsArgPattern.Matches(Line).Count, OtherSecondsArgPattern.IsMatch(Line));
		}

		/// <summary>
		/// The expected map from the test's arguments: -ExpectedMap first, else the client's launch map (the role's MapOverride, else -Map,
		/// the same choice as Gauntlet.UnrealTestConfiguration.cs MapChoice). Returns (null, null) when neither names a map; the caller then
		/// reads the project's GameDefaultMap.
		/// </summary>
		internal static (string Map, string Source) ChooseExpectedMap(string ExpectedMap, string MapOverride, string Map)
		{
			string FromArgument = GetShortMapName(ExpectedMap);
			if (FromArgument != null)
			{
				return (FromArgument, "-ExpectedMap");
			}

			string LaunchMap = GetShortMapName(string.IsNullOrEmpty(MapOverride) ? Map : MapOverride);
			return LaunchMap != null ? (LaunchMap, "the client's launch map") : (null, null);
		}

		/// <summary>
		/// "/Game/FirstPerson/Lvl_FirstPerson.Lvl_FirstPerson" -> "Lvl_FirstPerson". Returns null for an empty value or "None".
		/// URL options after '?' (FURL form, e.g. a -Map value "Lvl_FirstPerson?game=...") are dropped.
		/// </summary>
		internal static string GetShortMapName(string MapPath)
		{
			string Name = (MapPath ?? "").Trim().Trim('"');
			int OptionsStart = Name.IndexOf('?');
			if (OptionsStart >= 0)
			{
				Name = Name.Substring(0, OptionsStart);
			}
			Name = Name.Substring(Name.LastIndexOf('/') + 1);
			int ObjectNameStart = Name.IndexOf('.');
			if (ObjectNameStart >= 0)
			{
				Name = Name.Substring(0, ObjectNameStart);
			}

			return string.IsNullOrEmpty(Name) || string.Equals(Name, "None", StringComparison.OrdinalIgnoreCase) ? null : Name;
		}

		/// <summary>The verdict on a client that exited on its own, and the process exit code as the report shows it</summary>
		internal readonly struct ClientExitVerdict
		{
			public readonly bool bClean;
			public readonly string ProcessExitCodeText;

			public ClientExitVerdict(bool bInClean, string InProcessExitCodeText)
			{
				bClean = bInClean;
				ProcessExitCodeText = InProcessExitCodeText;
			}
		}

		/// <summary>
		/// A self-exit is clean when the client was not killed, the base log classification reads it as ExitOk, and the exit code is 0:
		/// the process's own where the device reports one, else the base classification's. A missing process exit code is shown as not
		/// checked, never as 0.
		/// </summary>
		internal static ClientExitVerdict EvaluateClientExit(UnrealProcessResult Result, int BaseExitCode, bool bWasKilled, int? ProcessExitCode)
		{
			int EffectiveExitCode = ProcessExitCode ?? BaseExitCode;
			bool bClean = !bWasKilled && Result == UnrealProcessResult.ExitOk && EffectiveExitCode == 0;
			string Text = ProcessExitCode.HasValue
				? ProcessExitCode.Value.ToString(System.Globalization.CultureInfo.InvariantCulture)
				: "not checked (the device reports none; verdict from the base log classification, exit code " + BaseExitCode.ToString(System.Globalization.CultureInfo.InvariantCulture) + ")";
			return new ClientExitVerdict(bClean, Text);
		}

		/// <summary>
		/// The session installs once and reuses the install on later passes unless ReinstallPerPass is set (Gauntlet.UnrealSession.cs
		/// RoleNeedsInstall), so the package is removed after the last pass only, or after every pass when each one reinstalls
		/// </summary>
		internal static bool ShouldRemovePackage(int CurrentPass, int NumPasses, bool bReinstallPerPass)
		{
			return bReinstallPerPass || CurrentPass + 1 >= NumPasses;
		}

		/// <summary>
		/// The result once a package check found a failure: a passed run, or one ended as an interrupt (a harness problem), becomes Failed,
		/// since a package problem outranks a harness one; a run that already failed or timed out keeps its result
		/// </summary>
		internal static TestResult GetResultAfterPackageFailure(TestResult Current)
		{
			return Current == TestResult.Passed || Current == TestResult.OperationalException ? TestResult.Failed : Current;
		}

		/// <summary>The result once a package check was reported: unchanged unless it found a failure</summary>
		internal static TestResult GetResultAfterPackageCheck(PackageCheckResult Result, TestResult Current)
		{
			return Result.Passed ? Current : GetResultAfterPackageFailure(Current);
		}

		/// <summary>
		/// Masks IP addresses, the device tag and the agent's machine and user name in a client log line or device output
		/// </summary>
		internal static string Redact(string Line)
		{
			string Result = IpAddressPattern.Replace(Line ?? "", "<ip>");
			Result = MachineUserPattern.Replace(Result, "$1<redacted>");
			return DeviceTagPattern.Replace(Result, "-DeviceTag=<redacted>");
		}
	}
}
