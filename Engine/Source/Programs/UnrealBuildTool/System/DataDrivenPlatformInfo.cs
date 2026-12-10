// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	///  Class to manage looking up data driven platform information (loaded from .ini files instead of in code)
	/// </summary>
	public static class DataDrivenPlatformInfo
	{
#pragma warning disable CA1034 // Nested types should not be visible - preserve API of APIs exposed to UAT
		/// <summary>
		/// All data driven information about a platform
		/// </summary>
		public class ConfigDataDrivenPlatformInfo
		{
			/// <summary>
			/// Is the platform a confidential ("console-style") platform
			/// </summary>
			public bool IsConfidential { get; set; } = false;

			/// <summary>
			/// Is the platform enabled on this host platform
			/// </summary>
			public bool IsEnabled { get; set; } = false;

			/// <summary>
			/// If true, this platform can stage the crashreporter
			/// </summary>
			public bool CanUseCrashReporter { get; set; } = false;

			/// <summary>
			/// Additional restricted folders for this platform.
			/// </summary>
			public string[]? AdditionalRestrictedFolders { get; set; } = null;

			/// <summary>
			/// the compression format that this platform wants; overrides game unless bForceUseProjectCompressionFormat
			/// </summary>
			public string? HardwareCompressionFormat { get; set; } = null;

			/// <summary>
			/// The ICU data directory name this platform ships (e.g. "icudt64l", "icudt78l"). Null if unset.
			/// </summary>
			public string? ICUDataVersion { get; set; } = null;

			/// <summary>
			/// The online account can't be set from the command line
			/// </summary>
			public bool NoAccountOverride { get; set; } = false;

			/// <summary>
			/// Entire ini parent chain, ending with this platform
			/// </summary>
			public string[]? IniParentChain { get; set; } = null;

			/// <summary>
			/// The raw DataDrivenPlatformInfo.ini file
			/// </summary>
			public ConfigFile? PlatformConfig { get; set; } = null;
		}
#pragma warning restore CA1034

		static IReadOnlyDictionary<string, ConfigDataDrivenPlatformInfo>? s_platformInfos = null;
		static readonly Lock s_lockObject = new();

		/// <summary>
		/// Return all data driven infos found
		/// </summary>
		/// <returns></returns>
		public static IReadOnlyDictionary<string, ConfigDataDrivenPlatformInfo> GetAllPlatformInfos()
		{
			// need to init?
			lock (s_lockObject)
			{
				if (s_platformInfos == null)
				{
					Dictionary<string, ConfigDataDrivenPlatformInfo> platformInfosDict = new(StringComparer.OrdinalIgnoreCase);
					s_platformInfos = platformInfosDict;
					Dictionary<string, string> iniParents = new(StringComparer.OrdinalIgnoreCase);

					// find all platform directories (skipping NFL/NoRedist)
					foreach (DirectoryReference engineConfigDir in Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Config", includeRestrictedDirectories: false))
					{
						// look through all config dirs looking for the data driven ini file
						foreach (string filePath in Directory.EnumerateFiles(engineConfigDir.FullName, "DataDrivenPlatformInfo.ini", SearchOption.AllDirectories))
						{
							FileReference fileRef = new(filePath);

							// get the platform name from the path
							string iniPlatformName;
							if (fileRef.IsUnderDirectory(DirectoryReference.Combine(Unreal.EngineDirectory, "Config")))
							{
								// Foo/Engine/Config/<Platform>/DataDrivenPlatformInfo.ini
								iniPlatformName = Path.GetFileName(Path.GetDirectoryName(filePath))!;
							}
							else
							{
								// Foo/Engine/Platforms/<Platform>/Config/DataDrivenPlatformInfo.ini
								iniPlatformName = Path.GetFileName(Path.GetDirectoryName(Path.GetDirectoryName(filePath)))!;
							}

							// load the DataDrivenPlatformInfo from the path (with Add support in a file that doesn't use +'s in the arrays for C++ usage)
							ConfigFile config = new(fileRef, ConfigLineAction.Add);
							ConfigDataDrivenPlatformInfo newInfo = new();

							// we must have the key section 
							ConfigFileSection? section = null;
							if (config.TryGetSection("DataDrivenPlatformInfo", out section))
							{
								ConfigHierarchySection parsedSection = new([section]);

								// get string values
								string? iniParent;
								if (parsedSection.TryGetValue("IniParent", out iniParent))
								{
									iniParents[iniPlatformName] = iniParent;
								}

								// slightly nasty bool parsing for bool values
								string? temp;
								if (parsedSection.TryGetValue("bIsConfidential", out temp))
								{
									_ = ConfigHierarchy.TryParse(temp, out bool isConfidential);
									newInfo.IsConfidential = isConfidential;
								}
								// unspecified means true for this property
								newInfo.CanUseCrashReporter = true;
								if (parsedSection.TryGetValue("bCanUseCrashReporter", out temp))
								{
									_ = ConfigHierarchy.TryParse(temp, out bool canUseCrashReporter);
									newInfo.CanUseCrashReporter = canUseCrashReporter;
								}

								string hostKey = ConfigHierarchy.GetIniPlatformName(BuildHostPlatform.Current.Platform) + ":bIsEnabled";
								string normalKey = "bIsEnabled";
								if (parsedSection.TryGetValue(hostKey, out temp) == true || parsedSection.TryGetValue(normalKey, out temp) == true)
								{
									_ = ConfigHierarchy.TryParse(temp, out bool isEnabled);
									newInfo.IsEnabled = isEnabled;
								}

								newInfo.HardwareCompressionFormat = parsedSection.TryGetValue("HardwareCompressionFormat", out string? hardwareCompressionFormat) ? hardwareCompressionFormat : null;
								newInfo.ICUDataVersion = parsedSection.TryGetValue("ICUDataVersion", out string? icuDataVersion) ? icuDataVersion : null;

								newInfo.NoAccountOverride = false;
								if (parsedSection.TryGetValue("bNoAccountOverride", out temp))
								{
									_ = ConfigHierarchy.TryParse(temp, out bool noAccountOverride);
									newInfo.NoAccountOverride = noAccountOverride;
								}

								// get a list of additional restricted folders
								IReadOnlyList<string>? additionalRestrictedFolders;
								if (parsedSection.TryGetValues("AdditionalRestrictedFolders", out additionalRestrictedFolders) && additionalRestrictedFolders.Count > 0)
								{
									newInfo.AdditionalRestrictedFolders = [.. additionalRestrictedFolders.Select(x => x.Trim()).Where(x => x.Length > 0)];
								}

								// create cache it
								newInfo.PlatformConfig = config;
								platformInfosDict[iniPlatformName] = newInfo;
							}
						}
					}

					// now that all are read in, calculate the ini parent chain, starting with parent-most
					foreach (KeyValuePair<string, ConfigDataDrivenPlatformInfo> pair in s_platformInfos)
					{
						string? currentPlatform;

						// walk up the chain and build up the ini chain
						List<string> chain = [];
						if (iniParents.TryGetValue(pair.Key, out currentPlatform))
						{
							while (!String.IsNullOrEmpty(currentPlatform))
							{
								// insert at 0 to reverse the order
								chain.Insert(0, currentPlatform);
								if (iniParents.TryGetValue(currentPlatform, out currentPlatform) == false)
								{
									break;
								}
							}
						}

						// bake it into the info
						if (chain.Count > 0)
						{
							pair.Value.IniParentChain = [.. chain];
						}
					}
				}
			}
			return s_platformInfos;
		}

		/// <summary>
		/// Return the data driven info for the given platform name 
		/// </summary>
		/// <param name="platformName"></param>
		/// <returns></returns>
		public static ConfigDataDrivenPlatformInfo? GetDataDrivenInfoForPlatform(string platformName)
		{
			// lookup the platform name (which is not guaranteed to be there)
			ConfigDataDrivenPlatformInfo? info;
			GetAllPlatformInfos().TryGetValue(platformName, out info);

			// return what we found of null if nothing
			return info;
		}

		/// <summary>
		/// Return the data driven info for the given UnrealTargetPlatform
		/// </summary>
		/// <param name="targetPlatform"></param>
		/// <returns></returns>
		public static ConfigDataDrivenPlatformInfo? GetDataDrivenInfoForPlatform(UnrealTargetPlatform targetPlatform)
		{
			string platformName = ConfigHierarchy.GetIniPlatformName(targetPlatform);

			return GetDataDrivenInfoForPlatform(platformName);
		}
	}
}
