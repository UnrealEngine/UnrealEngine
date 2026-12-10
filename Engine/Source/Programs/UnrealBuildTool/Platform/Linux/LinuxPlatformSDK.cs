// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	internal partial class LinuxPlatformSDK : UEBuildPlatformSDK
	{
		public LinuxPlatformSDK(ILogger logger)
			: base(logger)
		{
		}

		protected override string? GetInstalledSDKVersion()
		{
			// @todo turnkey: ForceUseSystemCompiler() returns true, we should probably run system clang -V or similar to get version

			DirectoryReference? sdkDir = GetSDKLocation();
			if (sdkDir == null)
			{
				return null;
			}

			FileReference versionFile = FileReference.Combine(sdkDir, SDKVersionFileName());

			if (!FileReference.Exists(versionFile))
			{
				// ErrorMessage = "Cannot use an old toolchain (missing " + PlatformSDK.SDKVersionFileName() + " file, assuming version earlier than v11)";
				return null;
			}

			StreamReader sdkVersionFile = new(versionFile.FullName);
			string? sdkVersionString = sdkVersionFile.ReadLine();
			sdkVersionFile.Close();

			return sdkVersionString;
		}

		public override bool TryConvertVersionToInt(string? stringValue, out ulong outValue, string? hint)
		{
			if (stringValue != null)
			{
				// if it doesnt start with a v (for an SDK version), assume its a valid version
				// which will be used for devices. If a messed up toolchain ends up not having a v<num>
				// 1 will be an invalid range number to pass which will fail the SDK range check
				if (stringValue[0] != 'v')
				{
					outValue = 1;
					return true;
				}

				// Example: v11_clang-5.0.0-centos7
				string fullVersionPattern = @"^v([0-9]+)_.*$";
				Match result = Regex.Match(stringValue, fullVersionPattern);
				if (result.Success)
				{
					return UInt64.TryParse(result.Groups[1].Value, out outValue);
				}
			}

			outValue = 0;
			return false;
		}

		protected override bool PlatformSupportsAutoSDKs()
		{
			return true;
		}

		protected override bool DoesHookRequireAdmin(SDKHookType hook)
		{
			return false;
		}

		/// <summary>
		/// Platform name (embeds architecture for now)
		/// </summary>
		private const string TargetPlatformName = "Linux_x64";

		/// <summary>
		/// Force using system compiler and error out if not possible
		/// </summary>
		private int _forceUseSystemCompiler = -1;

		/// <summary>
		/// Whether to compile with the verbose flag
		/// </summary>
		public bool VerboseCompiler = false;

		/// <summary>
		/// Whether to link with the verbose flag
		/// </summary>
		public bool VerboseLinker = false;

		/// <summary>
		/// Whether platform supports switching SDKs during runtime
		/// </summary>
		/// <returns>true if supports</returns>

		/// <summary>
		/// Returns a path to the internal SDK
		/// </summary>
		/// <returns>Valid path to the internal SDK, null otherwise</returns>
		public override string? GetInternalSDKPath()
		{
			string? sdkRoot = Environment.GetEnvironmentVariable(SDKRootEnvVar);
			if (!String.IsNullOrEmpty(sdkRoot))
			{
				string autoSDKPath = Path.Combine(sdkRoot, "Host" + BuildHostPlatform.Current.Platform, GetAutoSDKPlatformName(), GetAutoSDKDirectoryForMainVersion(), LinuxPlatform.DefaultHostArchitecture.LinuxName);
				if (DirectoryReference.Exists(new DirectoryReference(autoSDKPath)))
				{
					return autoSDKPath;
				}
			}

			string inTreeSDKPath = Path.Combine(LinuxPlatformSDK.GetInTreeSDKRoot().FullName, GetMainVersion(), LinuxPlatform.DefaultHostArchitecture.LinuxName);
			if (DirectoryReference.Exists(new DirectoryReference(inTreeSDKPath)))
			{
				return inTreeSDKPath;
			}

			return null;
		}

		protected override bool PreferAutoSDK()
		{
			// having LINUX_ROOT set (for legacy reasons or for convenience of cross-compiling certain third party libs) should not make UBT skip AutoSDKs
			return true;
		}

		public static string HaveLinuxDependenciesFile()
		{
			// This file must have no extension so that GitDeps considers it a binary dependency - it will only be pulled by the Setup script if Linux is enabled.
			return "HaveLinuxDependencies";
		}

		public static string SDKVersionFileName()
		{
			return "ToolchainVersion.txt";
		}

		/// <summary>
		/// Returns the in-tree root for the Linux Toolchain for this host platform.
		/// </summary>
		private static DirectoryReference GetInTreeSDKRoot()
		{
			return DirectoryReference.Combine(Unreal.RootDirectory, "Engine/Extras/ThirdPartyNotUE/SDKs", "Host" + BuildHostPlatform.Current.Platform, TargetPlatformName);
		}

		/// <summary>
		/// Whether a host can use its system sdk for this platform
		/// </summary>
		public virtual bool ForceUseSystemCompiler()
		{
			// by default tools chains don't parse arguments, but we want to be able to check the -bForceUseSystemCompiler flag.
			if (_forceUseSystemCompiler == -1)
			{
				_forceUseSystemCompiler = 0;
				string[] cmdLine = Environment.GetCommandLineArgs();

				foreach (string cmdLineArg in cmdLine)
				{
					if (cmdLineArg.Equals("-ForceUseSystemCompiler", StringComparison.OrdinalIgnoreCase))
					{
						_forceUseSystemCompiler = 1;
						break;
					}
				}
			}

			return _forceUseSystemCompiler == 1;
		}

		/// <summary>
		/// Returns the root SDK path for all architectures
		/// WARNING: Do not cache this value - it may be changed after sourcing OutputEnvVars.txt
		/// </summary>
		/// <returns>Valid SDK string</returns>
		public virtual DirectoryReference? GetSDKLocation()
		{
			// if new multi-arch toolchain is used, prefer it
			DirectoryReference? multiArchRoot = DirectoryReference.FromString(Environment.GetEnvironmentVariable("LINUX_MULTIARCH_ROOT"));

			if (multiArchRoot == null)
			{
				// check if in-tree SDK is available
				DirectoryReference inTreeSDKVersionRoot = GetInTreeSDKRoot();
				if (inTreeSDKVersionRoot != null)
				{
					DirectoryReference inTreeSDKVersionPath = DirectoryReference.Combine(inTreeSDKVersionRoot, GetMainVersion());
					if (DirectoryReference.Exists(inTreeSDKVersionPath))
					{
						multiArchRoot = inTreeSDKVersionPath;
					}
				}
			}
			return multiArchRoot;
		}

		/// <summary>
		/// Returns the SDK path for a specific architecture
		/// WARNING: Do not cache this value - it may be changed after sourcing OutputEnvVars.txt
		/// </summary>
		/// <returns>Valid SDK DirectoryReference</returns>
		public virtual DirectoryReference? GetBaseLinuxPathForArchitecture(UnrealArch architecture)
		{
			// if new multi-arch toolchain is used, prefer it
			DirectoryReference? multiArchRoot = GetSDKLocation();
			DirectoryReference? baseLinuxPath;

			if (multiArchRoot != null)
			{
				baseLinuxPath = DirectoryReference.Combine(multiArchRoot, architecture.LinuxName);
			}
			else
			{
				// use cross linux toolchain if LINUX_ROOT is specified
				baseLinuxPath = DirectoryReference.FromString(Environment.GetEnvironmentVariable("LINUX_ROOT"));
			}
			return baseLinuxPath;
		}

		/// <summary>
		/// Whether the path contains a valid clang version
		/// </summary>
		private static bool IsValidClangPath(DirectoryReference baseLinuxPath)
		{
			FileReference clangPath = FileReference.Combine(baseLinuxPath, @"bin", (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64) ? "clang++.exe" : "clang++");
			return FileReference.Exists(clangPath);
		}

		/// <summary>
		/// Whether the required external SDKs are installed for this platform
		/// </summary>
		protected override SDKStatus HasRequiredManualSDKInternal()
		{
			// FIXME: UBT should loop across all the architectures and compile for all the selected ones.

			// do not cache this value - it may be changed after sourcing OutputEnvVars.txt
			DirectoryReference? baseLinuxPath = GetBaseLinuxPathForArchitecture(LinuxPlatform.DefaultHostArchitecture);

			if (ForceUseSystemCompiler())
			{
				if (!String.IsNullOrEmpty(LinuxCommon.WhichClang(Logger)))
				{
					return SDKStatus.Valid;
				}
			}
			else if (baseLinuxPath != null)
			{
				// paths to our toolchains if BaseLinuxPath is specified
				if (IsValidClangPath(baseLinuxPath))
				{
					return SDKStatus.Valid;
				}
			}

			return SDKStatus.Invalid;
		}
	}
}
