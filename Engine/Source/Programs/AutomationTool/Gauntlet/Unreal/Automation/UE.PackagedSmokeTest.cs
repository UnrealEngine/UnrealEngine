// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using Gauntlet;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using UnrealBuildTool;

namespace UE
{
	/// <summary>
	/// Configuration parameters for the packaged smoke test
	/// </summary>
	public class PackagedSmokeTestConfiguration : UnrealTestConfiguration
	{
		/// Host platform that packaged the build (Win64, Linux or Mac). Selects the install/uninstall script extension that must exist. Required.
		[AutoParam]
		public string PackageHost = "";

		/// How many seconds the client must stay running (after the expected map loads, or after launch for Shipping)
		[AutoParam]
		public int AliveSeconds = 30;

		/// Seconds a non-Shipping client gets from launch to load the expected map. The client is launched with -seconds=BootBudgetSeconds+AliveSeconds so it exits on its own.
		[AutoParam]
		public int BootBudgetSeconds = 60;

		/// Map the client must load before the alive window starts, e.g. Lvl_FirstPerson. Optional: when not set, the project's
		/// GameDefaultMap (Android Engine config) is used, and when that can't be read the first map load is accepted. Not used for Shipping (no log).
		[AutoParam]
		public string ExpectedMap = "";
	}

	/// <summary>
	/// Smoke test for any packaged Android project, run after the build is installed:
	/// checks the package output folder (apk, obb, host install/uninstall scripts), checks GameVer reports the expected configuration,
	/// waits for the expected map (-ExpectedMap, else the project's GameDefaultMap), keeps the client alive for AliveSeconds,
	/// checks it then exits on its own (engine -seconds= timer), then uninstalls it and checks it is gone.
	/// Shipping has no log or console, so it only checks the client stays alive for AliveSeconds before it is stopped and uninstalled.
	/// </summary>
	public class PackagedSmokeTest : UnrealTestNode<PackagedSmokeTestConfiguration>
	{
		enum EPhase
		{
			Booting,
			Alive,
			AwaitingExit,
		}

		/// Seconds on top of the -seconds= timer the client gets to exit on its own before the test fails
		private const int ExitGraceSeconds = 60;

		/// Raw client lines kept for the failure diagnosis, and how many of them are printed
		private const int RecentLineCapacity = 200;
		private const int RecentLinesToPrint = 80;

		/// Prefix of the AFS server apk that Gauntlet installs in place of the game apk (Gauntlet.AndroidBuildSource.cs)
		private const string AFSApkPrefix = "AFS_";

		/// Where the project's default map is set (DefaultEngine.ini, Android Engine config hierarchy)
		private const string GameMapsSettingsSection = "/Script/EngineSettings.GameMapsSettings";
		private const string GameDefaultMapKey = "GameDefaultMap";

		/// Logged by the engine after every map load (UnrealEngine.cpp UEngine::LoadMap). Used when no expected map is known.
		private static readonly Regex FirstMapLoadPattern = new Regex(@"Took \S+ seconds to LoadMap\(([^)]*)\)");

		private static readonly Regex GameVersionPattern = new Regex(@"GameVersion Branch: .*, Configuration: (\w+), Build: ");

		/// Logged when the engine's -seconds= timer ends the run (LaunchEngineLoop.cpp FEngineLoop::Tick, AndroidPlatformMisc.cpp RequestExit)
		private static readonly Regex TimedExitPattern = new Regex(@"FAndroidMisc::RequestExit\(0, FEngineLoop::Tick\.Benchmarking\)");

		/// Logged when the engine accepts the exit request (CoreGlobals.cpp RequestEngineExit)
		private static readonly Regex EngineExitPattern = new Regex(@"Engine exit requested \(reason: ");

		/// Raw lines printed in the failure diagnosis on top of the last RecentLinesToPrint lines
		private static readonly Regex DiagnosisPattern = new Regex(@"GameVer|Branch: |Configuration: |LoadMap|RequestExit|Engine exit requested|LogAutomationCommandLine|Fatal|Error:");

