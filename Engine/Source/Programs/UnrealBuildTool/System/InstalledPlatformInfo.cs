// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// The project type that support is required for
	/// </summary>
	public enum EProjectType
	{
		/// <summary>
		/// 
		/// </summary>
		Unknown,

		/// <summary>
		/// 
		/// </summary>
		Any,

		/// <summary>
		/// Support for code projects
		/// </summary>
		Code,

		/// <summary>
		/// Support for deploying content projects
		/// </summary>
		Content,
	};

	/// <summary>
	/// The state of a downloaded platform
	/// </summary>
	public enum InstalledPlatformState
	{
		/// <summary>
		/// Query whether the platform is supported
		/// </summary>
		Supported,

		/// <summary>
		/// Query whether the platform has been downloaded
		/// </summary>
		Downloaded,
	}

	/// <summary>
	/// Contains methods to allow querying the available installed platforms
	/// </summary>
	public static class InstalledPlatformInfo
	{
#pragma warning disable CA1034 // Nested types should not be visible - preserve API of APIs exposed to UAT
		/// <summary>
		/// Information about a single installed platform configuration
		/// </summary>
		public struct InstalledPlatformConfiguration
		{
			/// <summary>
			/// Build Configuration of this combination
			/// </summary>
			public UnrealTargetConfiguration Configuration;

			/// <summary>
			/// Platform for this combination
			/// </summary>
			public UnrealTargetPlatform Platform;

			/// <summary>
			/// Type of Platform for this combination
			/// </summary>
			public TargetType PlatformType;

			/// <summary>
			/// Architecture for this combination
			/// </summary>
			public UnrealArch Architecture;

			/// <summary>
			/// Location of a file that must exist for this combination to be valid (optional)
			/// </summary>
			public string RequiredFile;

			/// <summary>
			/// Type of project this configuration can be used for
			/// </summary>
			public EProjectType ProjectType;

			/// <summary>
			/// Whether to display this platform as an option even if it is not valid
			/// </summary>
			public bool bCanBeDisplayed;

			/// <summary>
			/// Constructor
			/// </summary>
			/// <param name="InConfiguration"></param>
			/// <param name="InPlatform"></param>
			/// <param name="InPlatformType"></param>
			/// <param name="InArchitecture"></param>
			/// <param name="InRequiredFile"></param>
			/// <param name="InProjectType"></param>
			/// <param name="bInCanBeDisplayed"></param>
			public InstalledPlatformConfiguration(UnrealTargetConfiguration InConfiguration, UnrealTargetPlatform InPlatform, TargetType InPlatformType, UnrealArch InArchitecture, string InRequiredFile, EProjectType InProjectType, bool bInCanBeDisplayed)
			{
				Configuration = InConfiguration;
				Platform = InPlatform;
				PlatformType = InPlatformType;
				Architecture = InArchitecture;
				RequiredFile = InRequiredFile;
				ProjectType = InProjectType;
				bCanBeDisplayed = bInCanBeDisplayed;
			}
		}
#pragma warning restore CA1034

		private static readonly List<InstalledPlatformConfiguration>? s_installedPlatformConfigurations;

#pragma warning disable CA1810 // Initialize reference type static fields inline
		static InstalledPlatformInfo()
		{
			List<string>? installedPlatforms;
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, (DirectoryReference?)null, BuildHostPlatform.Current.Platform);

			bool bHasInstalledPlatformInfo;
			if (ini.TryGetValue("InstalledPlatforms", "HasInstalledPlatformInfo", out bHasInstalledPlatformInfo) && bHasInstalledPlatformInfo)
			{
				s_installedPlatformConfigurations = [];
				if (ini.GetArray("InstalledPlatforms", "InstalledPlatformConfigurations", out installedPlatforms))
				{
					foreach (string installedPlatform in installedPlatforms)
					{
						ParsePlatformConfiguration(installedPlatform);
					}
				}
			}
		}
