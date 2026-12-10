// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Win32;
using System.Runtime.Versioning;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public MSGaming functions exposed to UAT
	/// </summary>
	public static class MSGamingExports
	{
		#region custom install actions

		/// Type of custom install action
		public enum CustomInstallActionType
		{
			/// command for installing
			Install,
			/// command for repairing
			Repair,
			/// command for uninstalling
			Uninstall,
		};

#pragma warning disable CA1034 // Nested types should not be visible - preserve API of APIs exposed to UAT
#pragma warning disable CA1051 // @TODO ConfigValueParser.TryParseTyped only sets fields, so these stay fields until it can set properties
		/// a custom install action
		public struct CustomInstallAction
		{
			/// location to copy the custom installs to when staging
			private const string DefaultTargetRootFolder = "CustomInstall";

			/// name of the install action
			public string Name;

			/// source folder, relative to engine root
			public DirectoryReference SourceFolder;

			/// target folder, relative to targe root folder
			public string TargetFolder;

			/// a command to run and its arguments
			public struct InstallCommand
			{
				/// command to run
				public FileReference Command;

				/// arguments to pass to the given command
				public string Arguments;
			};

			/// the commands to run for each action
			public Dictionary<CustomInstallActionType, InstallCommand> Commands;

			/// read the given config key and return the actions
			public static IEnumerable<CustomInstallAction> GetFromConfig(ConfigHierarchy engineIni, string iniSection)
			{
				List<CustomInstallAction> customInstallActions = [];

				if (engineIni!.TryGetValuesGeneric(iniSection, "CustomInstallActions", out CustomInstallAction[]? customInstallActionsArray) && customInstallActionsArray != null)
				{
					// set the default target folder
					for (int i = 0; i < customInstallActionsArray.Length; i++)
					{
						if (String.IsNullOrEmpty(customInstallActionsArray[i].TargetFolder))
						{
							customInstallActionsArray[i].TargetFolder = customInstallActionsArray[i].Name;
						}
						else if (customInstallActionsArray[i].TargetFolder == ".")
						{
							customInstallActionsArray[i].TargetFolder = "";
						}
					}

					customInstallActions.AddRange(customInstallActionsArray);
				}

				// inject the GameInput dependency if requested
				if (engineIni.GetBool(iniSection, "bAlwaysIncludeGameInputDependency", out bool alwaysIncludeGameInputDependency) && alwaysIncludeGameInputDependency)
				{
					DirectoryReference gameInputRedistDir = DirectoryReference.Combine(UnrealBuildBase.Unreal.EngineDirectory, @"Extras\Redist\en-us\");
					FileReference gameInputRedist = FileReference.Combine(gameInputRedistDir, "GameInputRedist.msi");

					InstallCommand msiCommand = new()
					{
						Command = gameInputRedist,
						Arguments = ""
					};

					// The platform reruns a failed install action on every launch, and the MSI fails when a newer GameInput is
					// already installed, so suppress its UI rather than show the downgrade error each time
					InstallCommand silentMSICommand = new()
					{
						Command = gameInputRedist,
						Arguments = "/qn /norestart"
					};

					CustomInstallAction gameInputAction = new();
					gameInputAction.Name = "GameInput";
					gameInputAction.SourceFolder = gameInputRedistDir;
					gameInputAction.TargetFolder = "GameInput";
					gameInputAction.Commands = new()
					{
						{ CustomInstallActionType.Install, silentMSICommand },
						{ CustomInstallActionType.Uninstall, msiCommand },
						{ CustomInstallActionType.Repair, silentMSICommand }
					};

					customInstallActions.Add(gameInputAction);
				}

				return [.. customInstallActions];
			}

			/// the target root folder for staging custom install actions, relative to the package root
			public static string GetTargetRootFolder(ConfigHierarchy engineIni, string iniSection)
			{
				if (engineIni.TryGetValue(iniSection, "CustomInstallStagingRoot", out string? targetRootFolder ) && !String.IsNullOrEmpty(targetRootFolder))
				{
					return targetRootFolder;
				}
				else
				{
					return DefaultTargetRootFolder;
				}
			}
		}
#pragma warning restore CA1051
#pragma warning restore CA1034

		#endregion

		/// <summary>
		/// Determine whether Windows is in developer mode. PC GDK packages can't be sideloaded without it
		/// </summary>
		[SupportedOSPlatform("windows")]
		public static bool IsWindowsDeveloperMode()
		{
			try
			{
				// normal windows key
				using RegistryKey? key = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock");
				if (key != null && Convert.ToInt64(key.GetValue("AllowDevelopmentWithoutDevLicense", 0L)) != 0)
				{
					return true;
				}

				// group policy key
				using RegistryKey? groupKey = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Policies\Microsoft\Windows\Appx");
				if (groupKey != null && Convert.ToInt64(groupKey.GetValue("AllowDevelopmentWithoutDevLicense", 0L)) != 0)
				{
					return true;
				}
			}
			catch (Exception)
			{
			}

			return false;
		}

		/// <summary>
		/// Determine if the Microsoft.GamingServices package is installed.
		/// </summary>
		[SupportedOSPlatform("windows")]
		public static bool IsMSGamingRuntimeInstalled()
		{
			try
			{
				using RegistryKey? key = Registry.CurrentUser.OpenSubKey(@"SOFTWARE\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages");
				if (key != null)
				{
					return key.GetSubKeyNames().Any( x => x.StartsWith("Microsoft.GamingServices_", StringComparison.Ordinal));
				}
			}
			catch (Exception)
			{
			}
		
			return false;
		}

		/// <summary>
		/// Determine whether the local version of Windows can support GDK
		/// </summary>
		[SupportedOSPlatform("windows")]
		public static bool IsWindowsVersionSupported()
		{
			if (System.Environment.OSVersion.Version.Major < 10 || (System.Environment.OSVersion.Version.Major == 10 && System.Environment.OSVersion.Version.Build < 18362)) //https://en.wikipedia.org/wiki/Template:Windows_10_versions
			{
				return false;
			}

			return true;
		}
	}
}