		private static readonly Regex IpAddressPattern = new Regex(@"\b\d{1,3}(?:\.\d{1,3}){3}(?::\d+)?\b");
		private static readonly Regex DeviceTagPattern = new Regex(@"-DeviceTag=\S+", RegexOptions.IgnoreCase);

		private AndroidAppInstall Install;
		private ILogStreamReader LogReader;
		private Regex ExpectedMapPattern;
		private string ExpectedMapName;
		private string LoadedMapName;
		private string ExpectedConfiguration;
		private bool bIsShipping;

		private EPhase Phase;
		private DateTime PhaseStartTime;
		private DateTime LaunchTime;

		private string ReportedConfiguration;
		private bool bSawExpectedMap;
		private bool bSawTimedExit;
		private bool bSawEngineExit;
		private bool bSelfExitChecksPassed;

		private readonly Queue<string> RecentLines = new Queue<string>();
		private readonly List<string> DiagnosisLines = new List<string>();
		private bool bDiagnosisPrinted;

		private bool bAliveWindowMet;
		private bool bStepFailed;
		private bool bResultDecided;

		/// <summary>
		/// Default constructor
		/// </summary>
		/// <param name="InContext"></param>
		public PackagedSmokeTest(Gauntlet.UnrealTestContext InContext)
			: base(InContext)
		{
		}

		protected override string HordeReportTestKey => $"UE.PackagedSmokeTest({Suite})";
		protected override string HordeReportTestName => "PackagedSmokeTest";

		/// <summary>
		/// Returns the configuration description for this test
		/// </summary>
		/// <returns></returns>
		public override PackagedSmokeTestConfiguration GetConfiguration()
		{
			PackagedSmokeTestConfiguration Config = base.GetConfiguration();

			UnrealTestRole Client = Config.RequireRole(UnrealTargetRole.Client);

			// Shipping has no console or log, so GameVer and the timed exit only apply to the other configurations
			if (Context.GetRoleContext(UnrealTargetRole.Client).Configuration != UnrealTargetConfiguration.Shipping)
			{
				Client.CommandLineParams.Add("ExecCmds", "GameVer");

				// The engine ends the run itself after this many seconds of ticking (LaunchEngineLoop.cpp, MaxTickTime in FEngineLoop::Tick).
				// FParse::Value reads SECONDS= as a substring match, so no other argument on this command line may end in "seconds=".
				Client.CommandLineParams.Add("seconds", GetTimedExitSeconds(Config));
			}

			return Config;
		}

