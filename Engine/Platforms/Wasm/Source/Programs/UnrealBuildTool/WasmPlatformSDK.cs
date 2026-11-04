// Copyright Epic Games, Inc. All Rights Reserved.

// w161 (Docs/Plans/browser-port.md P1.1): the Emscripten SDK for Wasm. The installed version comes from
// <emsdk>/upstream/emscripten/emscripten-version.txt; the valid range is Engine/Platforms/Wasm/Config/Wasm_SDK.json.
// UE 5.9 WEB-6: no machine path. The emsdk root is WASM_EMSDK_ROOT, else EMSDK, else the AutoSDK layout
// $(UE_SDKS_ROOT)/HostWin64/Wasm/<MainVersion>; when none holds an emsdk, the SDK is invalid and UBT says how to get one.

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
			string? Root = Environment.GetEnvironmentVariable("WASM_EMSDK_ROOT");
			if (String.IsNullOrWhiteSpace(Root))
			{
				Root = Environment.GetEnvironmentVariable("EMSDK");
			}
			if (String.IsNullOrWhiteSpace(Root))
			{
				Root = GetAutoSdkEmsdkRoot();
			}
			return new DirectoryReference(String.IsNullOrWhiteSpace(Root) ? Path.Combine(Unreal.EngineDirectory.FullName, "Platforms", "Wasm", "NoEmsdk") : Root.Trim());
		}

		/// <summary>The emscripten version Wasm_SDK.json names as MainVersion (the AutoSDK folder name)</summary>
		const string AutoSdkVersion = "6.0.10";

		/// <summary>
		/// $(UE_SDKS_ROOT)/HostWin64/Wasm/(version) (or HostLinux/HostMac) when it holds an emsdk, else null
		/// </summary>
		static string? GetAutoSdkEmsdkRoot()
		{
			string? SdksRoot = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
			if (String.IsNullOrWhiteSpace(SdksRoot))
			{
				return null;
			}
			string Host = OperatingSystem.IsWindows() ? "HostWin64" : (OperatingSystem.IsMacOS() ? "HostMac" : "HostLinux");
			string Candidate = Path.Combine(SdksRoot.Trim(), Host, "Wasm", AutoSdkVersion);
			return File.Exists(Path.Combine(Candidate, ".emscripten")) ? Candidate : null;
		}

		/// <summary>
		/// How to get the emsdk, for UBT's error when the SDK is invalid
		/// </summary>
		public static string GetInstallHint()
		{
			return $"Wasm needs emscripten {AutoSdkVersion} (emsdk). Set WASM_EMSDK_ROOT (or EMSDK) to an emsdk folder with "
				+ $"'emsdk install {AutoSdkVersion}' and 'emsdk activate {AutoSdkVersion}' done, or place it at "
				+ $"$(UE_SDKS_ROOT)/HostWin64/Wasm/{AutoSdkVersion}. Looked at: {GetEmsdkRoot()}";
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

		protected override bool PlatformSupportsAutoSDKs() => false;

		protected override SDKStatus HasRequiredManualSDKInternal()
		{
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