#pragma warning restore CA1810

		/// <summary>
		/// Initializes the InstalledPlatformInfo. While this is not necessary to be called, it allows timing the static constructor call.
		/// </summary>
		internal static void Initialize()
		{
			// Unused, but allows timing call of the static constructor
		}

		private static void ParsePlatformConfiguration(string platformConfiguration)//, ILogger Logger)
		{
			// Trim whitespace at the beginning.
			platformConfiguration = platformConfiguration.Trim();
			// Remove brackets.
			platformConfiguration = platformConfiguration.TrimStart('(');
			platformConfiguration = platformConfiguration.TrimEnd(')');

			bool bCanCreateEntry = true;

			string configurationName;
			UnrealTargetConfiguration configuration = UnrealTargetConfiguration.Unknown;
			if (ParseSubValue(platformConfiguration, "Configuration=", out configurationName))
			{
				_ = Enum.TryParse(configurationName, out configuration);
			}
			if (configuration == UnrealTargetConfiguration.Unknown)
			{
				//				Logger.LogWarning("Unable to read configuration from {PlatformConfiguration}", PlatformConfiguration);
				bCanCreateEntry = false;
			}

			string platformName;
			if (ParseSubValue(platformConfiguration, "PlatformName=", out platformName))
			{
				if (!UnrealTargetPlatform.IsValidName(platformName))
				{
					//					Logger.LogWarning("Unable to read platform from {PlatformConfiguration}", PlatformConfiguration);
					bCanCreateEntry = false;
				}
			}

			string platformTypeName;
			TargetType platformType = TargetType.Game;
			if (ParseSubValue(platformConfiguration, "PlatformType=", out platformTypeName))
			{
				if (!Enum.TryParse(platformTypeName, out platformType))
				{
					//					Logger.LogWarning("Unable to read Platform Type from {PlatformConfiguration}, defaulting to Game", PlatformConfiguration);
					platformType = TargetType.Game;
				}
			}
			if (platformType == TargetType.Program)
			{
				//				Logger.LogWarning("Program is not a valid PlatformType for an Installed Platform, defaulting to Game");
				platformType = TargetType.Game;
			}

			string architectureString;
			ParseSubValue(platformConfiguration, "Architecture=", out architectureString);
			UnrealArch architecture = UnrealArch.Parse(architectureString);

			string requiredFile;
			if (ParseSubValue(platformConfiguration, "RequiredFile=", out requiredFile))
			{
				requiredFile = FileReference.Combine(Unreal.RootDirectory, requiredFile).ToNormalizedPath();
			}

			string projectTypeName;
			EProjectType projectType = EProjectType.Any;
			if (ParseSubValue(platformConfiguration, "ProjectType=", out projectTypeName))
			{
				_ = Enum.TryParse(projectTypeName, out projectType);
			}
			if (projectType == EProjectType.Unknown)
			{
				//				Logger.LogWarning("Unable to read project type from {PlatformConfiguration}", PlatformConfiguration);
				bCanCreateEntry = false;
			}

			string canBeDisplayedString;
			bool bCanBeDisplayed = false;
			if (ParseSubValue(platformConfiguration, "bCanBeDisplayed=", out canBeDisplayedString))
			{
				bCanBeDisplayed = Convert.ToBoolean(canBeDisplayedString);
			}

			if (bCanCreateEntry)
			{
				s_installedPlatformConfigurations!.Add(new InstalledPlatformConfiguration(configuration, UnrealTargetPlatform.Parse(platformName), platformType, architecture, requiredFile, projectType, bCanBeDisplayed));
			}
		}

		private static bool ParseSubValue(string trimmedLine, string match, out string result)
		{
			result = String.Empty;
			int matchIndex = trimmedLine.IndexOf(match, StringComparison.Ordinal);
			if (matchIndex < 0)
			{
				return false;
			}
			// Get the remainder of the string after the match
			matchIndex += match.Length;
			trimmedLine = trimmedLine.Substring(matchIndex);
			if (String.IsNullOrEmpty(trimmedLine))
			{
				return false;
			}
			// get everything up to the first comma and trim any new whitespace
			result = trimmedLine.Split(',')[0];
			result = result.Trim();
			if (result.StartsWith('\"'))
			{
				// Remove quotes
				int quoteEnd = result.LastIndexOf('\"');
				if (quoteEnd > 0)
				{
					result = result.Substring(1, quoteEnd - 1);
				}
			}
			return true;
		}

		/// <summary>
		/// Determine if the given configuration is available for any platform
		/// </summary>
		/// <param name="Configuration">Configuration type to check</param>
		/// <param name="ProjectType">The type of project</param>
		/// <returns>True if supported</returns>
		public static bool IsValidConfiguration(UnrealTargetConfiguration Configuration, EProjectType ProjectType = EProjectType.Any)
		{
			return ContainsValidConfiguration(
				(InstalledPlatformConfiguration curConfig) =>
				{
					return curConfig.Configuration == Configuration
						&& (ProjectType == EProjectType.Any || curConfig.ProjectType == EProjectType.Any
						|| curConfig.ProjectType == ProjectType);
				}
			);
		}

		/// <summary>
		/// Determine if the given platform is available
		/// </summary>
		/// <param name="Platform">Platform to check</param>
		/// <param name="ProjectType">The type of project</param>
		/// <returns>True if supported</returns>
		public static bool IsValidPlatform(UnrealTargetPlatform Platform, EProjectType ProjectType = EProjectType.Any)
		{
			// HACK: For installed builds, we always need to treat Mac as a valid platform for generating project files. When remote building from PC, we won't have all the libraries to do this, so we need to fake it.
			if (Platform == UnrealTargetPlatform.Mac && ProjectType == EProjectType.Any && BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac && Unreal.IsEngineInstalled())
			{
				return true;
			}

			return ContainsValidConfiguration(
				(InstalledPlatformConfiguration curConfig) =>
				{
					return curConfig.Platform == Platform
						&& (ProjectType == EProjectType.Any || curConfig.ProjectType == EProjectType.Any
						|| curConfig.ProjectType == ProjectType);
				}
			);
		}

		/// <summary>
		/// Determine whether the given platform/configuration/project type combination is supported
		/// </summary>
		/// <param name="Configuration">Configuration for the project</param>
		/// <param name="Platform">Platform for the project</param>
		/// <param name="ProjectType">Type of the project</param>
		/// <returns>True if the combination is supported</returns>
		public static bool IsValidPlatformAndConfiguration(UnrealTargetConfiguration Configuration, UnrealTargetPlatform Platform, EProjectType ProjectType = EProjectType.Any)
		{
			return ContainsValidConfiguration(
				(InstalledPlatformConfiguration curConfig) =>
				{
					return curConfig.Configuration == Configuration && curConfig.Platform == Platform
						&& (ProjectType == EProjectType.Any || curConfig.ProjectType == EProjectType.Any
						|| curConfig.ProjectType == ProjectType);
				}
			);
		}

		/// <summary>
		/// Determines whether the given target type is supported
		/// </summary>
		/// <param name="TargetType">The target type being built</param>
		/// <param name="Platform">The platform being built</param>
		/// <param name="Configuration">The configuration being built</param>
		/// <param name="ProjectType">The project type required</param>
		/// <param name="State">State of the given platform support</param>
		/// <returns>True if the target can be built</returns>
		public static bool IsValid(TargetType? TargetType, UnrealTargetPlatform? Platform, UnrealTargetConfiguration? Configuration, EProjectType ProjectType, InstalledPlatformState State)
		{
			if (!Unreal.IsEngineInstalled() || s_installedPlatformConfigurations == null)
			{
				return true;
			}

			foreach (InstalledPlatformConfiguration config in s_installedPlatformConfigurations)
			{
				// Check whether this configuration matches all the criteria
				if (TargetType.HasValue && config.PlatformType != TargetType.Value)
				{
					continue;
				}
				if (Platform.HasValue && config.Platform != Platform.Value)
				{
					continue;
				}
				if (Configuration.HasValue && config.Configuration != Configuration.Value)
				{
					continue;
				}
				if (ProjectType != EProjectType.Any && config.ProjectType != EProjectType.Any && config.ProjectType != ProjectType)
				{
					continue;
				}
				if (State == InstalledPlatformState.Downloaded && !String.IsNullOrEmpty(config.RequiredFile) && !File.Exists(config.RequiredFile))
				{
					continue;
				}

				// Success!
				return true;
			}

			return false;
		}

		private static bool ContainsValidConfiguration(Predicate<InstalledPlatformConfiguration> configFilter)
		{
			if (Unreal.IsEngineInstalled() && s_installedPlatformConfigurations != null)
			{
				foreach (InstalledPlatformConfiguration platformConfiguration in s_installedPlatformConfigurations)
				{
					// Check whether filter accepts this configuration and it has required file
					if (configFilter(platformConfiguration)
					&& (String.IsNullOrEmpty(platformConfiguration.RequiredFile)
					|| File.Exists(platformConfiguration.RequiredFile)))
					{
						return true;
					}
				}

				return false;
			}
			return true;
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="Configs"></param>
		/// <param name="OutEntries"></param>
		public static void WriteConfigFileEntries(List<InstalledPlatformConfiguration> Configs, List<string> OutEntries)
		{
			// Write config section header
			OutEntries.Add("[InstalledPlatforms]");
			OutEntries.Add("HasInstalledPlatformInfo=true");

			foreach (InstalledPlatformConfiguration config in Configs)
			{
				WriteConfigFileEntry(config, OutEntries);
			}
		}

		private static void WriteConfigFileEntry(InstalledPlatformConfiguration config, List<string> outEntries)
		{
			string configDescription = "+InstalledPlatformConfigurations=(";
			configDescription += String.Format("PlatformName=\"{0}\", ", config.Platform.ToString());
			if (config.Configuration != UnrealTargetConfiguration.Unknown)
			{
				configDescription += String.Format("Configuration=\"{0}\", ", config.Configuration.ToString());
			}
			if (config.PlatformType != TargetType.Program)
			{
				configDescription += String.Format("PlatformType=\"{0}\", ", config.PlatformType.ToString());
			}
			configDescription += String.Format("Architecture=\"{0}\", ", config.Architecture);
			if (!String.IsNullOrEmpty(config.RequiredFile))
			{
				configDescription += String.Format("RequiredFile=\"{0}\", ", config.RequiredFile);
			}
			if (config.ProjectType != EProjectType.Unknown)
			{
				configDescription += String.Format("ProjectType=\"{0}\", ", config.ProjectType.ToString());
			}
			configDescription += String.Format("bCanBeDisplayed={0})", config.bCanBeDisplayed.ToString());

			outEntries.Add(configDescription);
		}
	}
}