		/// <summary>
		/// Called to begin the test.
		/// </summary>
		/// <param name="Pass"></param>
		/// <param name="InNumPasses"></param>
		/// <returns></returns>
		public override bool StartTest(int Pass, int InNumPasses)
		{
			PackagedSmokeTestConfiguration Config = GetConfiguration();
			UnrealTestRoleContext ClientContext = Context.GetRoleContext(UnrealTargetRole.Client);

			if (ClientContext.Platform != UnrealTargetPlatform.Android)
			{
				throw new AutomationException("UE.PackagedSmokeTest is not supported on {0}. Only Android is supported.", ClientContext.Platform);
			}

			string ScriptExtension = GetScriptExtension(Config.PackageHost);
			if (ScriptExtension == null)
			{
				throw new AutomationException("UE.PackagedSmokeTest requires -PackageHost=Win64, Linux or Mac (got '{0}').", Config.PackageHost);
			}

			bIsShipping = ClientContext.Configuration == UnrealTargetConfiguration.Shipping;
			ExpectedConfiguration = ClientContext.Configuration.ToString();

			if (Config.AliveSeconds <= 0)
			{
				throw new AutomationException("UE.PackagedSmokeTest requires -AliveSeconds greater than 0 (got {0}).", Config.AliveSeconds);
			}

			if (Config.BootBudgetSeconds <= 0)
			{
				throw new AutomationException("UE.PackagedSmokeTest requires -BootBudgetSeconds greater than 0 (got {0}).", Config.BootBudgetSeconds);
			}

			// Call the base class to actually start the test running
			if (!base.StartTest(Pass, InNumPasses))
			{
				return false;
			}

			LaunchTime = DateTime.Now;
			LogReader = null;
			ReportedConfiguration = null;
			bSawExpectedMap = false;
			bSawTimedExit = false;
			bSawEngineExit = false;
			bSelfExitChecksPassed = false;
			RecentLines.Clear();
			DiagnosisLines.Clear();
			bDiagnosisPrinted = false;
			bAliveWindowMet = false;
			bStepFailed = false;
			bResultDecided = false;
			LoadedMapName = null;

			Install = UnrealApp.RolesToInstalls.Values.OfType<AndroidAppInstall>().FirstOrDefault();
			if (Install == null)
			{
				throw new AutomationException("UE.PackagedSmokeTest could not find the Android install for the client role.");
			}

			ExpectedMapName = null;
			ExpectedMapPattern = null;
			if (!bIsShipping)
			{
				ExpectedMapName = ResolveExpectedMap(Config);
				ExpectedMapPattern = ExpectedMapName != null
					? new Regex(@"LoadMap\((?:[^)]*/)?" + Regex.Escape(ExpectedMapName) + @"\)")
					: FirstMapLoadPattern;
			}

			// Steps 7-8: the package output folder holds the apk, the obb and the host's install and uninstall scripts
			CheckPackageOutput(Install.AppConfig.Build as AndroidBuild, Install.AndroidPackageName, Config.PackageHost, ScriptExtension);

			SetPhase(bIsShipping ? EPhase.Alive : EPhase.Booting);

			return true;
		}

		/// <summary>
		/// Called periodically while the test is running to allow code to monitor health.
		/// </summary>
		public override void TickTest()
		{
			// run the base class tick; it marks the test complete when the client has exited
			base.TickTest();

			if (bResultDecided)
			{
				return;
			}

			if (!bIsShipping)
			{
				ReadClientLog();
			}

			if (GetTestStatus() == TestStatus.Complete)
			{
				OnClientExited();
				return;
			}

			PackagedSmokeTestConfiguration Config = GetConfiguration();

			AdvancePhase(Config);

			if (bResultDecided || bIsShipping)
			{
				return;
			}

			// The client must end itself through the -seconds= timer; the test never kills it to pass
			int ExitDeadlineSeconds = GetTimedExitSeconds(Config) + ExitGraceSeconds;
			double SecondsSinceLaunch = (DateTime.Now - LaunchTime).TotalSeconds;
			if (SecondsSinceLaunch > ExitDeadlineSeconds)
			{
				if (Phase == EPhase.AwaitingExit)
				{
					FailTest("Client did not exit on its own within {Deadline}s (-seconds={Seconds})", ExitDeadlineSeconds, GetTimedExitSeconds(Config));
				}
				else
				{
					FailTest("Client did not exit on its own within {Deadline}s (-seconds={Seconds}); still in phase {Phase}", ExitDeadlineSeconds, GetTimedExitSeconds(Config), Phase);
				}
			}
		}

		/// <summary>
		/// Moves Booting to Alive when the expected map loads, and ends the alive window after AliveSeconds
		/// </summary>
		private void AdvancePhase(PackagedSmokeTestConfiguration Config)
		{
			double SecondsInPhase = (DateTime.Now - PhaseStartTime).TotalSeconds;

			switch (Phase)
			{
				case EPhase.Booting:
					if (bSawExpectedMap)
					{
						Log.Info("Client loaded {Map}. Checking it stays running for {Seconds}s", ExpectedMapName ?? LoadedMapName, Config.AliveSeconds);
						SetPhase(EPhase.Alive);
					}
					break;

				case EPhase.Alive:
					if (SecondsInPhase >= Config.AliveSeconds)
					{
						bAliveWindowMet = true;
						Log.Info("Client stayed running for {Seconds}s", Config.AliveSeconds);

						if (bIsShipping)
						{
							// Shipping has no console or timed exit; the test stops the client and GetExitCodeAndReason accounts for it
							CompleteTest();
						}
						else
						{
							CheckGameVersion();
							Log.Info("Waiting for the client to exit on its own (-seconds={Seconds})", GetTimedExitSeconds(Config));
							SetPhase(EPhase.AwaitingExit);
						}
					}
					break;
			}
		}

