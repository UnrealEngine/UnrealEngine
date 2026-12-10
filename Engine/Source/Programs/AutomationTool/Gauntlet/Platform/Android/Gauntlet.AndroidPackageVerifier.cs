// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text.RegularExpressions;
using AutomationTool;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// Options of the Android package verifier, read from the test's arguments
	/// </summary>
	internal class AndroidPackageVerifierOptions
	{
		/// Host platform that packaged the build (Win64, Linux, LinuxArm64 or Mac). Selects the install/uninstall script extension that must exist.
		[AutoParam]
		public string PackageHost = "";
	}

	/// <summary>
	/// What the Android package output folder holds, as the pure check needs it
	/// </summary>
	internal sealed class AndroidPackageOutput
	{
		/// <summary>Folder of the apk Gauntlet installs from</summary>
		public string BuildDir = "";

		/// <summary>True when the folder exists</summary>
		public bool BuildDirExists;

		/// <summary>File name of the apk Gauntlet resolved (may carry the AFS_ prefix)</summary>
		public string ApkFileName = "";

		/// <summary>Android package name, e.g. com.epicgames.MyProject</summary>
		public string PackageName = "";

		/// <summary>The -PackageHost value, for messages</summary>
		public string PackageHost = "";

		/// <summary>Install and uninstall script extension of the packaging host</summary>
		public string ScriptExtension = "";

		/// <summary>Files directly in the folder, with their size in bytes</summary>
		public Dictionary<string, long> Files = new Dictionary<string, long>(StringComparer.OrdinalIgnoreCase);
	}

	/// <summary>
	/// Whether the apk holds the game data itself, and why that could not be read
	/// </summary>
	internal readonly struct EmbeddedObbProbe
	{
		public readonly bool bHasEmbeddedObb;
		public readonly string ReadError;
		/// True when the host could not open the apk (IO or access error), as opposed to an apk that is not a valid archive
		public readonly bool bHostReadError;

		public EmbeddedObbProbe(bool bInHasEmbeddedObb, string InReadError = null, bool bInHostReadError = false)
		{
			bHasEmbeddedObb = bInHasEmbeddedObb;
			ReadError = InReadError;
			bHostReadError = bInHostReadError;
		}
	}

	/// <summary>
	/// Package verifier for Android: the package output folder must hold the apk, the obb (or the game data inside the apk) and the
	/// packaging host's install and uninstall scripts. Its removal check (<see cref="AndroidPackageRemovalCheck"/>) uninstalls the app
	/// after the run.
	/// </summary>
	internal class AndroidPackageVerifier : IPackageVerifier
	{
		/// <summary>
		/// Prefix of the AFS server apk that Gauntlet installs in place of the game apk. UAT writes it (AndroidPlatform.Automation.cs, GetFilesToArchive),
		/// Gauntlet picks it (Gauntlet.AndroidBuildSource.cs, CreateFromPath) and TargetDeviceAndroid.cs keeps a private copy (AFSApkPrefix, StripAFSPrefix).
		/// </summary>
		internal const string AFSApkPrefix = "AFS_";

		/// <summary>
		/// Suffix of the universal apk. UAT names its install script after it, Install_Exe_universal, but the uninstall script only under the
		/// base apk name (AndroidPlatform.Automation.cs, Package: the install and uninstall batch files)
		/// </summary>
		internal const string UniversalApkSuffix = "_universal";

		/// <summary>
		/// Architectures UAT appends to the apk name as "-&lt;arch&gt;" when it makes one apk per architecture (AndroidPlatform.Automation.cs
		/// GetFinalApkName). The uninstall script keeps that name, while a bundle's universal apk may use the bare name (Package).
		/// </summary>
		internal static readonly string[] SeparateApkArchitectures = { UnrealArch.Arm64.ToString(), UnrealArch.X64.ToString() };

		/// <summary>Install and uninstall script extension per packaging host (AndroidPlatform.Automation.cs GetFinalBatchName)</summary>
		internal static readonly Dictionary<string, string> ScriptExtensions = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
		{
			{ UnrealTargetPlatform.Win64.ToString(), ".bat" },
			{ UnrealTargetPlatform.Linux.ToString(), ".sh" },
			{ UnrealTargetPlatform.LinuxArm64.ToString(), ".sh" },
			{ UnrealTargetPlatform.Mac.ToString(), ".command" },
		};

		/// <summary>
		/// Where the obb goes inside the apk when the project sets bPackageDataInsideApk. UBT writes it (UEDeployAndroid.cs, MakeApk: the obb copy into
		/// assets) and UAT's ApkPackagesDataInside checks the same entry (AndroidPlatform.Automation.cs).
		/// </summary>
		internal const string EmbeddedObbEntry = "assets/main.obb.png";

		private string PackageHost = "";
		private string ScriptExtension;

		/// <inheritdoc/>
		public string Name => UnrealTargetPlatform.Android.ToString();

		/// <inheritdoc/>
		public bool CanSupportPlatform(UnrealTargetPlatform Platform) => Platform == UnrealTargetPlatform.Android;

		/// <summary>Android installs the package on the device, so the run ends with an uninstall</summary>
		public IPackageRemovalCheck RemovalCheck { get; } = new AndroidPackageRemovalCheck();

		/// <summary>
		/// Reads -PackageHost=, which must name a packaging host the script names are known for. Raises <see cref="PackageVerifierException"/> when it doesn't.
		/// </summary>
		public void ApplyArguments(string[] Arguments)
		{
			AndroidPackageVerifierOptions Options = new AndroidPackageVerifierOptions();
			AutoParam.ApplyParamsAndDefaults(Options, Arguments ?? Array.Empty<string>());

			PackageHost = Options.PackageHost ?? "";
			ScriptExtension = GetScriptExtension(PackageHost);
			if (ScriptExtension == null)
			{
				throw new PackageVerifierException($"Android package check requires -PackageHost={string.Join(", ", ScriptExtensions.Keys)} (got '{PackageHost}')");
			}
		}

		/// <summary>The script extension for a packaging host, or null when the host is unknown</summary>
		internal static string GetScriptExtension(string Host)
		{
			return ScriptExtensions.TryGetValue(Host ?? "", out string Extension) ? Extension : null;
		}

		/// <summary>
		/// Checks the folder of the client's apk. Raises <see cref="PackageVerifierException"/> when the client has no Android build.
		/// </summary>
		public PackageCheckResult VerifyPackageOutput(UnrealAppConfig ClientConfig)
		{
			if (ScriptExtension == null)
			{
				throw new InvalidOperationException("ApplyArguments must succeed before VerifyPackageOutput");
			}

			if (ClientConfig?.Build is not AndroidBuild Build || string.IsNullOrEmpty(Build.SourceApkPath))
			{
				// The session resolved no build of this kind: a harness problem, not a package one
				throw new PackageVerifierException($"Package output check: the client has no Android build with an apk (got {ClientConfig?.Build?.GetType().Name ?? "none"})");
			}

			AndroidPackageOutput Output = new AndroidPackageOutput
			{
				BuildDir = Path.GetDirectoryName(Build.SourceApkPath),
				ApkFileName = Path.GetFileName(Build.SourceApkPath),
				PackageName = Build.AndroidPackageName,
				PackageHost = PackageHost,
				ScriptExtension = ScriptExtension,
			};
			Output.BuildDirExists = Directory.Exists(Output.BuildDir);
			if (Output.BuildDirExists)
			{
				// Names as the host's file system matches them (case-sensitive on Linux), like a File.Exists check would
				Output.Files = PackageVerifiers.ReadPackageOutput(Output.BuildDir, () =>
				{
					Dictionary<string, long> Files = new Dictionary<string, long>(PackageVerifiers.HostFileNameComparer);
					foreach (FileInfo File in new DirectoryInfo(Output.BuildDir).EnumerateFiles())
					{
						Files[File.Name] = File.Length;
					}
					return Files;
				});
			}

			return Evaluate(Output, () => ProbeEmbeddedObb(Path.Combine(Output.BuildDir, StripAFSPrefix(Output.ApkFileName))));
		}

		/// <summary>
		/// Decides whether the Android package output is complete. Pure apart from ProbeApk, which is called only when no separate obb is found.
		/// </summary>
		internal static PackageCheckResult Evaluate(AndroidPackageOutput Output, Func<EmbeddedObbProbe> ProbeApk)
		{
			PackageCheckResult Result = new PackageCheckResult();

			string ApkName = StripAFSPrefix(Output.ApkFileName);
			string ApkNameWithoutExtension = Path.GetFileNameWithoutExtension(ApkName);

			// The universal apk's install script is named after it, but UAT writes the uninstall script only under the apk name it was
			// built from (AndroidPlatform.Automation.cs, Package), so the executable name drops the suffix
			bool bIsUniversalApk = ApkNameWithoutExtension.EndsWith(UniversalApkSuffix, StringComparison.Ordinal);
			string ExecutableName = bIsUniversalApk
				? ApkNameWithoutExtension.Substring(0, ApkNameWithoutExtension.Length - UniversalApkSuffix.Length)
				: ApkNameWithoutExtension;

			Result.AddInfo("Package output check in {Dir} (PackageHost={Host})", Output.BuildDir, Output.PackageHost);
			if (!Output.BuildDirExists)
			{
				Result.AddFailure("Package output check: {Dir} does not exist", Output.BuildDir);
				return Result;
			}

			// File names only. The scripts themselves are never read or logged. Script names follow AndroidPlatform.Automation.cs GetFinalBatchName.
			// Gauntlet found this build through its Install_ script (Gauntlet.AndroidBuildSource.cs, Install_*), so that check only confirms
			// the host extension; the uninstall script is the one that can really be missing.
			RequireFile(Result, Output, ApkName);
			RequireFile(Result, Output, "Install_" + ApkNameWithoutExtension + Output.ScriptExtension);

			// With one apk per architecture and a bundle, the universal apk may carry the bare name (<Exe>_universal) while the uninstall
			// script keeps the architecture apk's name (Uninstall_<Exe>-<arch>), AndroidPlatform.Automation.cs Package
			List<string> UninstallNames = new List<string> { "Uninstall_" + ExecutableName + Output.ScriptExtension };
			if (bIsUniversalApk)
			{
				UninstallNames.AddRange(SeparateApkArchitectures.Select(Architecture => $"Uninstall_{ExecutableName}-{Architecture}{Output.ScriptExtension}"));
			}
			string UninstallName = UninstallNames.FirstOrDefault(Output.Files.ContainsKey);
			if (UninstallName != null)
			{
				Result.AddInfo("Package output check: found {File}", UninstallName);
			}
			else
			{
				Result.AddFailure("Package output check: {Files} is missing from {Dir}", string.Join(" or ", UninstallNames), Output.BuildDir);
			}

			// main.<version>.<package>[.<apptype>].obb, see AndroidPlatform.Automation.cs GetFinalObbName. An empty obb holds no game data.
			// Matched the way the host's file system matches names (case-sensitive on Linux), like the other files here
			RegexOptions ObbNameOptions = OperatingSystem.IsLinux() ? RegexOptions.None : RegexOptions.IgnoreCase;
			Regex ObbPattern = new Regex(@"^main\.\d+\." + Regex.Escape(Output.PackageName ?? "") + @"\.(?:[^.]+\.)?obb$", ObbNameOptions);
			List<KeyValuePair<string, long>> ObbFiles = Output.Files.Where(File => ObbPattern.IsMatch(File.Key)).OrderBy(File => File.Key, StringComparer.OrdinalIgnoreCase).ToList();
			string Obb = ObbFiles.Where(File => File.Value > 0).Select(File => File.Key).FirstOrDefault();
			if (Obb != null)
			{
				Result.AddInfo("Package output check: found {File}", Obb);
				return Result;
			}

			EmbeddedObbProbe Probe = Output.Files.ContainsKey(ApkName) ? ProbeApk() : new EmbeddedObbProbe(false);
			if (Probe.bHostReadError && !Result.Passed)
			{
				// Package failures are already recorded and outrank the host problem, so report them with the read error as context
				Result.AddInfo("Package output check: could not read {Apk} to look for {Entry}: {Message}", ApkName, EmbeddedObbEntry, Probe.ReadError);
				return Result;
			}
			if (Probe.bHostReadError)
			{
				// The host couldn't open the apk, which shows nothing about the package (like a folder that can't be listed)
				throw new PackageVerifierException($"Package output check: could not read {ApkName} to look for {EmbeddedObbEntry}: {Probe.ReadError}");
			}
			if (Probe.bHasEmbeddedObb)
			{
				// bPackageDataInsideApk=True (for example Lyra): UAT writes no separate obb and copies it into the apk as assets/main.obb.png
				Result.AddInfo("Package output check: no separate obb; the game data is packaged inside {Apk} ({Entry})", ApkName, EmbeddedObbEntry);
			}
			else if (Probe.ReadError != null)
			{
				Result.AddFailure("Package output check: no non-empty main.<version>.{Package}.obb in {Dir} ({Empty} empty), and {Apk} could not be read to look for {Entry}: {Message}",
					Output.PackageName, Output.BuildDir, ObbFiles.Count, ApkName, EmbeddedObbEntry, Probe.ReadError);
			}
			else
			{
				Result.AddFailure("Package output check: no non-empty main.<version>.{Package}.obb in {Dir} ({Empty} empty), and {Apk} has no {Entry}",
					Output.PackageName, Output.BuildDir, ObbFiles.Count, ApkName, EmbeddedObbEntry);
			}

			return Result;
		}

		private static void RequireFile(PackageCheckResult Result, AndroidPackageOutput Output, string FileName)
		{
			if (Output.Files.ContainsKey(FileName))
			{
				Result.AddInfo("Package output check: found {File}", FileName);
			}
			else
			{
				Result.AddFailure("Package output check: {File} is missing from {Dir}", FileName, Output.BuildDir);
			}
		}

		internal static string StripAFSPrefix(string ApkFileName)
		{
			return ApkFileName.StartsWith(AFSApkPrefix, StringComparison.Ordinal) ? ApkFileName.Substring(AFSApkPrefix.Length) : ApkFileName;
		}

		/// <summary>
		/// True if the apk holds the game data itself (bPackageDataInsideApk), so no separate obb is expected
		/// </summary>
		private static EmbeddedObbProbe ProbeEmbeddedObb(string ApkPath)
		{
			try
			{
				using (ZipArchive Apk = ZipFile.OpenRead(ApkPath))
				{
					return new EmbeddedObbProbe(Apk.Entries.Any(Entry => string.Equals(Entry.FullName, EmbeddedObbEntry, StringComparison.OrdinalIgnoreCase) && Entry.Length > 0));
				}
			}
			catch (InvalidDataException Ex)
			{
				// Not a valid archive: a package problem
				return new EmbeddedObbProbe(false, Ex.Message);
			}
			catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
			{
				return new EmbeddedObbProbe(false, Ex.Message, true);
			}
		}
	}

	/// <summary>
	/// Removal check for Android: uninstalls the client's package with adb and checks pm no longer lists it
	/// </summary>
	internal class AndroidPackageRemovalCheck : IPackageRemovalCheck
	{
		/// <summary>adb uninstall and pm list finish in seconds; caps a wedged device instead of the 15-minute default (TargetDeviceAndroid.cs RunAdbDeviceCommand)</summary>
		private const int AdbTimeoutSeconds = 120;

		/// <summary>
		/// Uninstalls the client's package and checks pm no longer lists it. Raises <see cref="PackageVerifierException"/> when the client
		/// has no Android install.
		/// </summary>
		public PackageCheckResult RemoveAndVerify(IAppInstall ClientInstall)
		{
			if (ClientInstall is not AndroidAppInstall Install)
			{
				// The session that ran the client should hold its Android install: a harness problem, not a package one
				throw new PackageVerifierException(ClientInstall == null
					? "Package removal check: the session has no install for the client role"
					: $"Package removal check: the client install is not an Android install ({ClientInstall.GetType().Name})");
			}

			PackageCheckResult Result = new PackageCheckResult();

			IProcessResult UninstallResult = Install.AndroidDevice.RunAdbDeviceCommand($"uninstall {Install.AndroidPackageName}", bShouldLogCommand: true, TimeoutSec: AdbTimeoutSeconds);
			if (!EvaluateUninstall(Result, Install.AndroidPackageName, UninstallResult.ExitCode, UninstallResult.Output))
			{
				return Result;
			}

			IProcessResult ListResult = Install.AndroidDevice.RunAdbDeviceCommand("shell pm list packages", TimeoutSec: AdbTimeoutSeconds);
			EvaluatePackageList(Result, Install.AndroidPackageName, ListResult.ExitCode, ListResult.Output);
			return Result;
		}

		/// <summary>
		/// adb uninstall prints "Success" when pm removes the package and "Failure [&lt;reason&gt;]" when pm refuses; recent adb also exits
		/// non-zero on a refusal. A refusal, or a zero exit without "Success", is a package failure: returns false with a failure added.
		/// A non-zero exit with no pm answer (timeout, device offline, adb process lost) shows nothing about the package: raises
		/// <see cref="PackageVerifierException"/>, like <see cref="EvaluatePackageList"/>. The output is device output: the caller masks it.
		/// </summary>
		internal static bool EvaluateUninstall(PackageCheckResult Result, string PackageName, int ExitCode, string Output)
		{
			bool bPmRefused = Output != null && Output.Contains("Failure [", StringComparison.Ordinal);
			if (ExitCode != 0 && !bPmRefused)
			{
				throw new PackageVerifierException($"Package removal check: adb uninstall of {PackageName} got no answer from pm (adb exit code {ExitCode})");
			}
			if (bPmRefused || Output == null || !Output.Contains("Success", StringComparison.Ordinal))
			{
				Result.AddFailure("Uninstall of {Package} failed (adb exit code {Code}): {Output}", PackageName, ExitCode, (Output ?? "").Trim());
				return false;
			}
			return true;
		}

		/// <summary>
		/// pm prints one "package:&lt;name&gt;" line per installed package; the uninstalled package must not be one of them. When pm can't
		/// list them, the device or adb failed, which shows nothing about the package: raises <see cref="PackageVerifierException"/>.
		/// </summary>
		internal static void EvaluatePackageList(PackageCheckResult Result, string PackageName, int ExitCode, string Output)
		{
			if (ExitCode != 0)
			{
				throw new PackageVerifierException($"Package removal check: could not list packages to confirm {PackageName} was removed (adb exit code {ExitCode})");
			}

			string InstalledLine = "package:" + PackageName;
			bool bStillInstalled = (Output ?? "").Split('\n').Any(OutputLine => string.Equals(OutputLine.Trim(), InstalledLine, StringComparison.Ordinal));
			if (bStillInstalled)
			{
				Result.AddFailure("{Package} is still installed after uninstall", PackageName);
			}
			else
			{
				Result.AddInfo("Uninstalled {Package}; it is no longer listed by pm list packages", PackageName);
			}
		}
	}
}
