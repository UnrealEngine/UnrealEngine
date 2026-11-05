// Copyright Epic Games, Inc. All Rights Reserved.

// The Emscripten SDK for Wasm. The installed version comes from
// <emsdk>/upstream/emscripten/emscripten-version.txt; the valid range is Engine/Platforms/Wasm/Config/Wasm_SDK.json.
// No machine path. The emsdk root is WASM_EMSDK_ROOT, else EMSDK, else the AutoSDK folder
// $(UE_SDKS_ROOT)/Host<OS>/Wasm/<MainVersion>; when none holds an emsdk, the SDK is invalid and UBT says how to get one.
// Two AutoSDK layouts are accepted: the emsdk is the version folder itself, or the emsdk is its Emscripten subfolder.
// When the version folder has a setup hook (setup.bat/setup.sh) and no emsdk is named by WASM_EMSDK_ROOT or EMSDK, the
// standard AutoSDK flow runs the hook and loads the OutputEnvVars.txt it writes (WASM_EMSDK_ROOT or EMSDK); without a hook
// the folder is probed directly, the version folder first, then the Emscripten subfolder.

using System;
using System.IO;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class WasmPlatformSDK : UEBuildPlatformSDK
	{
		public WasmPlatformSDK(ILogger Logger)
			: base(Logger)
		{
		}

		/// <summary>
		/// The emsdk folder (holds upstream/, node/, python/ and .emscripten)
		/// </summary>
		public static DirectoryReference GetEmsdkRoot()
		{
			string Source = "WASM_EMSDK_ROOT";
			string? Root = Environment.GetEnvironmentVariable("WASM_EMSDK_ROOT");
			if (String.IsNullOrWhiteSpace(Root))
			{
				Source = "EMSDK";
				Root = Environment.GetEnvironmentVariable("EMSDK");
			}
			if (String.IsNullOrWhiteSpace(Root))
			{
				Source = "AutoSDK folder";
				Root = GetAutoSdkEmsdkRoot();
			}
			DirectoryReference Result = new DirectoryReference(String.IsNullOrWhiteSpace(Root) ? Path.Combine(Unreal.EngineDirectory.FullName, "Platforms", "Wasm", "NoEmsdk") : Root.Trim());
			LogEmsdkRootOnce(Result, String.IsNullOrWhiteSpace(Root) ? "none found" : Source);
			return Result;
		}

		/// <summary>The emscripten version Wasm_SDK.json names as MainVersion (the AutoSDK folder name)</summary>
		const string AutoSdkVersion = "6.0.10";

		/// <summary>The subfolder that holds the emsdk in the AutoSDK layout with a setup hook beside the emsdk</summary>
		const string AutoSdkEmsdkSubfolder = "Emscripten";

		/// <summary>
		/// $(UE_SDKS_ROOT)/HostWin64/Wasm/(version) (or HostLinux/HostMac), or null when UE_SDKS_ROOT is not set
		/// </summary>
		static string? GetAutoSdkVersionDir()
		{
			string? SdksRoot = Environment.GetEnvironmentVariable(SDKRootEnvVar);
			if (String.IsNullOrWhiteSpace(SdksRoot))
			{
				return null;
			}
			string Host = OperatingSystem.IsWindows() ? "HostWin64" : (OperatingSystem.IsMacOS() ? "HostMac" : "HostLinux");
			return Path.Combine(SdksRoot.Trim(), Host, "Wasm", AutoSdkVersion);
		}

		/// <summary>
		/// The emsdk in the AutoSDK version folder, else null. The version folder itself is preferred when it holds an emsdk;
		/// otherwise its Emscripten subfolder.
		/// </summary>
		static string? GetAutoSdkEmsdkRoot()
		{
			string? VersionDir = GetAutoSdkVersionDir();
			if (VersionDir == null)
			{
				return null;
			}
			if (File.Exists(Path.Combine(VersionDir, ".emscripten")))
			{
				return VersionDir;
			}
			string SubfolderDir = Path.Combine(VersionDir, AutoSdkEmsdkSubfolder);
			return File.Exists(Path.Combine(SubfolderDir, ".emscripten")) ? SubfolderDir : null;
		}

		/// <summary>
		/// True when the AutoSDK version folder has the setup hook the AutoSDK system runs (setup.bat on Windows, setup.sh elsewhere)
		/// </summary>
		static bool AutoSdkHasSetupHook()
		{
			string? VersionDir = GetAutoSdkVersionDir();
			return VersionDir != null && File.Exists(Path.Combine(VersionDir, OperatingSystem.IsWindows() ? "setup.bat" : "setup.sh"));
		}

		/// <summary>
		/// True when the AutoSDK emsdk is present but its emscripten cache (EM_CACHE, else upstream/emscripten/cache) has no
		/// installed sysroot. The cache is not part of the AutoSDK files, so it can be missing while the install record says installed.
		/// </summary>
		static bool AutoSdkSysrootMissing()
		{
			string? Root = GetAutoSdkEmsdkRoot();
			if (Root == null)
			{
				return false;
			}
			string? CacheDir = Environment.GetEnvironmentVariable("EM_CACHE");
			CacheDir = String.IsNullOrWhiteSpace(CacheDir) ? Path.Combine(Root, "upstream", "emscripten", "cache") : CacheDir.Trim();
			return !File.Exists(Path.Combine(CacheDir, "sysroot_install.stamp"))
				|| !File.Exists(Path.Combine(CacheDir, "sysroot", "include", "emscripten", "emscripten.h"));
		}

		/// <summary>
		/// Which AutoSDK layout a root is: the version folder itself, its Emscripten subfolder, or not an AutoSDK folder
		/// </summary>
		static string DescribeAutoSdkLayout(DirectoryReference Root)
		{
			string? VersionDir = GetAutoSdkVersionDir();
			if (VersionDir != null)
			{
				DirectoryReference Version = new DirectoryReference(VersionDir);
				if (Root == Version)
				{
					return "AutoSDK layout: emsdk in the version folder";
				}
				if (Root == DirectoryReference.Combine(Version, AutoSdkEmsdkSubfolder))
				{
					return $"AutoSDK layout: emsdk in the {AutoSdkEmsdkSubfolder} subfolder";
				}
			}
			return "not an AutoSDK folder";
		}

		static string? LoggedEmsdkRoot;

		static void LogEmsdkRootOnce(DirectoryReference Root, string Source)
		{
			string Line = $"{Root.FullName} ({Source}; {DescribeAutoSdkLayout(Root)})";
			if (LoggedEmsdkRoot != Line)
			{
				LoggedEmsdkRoot = Line;
				Log.Logger.LogDebug("Wasm emsdk: {Line}", Line);
			}
		}

		/// <summary>
		/// How to get the emsdk, for UBT's error when the SDK is invalid
		/// </summary>
		public static string GetInstallHint()
		{
			return $"Wasm needs emscripten {AutoSdkVersion} (emsdk). Set WASM_EMSDK_ROOT (or EMSDK) to an emsdk folder with "
				+ $"'emsdk install {AutoSdkVersion}' and 'emsdk activate {AutoSdkVersion}' done, or place it at "
				+ $"$(UE_SDKS_ROOT)/HostWin64/Wasm/{AutoSdkVersion} (or its {AutoSdkEmsdkSubfolder} subfolder). Looked at: {GetEmsdkRoot()}";
		}

		public static DirectoryReference GetEmscriptenDir() => DirectoryReference.Combine(GetEmsdkRoot(), "upstream", "emscripten");
		public static DirectoryReference GetLlvmBinDir() => DirectoryReference.Combine(GetEmsdkRoot(), "upstream", "bin");

		/// <summary>
		/// The folder of the first subfolder of emsdk/node or emsdk/python (the emsdk installs one version of each)
		/// </summary>
		public static DirectoryReference? GetBundledToolDir(string Kind)
		{
			DirectoryReference Parent = DirectoryReference.Combine(GetEmsdkRoot(), Kind);
			if (!DirectoryReference.Exists(Parent))
			{
				return null;
			}
			foreach (DirectoryReference Child in DirectoryReference.EnumerateDirectories(Parent))
			{
				return Child;
			}
			return null;
		}

		/// <summary>
		/// The Python for em++ and embuilder: the emsdk's own, else the engine's unless EMSDK_PYTHON is set (emscripten needs Python
		/// 3.10 or later, which python3 from PATH may not be). Null leaves EMSDK_PYTHON as it is.
		/// </summary>
		public static FileReference? GetPythonExe()
		{
			DirectoryReference? Bundled = GetBundledToolDir("python");
			if (Bundled != null)
			{
				// Windows emsdk Python is <ver>/python.exe; Mac and Linux are <ver>/bin/python3
				FileReference BundledExe = FileReference.Combine(Bundled, "bin", "python3");
				return FileReference.Exists(BundledExe) ? BundledExe : FileReference.Combine(Bundled, OperatingSystem.IsWindows() ? "python.exe" : "python");
			}
			if (!String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("EMSDK_PYTHON")))
			{
				return null;
			}
			DirectoryReference EnginePython = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "ThirdParty", "Python3", OperatingSystem.IsWindows() ? "Win64" : (OperatingSystem.IsMacOS() ? "Mac" : "Linux"));
			FileReference EngineExe = OperatingSystem.IsWindows() ? FileReference.Combine(EnginePython, "python.exe") : FileReference.Combine(EnginePython, "bin", "python3");
			return FileReference.Exists(EngineExe) ? EngineExe : null;
		}

		protected override string? GetInstalledSDKVersion()
		{
			FileReference VersionFile = FileReference.Combine(GetEmscriptenDir(), "emscripten-version.txt");
			if (!FileReference.Exists(VersionFile))
			{
				return null;
			}
			return FileReference.ReadAllText(VersionFile).Trim().Trim('"');
		}

		public override bool TryConvertVersionToInt(string? StringValue, out ulong OutValue, string? Hint)
		{
			OutValue = 0;
			if (String.IsNullOrWhiteSpace(StringValue))
			{
				return false;
			}
			string[] Parts = StringValue.Trim().Trim('"').Split('.');
			if (Parts.Length < 3)
			{
				return false;
			}
			ulong Value = 0;
			foreach (string Part in new[] { Parts[0], Parts[1], Parts[2] })
			{
				if (!UInt64.TryParse(Part, out ulong Number))
				{
					return false;
				}
				Value = Value * 100 + Number;
			}
			OutValue = Value;
			return true;
		}

		/// <summary>
		/// True when the AutoSDK flow sets up the emsdk: the AutoSDK version folder has a setup hook and no emsdk is named by
		/// WASM_EMSDK_ROOT or EMSDK. Decided once, before the AutoSDK flow changes the environment. Otherwise (a local emsdk, or
		/// no hooked AutoSDK folder) the platform does not take part in the AutoSDK flow and writes nothing under UE_SDKS_ROOT.
		/// </summary>
		static readonly Lazy<bool> bUseAutoSdkHook = new Lazy<bool>(() =>
			String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("WASM_EMSDK_ROOT"))
			&& String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("EMSDK"))
			&& AutoSdkHasSetupHook());

		bool bCheckedAutoSdkSysroot = false;

		protected override bool PlatformSupportsAutoSDKs()
		{
			if (!bUseAutoSdkHook.Value)
			{
				return false;
			}
			// The AutoSDK flow asks this before it trusts the install record. Without a sysroot every compile fails, so drop
			// the record and the flow runs the setup hook again
			if (!bCheckedAutoSdkSysroot)
			{
				bCheckedAutoSdkSysroot = true;
				if (AutoSdkSysrootMissing())
				{
					Logger.LogInformation("Wasm: the emscripten cache has no sysroot; running the AutoSDK setup again");
					InvalidateCurrentlyInstalledAutoSDK();
				}
			}
			return true;
		}

		/// <summary>The setup hook only writes OutputEnvVars.txt; it needs no elevation</summary>
		protected override bool DoesHookRequireAdmin(SDKHookType Hook) => false;

		/// <summary>
		/// The setup hook runs embuilder, which takes its Python from the EMSDK_PYTHON the hook inherits from this process
		/// </summary>
		protected override bool RunAutoSDKHooks(string PlatformSDKRoot, string SdkVersionString, string AutoSDKLevel, SDKHookType Hook, bool bHookCanBeNonExistent = true)
		{
			FileReference? PythonExe = Hook == SDKHookType.Install ? GetPythonExe() : null;
			if (PythonExe == null)
			{
				return base.RunAutoSDKHooks(PlatformSDKRoot, SdkVersionString, AutoSDKLevel, Hook, bHookCanBeNonExistent);
			}
			string? PreviousPython = Environment.GetEnvironmentVariable("EMSDK_PYTHON");
			Environment.SetEnvironmentVariable("EMSDK_PYTHON", PythonExe.FullName);
			try
			{
				return base.RunAutoSDKHooks(PlatformSDKRoot, SdkVersionString, AutoSDKLevel, Hook, bHookCanBeNonExistent);
			}
			finally
			{
				Environment.SetEnvironmentVariable("EMSDK_PYTHON", PreviousPython);
			}
		}

		protected override SDKStatus HasRequiredManualSDKInternal()
		{
			// A hooked AutoSDK folder is set up by the AutoSDK flow, which exports WASM_EMSDK_ROOT or EMSDK;
			// until that has run, it does not count as a manual install
			if (bUseAutoSdkHook.Value
				&& String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("WASM_EMSDK_ROOT"))
				&& String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("EMSDK")))
			{
				return SDKStatus.Invalid;
			}

			string? Version = GetInstalledSDKVersion();
			bool bLauncherExists = File.Exists(Path.Combine(GetEmscriptenDir().FullName, OperatingSystem.IsWindows() ? "em++.exe" : "em++"))
				|| File.Exists(Path.Combine(GetEmscriptenDir().FullName, "em++.bat"));
			GetValidVersionRange(out string? MinVersion, out string? MaxVersion);
			bool bInRange = TryConvertVersionToInt(Version, out ulong Installed, null)
				&& (MinVersion == null || (TryConvertVersionToInt(MinVersion, out ulong Min, null) && Installed >= Min))
				&& (MaxVersion == null || (TryConvertVersionToInt(MaxVersion, out ulong Max, null) && Installed <= Max));
			if (!(bLauncherExists && bInRange))
			{
				Logger.LogDebug("{Hint} (installed version: {Version})", GetInstallHint(), Version ?? "none");
				return SDKStatus.Invalid;
			}
			return SDKStatus.Valid;
		}
	}
}