		private static int GetTimedExitSeconds(PackagedSmokeTestConfiguration Config)
		{
			return Config.BootBudgetSeconds + Config.AliveSeconds;
		}

		/// <summary>
		/// Called when the test is stopped. Makes sure every stop has a result before the base class saves artifacts
		/// </summary>
		/// <param name="InReason"></param>
		public override void StopTest(StopReason InReason)
		{
			if (!bResultDecided)
			{
				DecideResult(InReason == StopReason.MaxDuration ? TestResult.TimedOut : TestResult.Failed);
				ReportError("Test stopped ({Reason}) in phase {Phase} before it finished", InReason, Phase);
				PrintDiagnosis();
			}

			base.StopTest(InReason);
		}

		/// <summary>
		/// Saves the role artifacts, then uninstalls the app and checks it is gone (step 13)
		/// </summary>
		/// <param name="OutputPath"></param>
		/// <returns></returns>
		public override IEnumerable<UnrealRoleArtifacts> SaveRoleArtifacts(string OutputPath)
		{
			// Pull everything off the device before the uninstall removes the app's data
			List<UnrealRoleArtifacts> Artifacts = base.SaveRoleArtifacts(OutputPath).ToList();

			if (Install != null)
			{
				UninstallAndVerify(Install.AndroidDevice, Install.AndroidPackageName);
			}

			return Artifacts;
		}

		/// <summary>
		/// A Shipping client has no log, so the base class reads its stop as an engine init failure.
		/// That is turned into a clean exit only when this test stopped a client that stayed running for the whole alive window.
		/// Other configurations pass only if the client exited on its own and the base class reads that exit as clean (fatal errors and ensures are checked first).
		/// </summary>
		protected override UnrealProcessResult GetExitCodeAndReason(StopReason InReason, UnrealLog InLog, UnrealRoleArtifacts InArtifacts, out string ExitReason, out int ExitCode)
		{
			UnrealProcessResult Result = base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);

			if (!bIsShipping && bSelfExitChecksPassed && InArtifacts.SessionRole.RoleType.IsClient())
			{
				if (InArtifacts.AppInstance.WasKilled || Result != UnrealProcessResult.ExitOk || ExitCode != 0)
				{
					bSelfExitChecksPassed = false;
					FailTest("Client exit was not clean: {Result}, ExitCode={Code}, WasKilled={Killed} ({Reason})", Result, ExitCode, InArtifacts.AppInstance.WasKilled, ExitReason);
				}
				else
				{
					Log.Info("Client exit verdict: {Result}, ExitCode={Code} ({Reason})", Result, ExitCode, ExitReason);
				}
			}

			if (Result == UnrealProcessResult.InitializationFailure
				&& bIsShipping
				&& bAliveWindowMet
				&& InReason == StopReason.Completed
				&& InArtifacts.SessionRole.RoleType.IsClient()
				&& InArtifacts.AppInstance.WasKilled)
			{
				ExitReason = string.Format("Shipping client has no engine log; it stayed running for {0}s and was stopped by the test", GetConfiguration().AliveSeconds);
				ExitCode = 0;
				return UnrealProcessResult.ExitOk;
			}

			return Result;
		}

		private static string GetScriptExtension(string PackageHost)
		{
			// Matches AndroidPlatform.Automation.cs GetFinalBatchName
			switch ((PackageHost ?? "").ToLowerInvariant())
			{
				case "win64": return ".bat";
				case "linux": return ".sh";
				case "mac": return ".command";
				default: return null;
			}
		}

