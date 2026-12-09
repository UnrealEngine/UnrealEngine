// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// The Emscripten SDK. The emsdk root is WASM_EMSDK_ROOT, else EMSDK; the installed version is
	/// upstream/emscripten/emscripten-version.txt, and the valid range is Config/Wasm_SDK.json.
	/// </summary>
	internal class WasmPlatformSDK : UEBuildPlatformSDK
	{
		public WasmPlatformSDK(ILogger logger)
			: base(logger)
		{
		}

		static string ExeSuffix => OperatingSystem.IsWindows() ? ".exe" : "";

		/// <summary>
		/// The emsdk folder (holds upstream/, node/, python/ and .emscripten)
		/// </summary>
		public static DirectoryReference GetEmsdkRoot()
		{
			string? root = Environment.GetEnvironmentVariable("WASM_EMSDK_ROOT");
			if (String.IsNullOrWhiteSpace(root))
			{
				root = Environment.GetEnvironmentVariable("EMSDK");
			}
			return String.IsNullOrWhiteSpace(root)
				? DirectoryReference.Combine(Unreal.EngineDirectory, "Platforms", "Wasm", "NoEmsdk")
				: new DirectoryReference(root.Trim().Trim('"'));
		}

		public static DirectoryReference GetEmscriptenDir() => DirectoryReference.Combine(GetEmsdkRoot(), "upstream", "emscripten");

		public static DirectoryReference GetLlvmBinDir() => DirectoryReference.Combine(GetEmsdkRoot(), "upstream", "bin");

		/// <summary>
		/// em++, as an executable launcher (emscripten 4.0.15 and later) or a batch file
		/// </summary>
		public static FileReference GetEmxx()
		{
			FileReference exe = FileReference.Combine(GetEmscriptenDir(), "em++" + ExeSuffix);
			return FileReference.Exists(exe) ? exe : FileReference.Combine(GetEmscriptenDir(), "em++.bat");
		}

		/// <summary>
		/// embuilder, as an executable launcher, a shell script or a batch file
		/// </summary>
		public static FileReference GetEmbuilder()
		{
			FileReference exe = FileReference.Combine(GetEmscriptenDir(), "embuilder" + ExeSuffix);
			return FileReference.Exists(exe) ? exe : FileReference.Combine(GetEmscriptenDir(), "embuilder.bat");
		}

		/// <summary>
		/// How to get the emsdk, for errors when it is missing
		/// </summary>
		public static string GetInstallHint()
		{
			string version = UEBuildPlatformSDK.GetSDKForPlatform(UnrealTargetPlatform.Wasm.ToString())?.GetMainVersion() ?? "(Wasm_SDK.json MainVersion)";
			return $"Wasm needs emscripten {version}. Run 'emsdk install {version}' and 'emsdk activate {version}', then set EMSDK or WASM_EMSDK_ROOT to that emsdk folder. Looked at: {GetEmsdkRoot()}";
		}

		/// <summary>
		/// The first subfolder of emsdk/node or emsdk/python (the emsdk installs one version of each)
		/// </summary>
		public static DirectoryReference? GetBundledToolDir(string kind)
		{
			DirectoryReference parent = DirectoryReference.Combine(GetEmsdkRoot(), kind);
			return DirectoryReference.Exists(parent) ? DirectoryReference.EnumerateDirectories(parent).FirstOrDefault() : null;
		}

		/// <summary>
		/// The emsdk's own Python
		/// </summary>
		public static FileReference? GetPythonExe()
		{
			DirectoryReference? bundled = GetBundledToolDir("python");
			if (bundled == null)
			{
				return null;
			}
			FileReference bundledExe = FileReference.Combine(bundled, "bin", "python3");
			return FileReference.Exists(bundledExe) ? bundledExe : FileReference.Combine(bundled, OperatingSystem.IsWindows() ? "python.exe" : "python");
		}

		/// <summary>
		/// The emsdk's own Node
		/// </summary>
		public static FileReference? GetNodeExe()
		{
			DirectoryReference? node = GetBundledToolDir("node");
			if (node == null)
			{
				return null;
			}
			FileReference nodeExe = FileReference.Combine(node, "bin", "node" + ExeSuffix);
			return FileReference.Exists(nodeExe) ? nodeExe : FileReference.Combine(node, "node" + ExeSuffix);
		}

		public static List<string> GetSystemIncludePaths() =>
		[
			DirectoryReference.Combine(GetEmscriptenDir(), "cache", "sysroot", "include").FullName
		];

		protected override string? GetInstalledSDKVersion()
		{
			FileReference versionFile = FileReference.Combine(GetEmscriptenDir(), "emscripten-version.txt");
			return FileReference.Exists(versionFile) ? FileReference.ReadAllText(versionFile).Trim().Trim('"') : null;
		}

		/// <inheritdoc/>
		public override bool TryConvertVersionToInt(string? stringValue, out ulong outValue, string? hint = null)
		{
			outValue = 0;
			if (String.IsNullOrWhiteSpace(stringValue))
			{
				return false;
			}
			string[] parts = stringValue.Trim().Trim('"').Split('.');
			if (parts.Length < 3)
			{
				return false;
			}
			ulong value = 0;
			foreach (string part in parts.Take(3))
			{
				if (!UInt64.TryParse(part, out ulong number))
				{
					return false;
				}
				value = value * 100 + number;
			}
			outValue = value;
			return true;
		}

		protected override bool PlatformSupportsAutoSDKs() => false;

		protected override SDKStatus HasRequiredManualSDKInternal()
		{
			string? version = GetInstalledSDKVersion();
			GetValidVersionRange(out string? minVersion, out string? maxVersion);
			bool inRange = TryConvertVersionToInt(version, out ulong installed)
				&& (minVersion == null || (TryConvertVersionToInt(minVersion, out ulong min) && installed >= min))
				&& (maxVersion == null || (TryConvertVersionToInt(maxVersion, out ulong max) && installed <= max));
			if (!FileReference.Exists(GetEmxx()) || !inRange)
			{
				Logger.LogDebug("{Hint} (installed version: {Version})", GetInstallHint(), version ?? "none");
				return SDKStatus.Invalid;
			}
			return SDKStatus.Valid;
		}
	}
}
