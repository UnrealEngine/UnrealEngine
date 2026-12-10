// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public GDK functions exposed to UAT
	/// </summary>
	public static class GDKExports
	{
		/// <summary>
		/// Returns the top-level root directory of the GameCore SDK, or null if the GDK is not installed
		/// </summary>
		public static DirectoryReference? GetGSDKRootDirectory()
		{
			return GetGDKDirectoryFromEnvironment("GameDK");
		}

		/// <summary>
		/// Returns the root directory for the current version of the GameCore SDK, or null if the GDK is not installed
		/// </summary>
		public static DirectoryReference? GetCurrentGSDKDirectory()
		{
			DirectoryReference? gameDKCoreLatest = GetGDKDirectoryFromEnvironment("GameDKCoreLatest");
			if (FavorModernFolderStructure && gameDKCoreLatest != null)
			{
				return gameDKCoreLatest;
			}

			return GetGDKDirectoryFromEnvironment("GameDKLatest") ?? gameDKCoreLatest;
		}

		/// <summary>
		/// String version of <see cref="GetGSDKRootDirectory"/> for Build.cs files and UAT. Empty if the GDK is not installed
		/// </summary>
		public static string GetGSDKRoot()
		{
			return GetGSDKRootDirectory()?.FullName ?? "";
		}

		/// <summary>
		/// String version of <see cref="GetCurrentGSDKDirectory"/> for Build.cs files and UAT. Empty if the GDK is not installed
		/// </summary>
		public static string GetCurrentGSDKDir()
		{
			return GetCurrentGSDKDirectory()?.FullName ?? "";
		}

		/// <summary>
		/// Returns whether the current GRDK version is a valid supported version
		/// </summary>
		/// <returns></returns>
		public static bool IsGRDKEditionValid()
		{
			return s_gdkVersionValid.Value;
		}

		/// <summary>
		/// Returns whether the current GDK uses the legacy folder structure (pre-October 2025)
		/// </summary>
		/// <returns></returns>
		public static bool IsLegacyFolderStructure()
		{
			return s_gdkLegacyFolderStructure.Value;
		}

		/// <summary>
		/// Returns the SDK binaries directory
		/// </summary>
		public static string GetSDKBinariesFolder()
		{
			string gdkBinDirectory = Path.Combine(GetGSDKRoot(), "bin\\");
			return gdkBinDirectory;
		}

		/// <summary>
		/// Returns the directory where GDK Extension SDKs are located. Only returns valid paths for SDKs using the legacy folder structure (pre-October 2025)
		/// </summary>
		/// <param name="extensionName"></param>
		/// <param name="isForRedist"></param>
		/// <returns></returns>
		public static string GetExtensionDirectory(string extensionName, bool isForRedist = false)
		{
			if (IsGRDKEditionValid())
			{
				string baseGDKExtensionPath = Path.Combine(GetCurrentGSDKDir(), "GRDK", "ExtensionLibraries");

				if (GetGDKVersionNumber() >= 241000)
				{
					if (isForRedist)
					{
						return Path.Combine(baseGDKExtensionPath, extensionName, "Redist", "x64");
					}
					else
					{
						return Path.Combine(baseGDKExtensionPath, extensionName);
					}
				}
				else
				{
					return Path.Combine(baseGDKExtensionPath, extensionName, isForRedist ? "Redist" : "DesignTime", "CommonConfiguration", "Neutral");
				}
			}
			else
			{
				return "";
			}
		}

		/// <summary>
		/// Returns the installed version of the GDK
		/// </summary>
		/// <returns></returns>
		public static string? GetSDKVersion()
		{
			return GetCurrentGSDKDirectory()?.GetDirectoryName();
		}

		/// <summary>
		/// Returns the installed version number of the GDK
		/// </summary>
		/// <returns></returns>
		public static int? GetGDKVersionNumber()
		{
			string? gdkVersion = GetSDKVersion();
			if (gdkVersion != null && Int32.TryParse(gdkVersion, out int gdkVersionInt))
			{
				return gdkVersionInt;
			}

			return null;
		}

		/// <summary>
		/// Returns whether the GDK supports MSIXVC2 for the given platform
		/// </summary>
		public static bool IsMSIXVC2Supported(UnrealTargetPlatform platform)
		{
			// MSIXVC2 packaging is only from April 2026 GDK onwards, only on Windows
			return platform.IsInGroup(UnrealPlatformGroup.Windows) && GetGDKVersionNumber() >= 260400;
		}

		/// <summary>
		/// Returns whether the installed GDK is in the MSIXVC2 preview window (April 2026 - September 2026), where MSIXVC2
		/// tooling is split into separate makepkg2.exe/PackageUtil2.exe binaries alongside the regular makepkg.exe/PackageUtil.exe.
		/// From October 2026 GDK onwards, this functionality is merged back into the standard tool names.
		/// </summary>
		public static bool IsMSIXVC2Preview()
		{
			int edition = GetGDKVersionNumber() ?? 0;
			return edition >= 260400 && edition < 261000;
		}

		/// <summary>
		/// Returns whether the GDK supports the given architecture
		/// </summary>
		public static bool IsArchitectureSupported(UnrealArch arch)
		{
			// X64 always supported
			if (arch == UnrealArch.X64 || arch == UnrealArch.Arm64ec)
			{
				return true;
			}

			// Native ARM64 runtime is only supported in the April 2026 GDK onwards, with the modern folder structure
			if (arch == UnrealArch.Arm64 && GetGDKVersionNumber() >= 260400 && !IsLegacyFolderStructure())
			{
				return true;
			}

			return false;
		}

		/// <summary>
		/// (Experimental and unsupported) Modifies the given target rules so that it will produce a build that is compatible with PC GDK. Expected for Win64 TargetInfo only.
		///
		/// If using bUseCustomConfig=true, it is necessary to add the following entries to {project dir}/Config/Windows/Custom/MSGameStore/WindowsEngine.ini
		/// Otherwise, when bUseCustomConfig=false, add these to {project dir}/Config/Windows/WindowsEngine.ini
		/// 
		/// <code>
		/// ; (required) this is required to make BuildCookRun generate, deploy and launch msixvc packages
		/// [/Script/WindowsTargetPlatform.WindowsTargetSettings]
		/// CustomDeployment=MSGameStore
		/// 
		/// ; (recommended) add this if you are expecting to do intelligent delivery and use on-demand chunks etc
		/// [StreamingInstall]
		/// DefaultProviderName=GDKPackageChunkInstall
		/// 
		/// ; (recommended) add this if you are planning on using Xbox cross-platform save games
		/// [PlatformFeatures]
		/// SaveGameSystemModule=GDKSaveGameSystem
		/// 
		/// ; (optional) set this if you are using EOSSDK
		/// [/Script/MSGamingSupport.MSGamingSettings]
		/// +AllowedMissingSymbolFiles="EOSSDK-Win64-Shipping.DLL"	
		///		
		/// ; (optional) set this if you use bWithOSS=true
		/// [OnlineSubsystem]
		/// DefaultPlatformService=GDK
		/// 
		/// ; (optional) only need the following sections if you use bWithPlayFab=true
		/// [/Script/Engine.Engine]
		/// !NetDriverDefinitions=ClearArray
		/// +NetDriverDefinitions=(DefName="GameNetDriver",DriverClassName="/Script/PlayFabParty.PlayFabPartyNetDriver",DriverClassNameFallback="/Script/PlayFabParty.PlayFabPartyNetDriver")
		/// +NetDriverDefinitions=(DefName="BeaconNetDriver",DriverClassName="/Script/PlayFabParty.PlayFabPartyNetDriver",DriverClassNameFallback="/Script/PlayFabParty.PlayFabPartyNetDriver")
		/// +NetDriverDefinitions=(DefName="DemoNetDriver",DriverClassName="/Script/Engine.DemoNetDriver",DriverClassNameFallback="/Script/Engine.DemoNetDriver")
		/// [PlayFab]
		/// AppId={Your Hex PlayFab Title ID String Here}
		/// </code>
		///
		///
		/// If using bUseCustomConfig=true, it is necessary to add the following entries to {project dir}/Config/Windows/Custom/MSGameStore/WindowsGame.ini:
		/// Othewreise, when bUseCustomConfig=false, add these to {project dir}/Config/Windows/WindowsGame.ini
		/// <code>
		/// ; (required) this is necessary to stage the game for Win64 because GDK is a restricted platform folder
		/// [Staging]
		/// +RemapDirectories=(From="Engine/Platforms/GDK", To="Engine")
		/// +RemapDirectories=(From="{project dir}/Platforms/GDK", To="{project dir}")
		/// </code>
		///
		/// </summary>
		/// <param name="targetRules"></param>
		/// <param name="target"></param>
		/// <param name="useCustomConfig">Whether you have put all MSGameStore config settings in Config/Custom/MSGameStore/*.ini - typically done with a custom MSG build target MyGameMSGTarget : MyGameTarget </param>
		/// <param name="withOSS">Whether to include the OnlineSubsystemGDK plugin. Requires additional config settings</param>
		/// <param name="withPlayFab">Whether to include the PlayFab plugin. Requires additional config settings</param>
		/// <param name="withXCurl">Whether to use XCurl instead of libCurl</param>
		public static void MakeMSGamingRuntimeTarget(TargetRules targetRules, TargetInfo target, bool useCustomConfig = true, bool withOSS = true, bool withPlayFab = false, bool withXCurl = false)
		{
			if (target.Platform == UnrealTargetPlatform.Win64)
			{
				// Add override directory for Microsoft Game Store config files. This allows you to keep the MSGameStore specific configuration separate (such as DefaultPlatformService for OSS etc)
				if (useCustomConfig)
				{
					targetRules.BuildEnvironment = TargetBuildEnvironment.Unique;
					targetRules.CustomConfig = "MSGameStore";
				}

				// Add override for the toolchain. The main purpose of this is to enable automatic MicrosoftGame.config generation when F5 debugging in Visual Studio
				targetRules.ToolChainName = "MSGamingToolChain";

				// Configure the platform for GDK
				targetRules.WindowsPlatform.WindowsSdkVersion = "10.0.19041.0";   // GRDK requires a minimum of this windows sdk version
				targetRules.WindowsPlatform.bUseBundledDbgHelp = false;           // not necessary as Win 10 minimum version is at least 1903
				//TargetRules.WindowsPlatform.TargetWindowsVersion = 0x0A00;      // GDK only runs on Win 10 (@todo: Not enabling this at the moment due to compile issues with WindowsMemoryTrace.cpp & VirtualAlloc2 bugs

				targetRules.GlobalDefinitions.Add("WINDOWS_USE_WER=1");           // this will mean that exceptions are caught by Windows Error Reporting and crash callstacks uploaded to Partner Center
				targetRules.GlobalDefinitions.Add("_GAMING_DESKTOP");             // this isn't checked in many places, so it's probably not necessary

				targetRules.EnablePlugins.Add("MSGamingRuntime");                 // this includes all of the required GDK runtime modules

				if (withPlayFab)
				{
					targetRules.EnablePlugins.Add("PlayFabParty");
				}
				if (withOSS)
				{
					targetRules.EnablePlugins.Add("OnlineSubsystemGDK");
				}
				if (withXCurl)
				{
					targetRules.WindowsPlatform.bUseXCurl = true;				
				}
			}
		}

		private const bool FavorModernFolderStructure = true; // choose whether to use the modern folder structure if we find it

		private static readonly ConcurrentDictionary<string, DirectoryReference> s_gdkDirectoryCache = new(StringComparer.Ordinal);

		private static readonly Lazy<bool> s_gdkLegacyFolderStructure = new(() =>
		{
			DirectoryReference? gameDKCoreLatest = GetGDKDirectoryFromEnvironment("GameDKCoreLatest");
			DirectoryReference? gameDKLatest = GetGDKDirectoryFromEnvironment("GameDKLatest");
			if (gameDKCoreLatest == null && gameDKLatest == null)
			{
				return true;
			}

			// GDKs from October 2025 can ship both layouts side by side. Detect the modern layout from either variable,
			// since an inherited environment (e.g. a GDK command prompt or a manual SDK setup) may only set GameDKLatest
			// while AutoSDK sets both - otherwise the same SDK resolves to different layouts depending on how UBT is launched.
			bool hasModernFolderStructure = HasSubDirectory(gameDKCoreLatest, "windows") || HasSubDirectory(gameDKLatest, "windows");
			if (hasModernFolderStructure && FavorModernFolderStructure)
			{
				return false;
			}

			return HasSubDirectory(gameDKLatest, "GRDK");
		});

		private static readonly Lazy<bool> s_gdkVersionValid = new(() =>
		{
			int? gdkEdition = GetGDKVersionNumber();
			if (gdkEdition == null)
			{
				return false;
			}

			// the first Microsoft platform SDK with a configured GDK version range decides
			foreach (UnrealTargetPlatform platform in UnrealTargetPlatform.GetValidPlatforms().Where(x => x.IsInGroup(UnrealPlatformGroup.Microsoft)))
			{
				UEBuildPlatformSDK? platformSDK = UEBuildPlatformSDK.GetSDKForPlatform(platform.ToString());
				if (platformSDK != null &&
					Int32.TryParse(platformSDK.GetVersionFromConfig("MinGDKVersion"), out int minGDKEdition) &&
					Int32.TryParse(platformSDK.GetVersionFromConfig("MaxGDKVersion"), out int maxGDKEdition))
				{
					return gdkEdition >= minGDKEdition && gdkEdition <= maxGDKEdition;
				}
			}

			return false;
		});

		/// <summary>
		/// Reads a GDK directory from the environment, normalized to the on-disk case (including the drive letter).
		/// AutoSDK's setup.bat writes paths via %~dp0 (e.g. "C:\") while an inherited environment may use "c:\",
		/// and that difference alone would otherwise change every generated .rsp file.
		/// Cached per raw value, since SDK setup may change these variables during the run.
		/// </summary>
		private static DirectoryReference? GetGDKDirectoryFromEnvironment(string variableName)
		{
			string? value = Environment.GetEnvironmentVariable(variableName);
			if (String.IsNullOrWhiteSpace(value))
			{
				return null;
			}
			return s_gdkDirectoryCache.GetOrAdd(value, static x => DirectoryReference.FindCorrectCase(new DirectoryReference(x)));
		}

		private static bool HasSubDirectory(DirectoryReference? directory, string name)
		{
			return directory != null && DirectoryItem.GetItemByDirectoryReference(DirectoryReference.Combine(directory, name)).Exists;
		}
	}
}