		/// <summary>
		/// Returns the short name of the map the client must load: -ExpectedMap if given, else the project's GameDefaultMap
		/// from its Android Engine config. Returns null when neither is available; the first map load is then accepted.
		/// </summary>
		private string ResolveExpectedMap(PackagedSmokeTestConfiguration Config)
		{
			if (!string.IsNullOrEmpty(Config.ExpectedMap))
			{
				Log.Info("ExpectedMap: {Map} (from -ExpectedMap)", Config.ExpectedMap);
				return Config.ExpectedMap;
			}

			// Same config read Gauntlet does for the Android File Server settings (Gauntlet.TargetDeviceAndroid.cs UsingAndroidFileServer).
			// Log.Info only: a missing project or config is not a test failure, the first map load is accepted instead.
			EpicGames.Core.FileReference ProjectFile = Install.ProjectFile ?? Context.BuildInfo.ProjectPath;
			string DefaultMap = null;
			if (ProjectFile == null || !EpicGames.Core.FileReference.Exists(ProjectFile))
			{
				Log.Info("ExpectedMap: project file {File} not found on this agent, so its config can't be read", ProjectFile != null ? ProjectFile.GetFileName() : "<none>");
			}
			else
			{
				try
				{
					ConfigHierarchy EngineConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, ProjectFile.Directory, UnrealTargetPlatform.Android);
					if (EngineConfig.GetString(GameMapsSettingsSection, GameDefaultMapKey, out string Value))
					{
						DefaultMap = GetShortMapName(Value);
					}
				}
				catch (Exception Ex)
				{
					Log.Info("ExpectedMap: could not read the Android Engine config of {Project}: {Message}", ProjectFile.GetFileNameWithoutExtension(), Ex.Message);
				}
			}

			if (string.IsNullOrEmpty(DefaultMap))
			{
				Log.Info("ExpectedMap: not set and no GameDefaultMap; accepting the first map load");
				return null;
			}

			Log.Info("ExpectedMap: {Map} (from GameDefaultMap)", DefaultMap);
			return DefaultMap;
		}

		/// <summary>
		/// "/Game/FirstPerson/Lvl_FirstPerson.Lvl_FirstPerson" -> "Lvl_FirstPerson". Returns null for an empty value or "None".
		/// </summary>
		private static string GetShortMapName(string MapPath)
		{
			string Name = (MapPath ?? "").Trim().Trim('"');
			Name = Name.Substring(Name.LastIndexOf('/') + 1);
			int ObjectNameStart = Name.IndexOf('.');
			if (ObjectNameStart >= 0)
			{
				Name = Name.Substring(0, ObjectNameStart);
			}

			return string.IsNullOrEmpty(Name) || string.Equals(Name, "None", StringComparison.OrdinalIgnoreCase) ? null : Name;
		}

		private void SetPhase(EPhase InPhase)
		{
			Phase = InPhase;
			PhaseStartTime = DateTime.Now;
		}

		private void CheckPackageOutput(AndroidBuild Build, string PackageName, string PackageHost, string ScriptExtension)
		{
			if (Build == null || string.IsNullOrEmpty(Build.SourceApkPath))
			{
				FailStep("Package output check: no Android build was resolved for the client");
				return;
			}

			string BuildDir = Path.GetDirectoryName(Build.SourceApkPath);
			string ApkName = Path.GetFileName(Build.SourceApkPath);
			if (ApkName.StartsWith(AFSApkPrefix, StringComparison.Ordinal))
			{
				ApkName = ApkName.Substring(AFSApkPrefix.Length);
			}
			string ExecutableName = Path.GetFileNameWithoutExtension(ApkName);

			Log.Info("Package output check in {Dir} (PackageHost={Host})", BuildDir, PackageHost);

			// File names only. The scripts themselves are never read or logged.
			string[] ExpectedFiles = new string[]
			{
				ApkName,
				"Install_" + ExecutableName + ScriptExtension,
				"Uninstall_" + ExecutableName + ScriptExtension,
			};

			foreach (string FileName in ExpectedFiles)
			{
				if (File.Exists(Path.Combine(BuildDir, FileName)))
				{
					Log.Info("Package output check: found {File}", FileName);
				}
				else
				{
					FailStep("Package output check: {File} is missing from {Dir}", FileName, BuildDir);
				}
			}

			// main.<version>.<package>[.<apptype>].obb, see AndroidPlatform.Automation.cs GetFinalObbName
			Regex ObbPattern = new Regex(@"^main\.\d+\." + Regex.Escape(PackageName) + @"\.(?:[^.]+\.)?obb$", RegexOptions.IgnoreCase);
			string ObbName = Directory.Exists(BuildDir) ? Directory.EnumerateFiles(BuildDir, "*.obb").Select(Path.GetFileName).FirstOrDefault(F => ObbPattern.IsMatch(F)) : null;
			if (ObbName != null)
			{
				Log.Info("Package output check: found {File}", ObbName);
			}
			else
			{
				FailStep("Package output check: no main.<version>.{Package}.obb in {Dir}", PackageName, BuildDir);
			}
		}

		private void ReadClientLog()
		{
			if (LogReader == null)
			{
				LogReader = TestInstance.RunningRoles.First().AppInstance.GetLogBufferReader();
			}

			// Raw lines, not UnrealLogStreamParser: its channel regex is unanchored and rewrites uncategorized lines,
			// so 'GameVersion Branch: X, ...' would come back as 'Branch: X, ...'. Each call returns only the new lines.
			foreach (string Line in LogReader.EnumerateNextLines())
			{
				if (Line == null)
				{
					continue;
				}

				RecentLines.Enqueue(Line);
				while (RecentLines.Count > RecentLineCapacity)
				{
					RecentLines.Dequeue();
				}

				if (DiagnosisPattern.IsMatch(Line))
				{
					DiagnosisLines.Add(Line);
				}

				if (ReportedConfiguration == null)
				{
					Match GameVersion = GameVersionPattern.Match(Line);
					if (GameVersion.Success)
					{
						ReportedConfiguration = GameVersion.Groups[1].Value;
					}
				}

				if (!bSawExpectedMap)
				{
					Match MapLoad = ExpectedMapPattern.Match(Line);
					if (MapLoad.Success)
					{
						bSawExpectedMap = true;
						// Only the first-map-load fallback captures the map name
						LoadedMapName = MapLoad.Groups.Count > 1 ? MapLoad.Groups[1].Value : null;
					}
				}

				if (!bSawTimedExit && TimedExitPattern.IsMatch(Line))
				{
					bSawTimedExit = true;
				}

				if (!bSawEngineExit && EngineExitPattern.IsMatch(Line))
				{
					bSawEngineExit = true;
				}
			}
		}

		/// <summary>
		/// Prints the client log lines that explain a failure, once per run. Log.Info only; IP addresses and device tags are redacted.
		/// </summary>
		private void PrintDiagnosis()
		{
			if (bIsShipping || bDiagnosisPrinted || LogReader == null)
			{
				return;
			}
			bDiagnosisPrinted = true;

			// Pick up anything logged since the last tick
			ReadClientLog();

			List<string> LastLines = RecentLines.Skip(Math.Max(0, RecentLines.Count - RecentLinesToPrint)).ToList();
			Log.Info("Last {Count} client log lines:", LastLines.Count);
			foreach (string Line in LastLines)
			{
				Log.Info("  {Line}", Redact(Line));
			}

			Log.Info("Client log lines matching GameVer, LoadMap, exit or error markers ({Count}):", DiagnosisLines.Count);
			foreach (string Line in DiagnosisLines)
			{
				Log.Info("  {Line}", Redact(Line));
			}
		}

		private static string Redact(string Line)
		{
			string Result = IpAddressPattern.Replace(Line, "<ip>");
			return DeviceTagPattern.Replace(Result, "-DeviceTag=<redacted>");
		}

		private void CheckGameVersion()
		{
			if (ReportedConfiguration == null)
			{
				FailStep("GameVer: no 'GameVersion Branch: ..., Configuration: ...' line in the client log");
			}
			else if (!string.Equals(ReportedConfiguration, ExpectedConfiguration, StringComparison.Ordinal))
			{
				FailStep("GameVer: client reported Configuration: {Reported}, expected {Expected}", ReportedConfiguration, ExpectedConfiguration);
			}
			else
			{
				Log.Info("GameVer: client reported Configuration: {Reported}", ReportedConfiguration);
			}
		}

		private void OnClientExited()
		{
			double SecondsSinceLaunch = (DateTime.Now - LaunchTime).TotalSeconds;

			// The alive window may have ended in the same tick the client exited
			if (!bIsShipping && Phase == EPhase.Alive)
			{
				AdvancePhase(GetConfiguration());
			}

			if (Phase != EPhase.AwaitingExit)
			{
				FailTest("Client exited in phase {Phase} after {Seconds:0}s, before it stayed running for {Alive}s after loading the map", Phase, SecondsSinceLaunch, GetConfiguration().AliveSeconds);
			}
			else if (!bSawTimedExit || !bSawEngineExit)
			{
				FailTest("Client exited after {Seconds:0}s without the timed exit lines (RequestExit from FEngineLoop::Tick.Benchmarking: {Timed}, 'Engine exit requested': {Engine})", SecondsSinceLaunch, bSawTimedExit, bSawEngineExit);
			}
			else
			{
				// The exit code and kill state are checked when the role result is built (GetExitCodeAndReason)
				Log.Info("Client exited on its own after {Seconds:0}s through the -seconds= timer", SecondsSinceLaunch);
				bSelfExitChecksPassed = true;
				CompleteTest();
			}
		}

		private void UninstallAndVerify(TargetDeviceAndroid Device, string PackageName)
		{
			IProcessResult UninstallResult = Device.RunAdbDeviceCommand(string.Format("uninstall {0}", PackageName), bShouldLogCommand: true);
			if (UninstallResult.ExitCode != 0 || !UninstallResult.Output.Contains("Success"))
			{
				FailStep("Uninstall of {Package} failed (adb exit code {Code}): {Output}", PackageName, UninstallResult.ExitCode, UninstallResult.Output.Trim());
				return;
			}

			IProcessResult ListResult = Device.RunAdbDeviceCommand("shell pm list packages");
			if (ListResult.ExitCode != 0)
			{
				FailStep("Could not list packages to confirm {Package} was removed (adb exit code {Code})", PackageName, ListResult.ExitCode);
				return;
			}

			string InstalledLine = "package:" + PackageName;
			bool bStillInstalled = ListResult.Output.Split('\n').Any(L => string.Equals(L.Trim(), InstalledLine, StringComparison.Ordinal));
			if (bStillInstalled)
			{
				FailStep("{Package} is still installed after uninstall", PackageName);
			}
			else
			{
				Log.Info("Uninstalled {Package}; it is no longer listed by pm list packages", PackageName);
			}
		}

		/// <summary>
		/// A step failed; the test keeps going so the other steps still report, and ends as Failed
		/// </summary>
		private void FailStep(string Message, params object[] Args)
		{
			bStepFailed = true;
			ReportError(Message, Args);
			PrintDiagnosis();
		}

		/// <summary>
		/// A step failed and the test ends now
		/// </summary>
		private void FailTest(string Message, params object[] Args)
		{
			bStepFailed = true;
			// Set the result before reporting so the reporter never has to work one out from role results that don't exist yet
			DecideResult(TestResult.Failed);
			ReportError(Message, Args);
			PrintDiagnosis();
		}

		private void CompleteTest()
		{
			DecideResult(bStepFailed ? TestResult.Failed : TestResult.Passed);
		}

		private void DecideResult(TestResult Result)
		{
			if (GetTestStatus() != TestStatus.Complete)
			{
				MarkTestComplete();
			}

			bResultDecided = true;
			SetUnrealTestResult(Result);
		}
	}
}
