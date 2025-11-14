// Copyright Epic Games, Inc. All Rights Reserved.
using AutomationTool;
using EpicGames.Core;
using EpicGames.Horde.Projects;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection.Metadata;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using UnrealBuildTool;

namespace AutomationUtils.Automation
{
	public class BundleUtils
	{
		public class BundleSettings
		{
			public string Name { get; set; }
			public List<string> Tags { get; set; }
			public List<string> Dependencies { get; set; }
			public List<string> FileRegex { get; set; }
			public List<string> Files { get; set; }
			public List<string> Subsets { get; set; }
			public bool bContainsShaderLibrary { get; set; }
			public int Order { get; set; }
			public bool	UseChunkDBs { get; set; }
			public bool UseDetailedInstallSizes { get; set; } // default is true
			public string ExecFileName { get; set; } // TODO: We never used this.  Clean this up.
			public string CloudAppNameOverride { get; set; }
		}

		public class BundleSubsetSettings
		{
			public string Name { get; set; }
			public List<string> Tags { get; set; }
			public List<string> FileRegex { get; set; }
		}

		public static ConfigHierarchy LoadConfigHierarchy(DirectoryReference ProjectDir, UnrealTargetPlatform Platform, string CustomConfig)
		{
			ConfigHierarchy BundleConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.InstallBundle, ProjectDir, Platform, CustomConfig);
			return BundleConfig;
		}

		public static void LoadBundleConfig(ConfigHierarchy BundleConfig, out IReadOnlyDictionary<string, BundleSettings> Bundles)
		{
			LoadBundleConfig<BundleSettings>(BundleConfig, out Bundles, delegate (BundleSettings Settings, ConfigHierarchy BundleConfig, string Section) { });
		}

		public static void LoadBundleConfig(DirectoryReference ProjectDir, UnrealTargetPlatform Platform, string CustomConfig, out IReadOnlyDictionary<string, BundleSettings> Bundles)
		{
			LoadBundleConfig<BundleSettings>(ProjectDir, Platform, CustomConfig, out Bundles, delegate (BundleSettings Settings, ConfigHierarchy BundleConfig, string Section) { });
		}

		public static void LoadBundleConfig<TPlatformBundleSettings>(ConfigHierarchy BundleConfig,
			out IReadOnlyDictionary<string, TPlatformBundleSettings> Bundles, 
			Action<TPlatformBundleSettings, ConfigHierarchy, string> GetPlatformSettings) 
			where TPlatformBundleSettings : BundleSettings, new()
		{
			var Results = new List<TPlatformBundleSettings>();

			const string BundleDefinitionPrefix = "InstallBundleDefinition ";

			foreach (string SectionName in BundleConfig.SectionNames)
			{
				if (!SectionName.StartsWith(BundleDefinitionPrefix))
				{
					continue;
				}

				TPlatformBundleSettings Bundle = new TPlatformBundleSettings();
				Bundle.Name = SectionName.Substring(BundleDefinitionPrefix.Length);
				{
					int Order;
					if(BundleConfig.GetInt32(SectionName, "Order", out Order))
					{
						Bundle.Order = Order;
					}
					else
					{
						Bundle.Order = int.MaxValue;
					}
				}
				{
					List<string> Tags;
					if (BundleConfig.GetArray(SectionName, "Tags", out Tags))
					{
						Bundle.Tags = Tags;
					}
					else 
					{
						Bundle.Tags = new List<string>(); 
					}
				}
				{
					List<string> Dependencies;
					if (BundleConfig.GetArray(SectionName, "Dependencies", out Dependencies))
					{
						Bundle.Dependencies = Dependencies;
					}
					else
					{
						Bundle.Dependencies = new List<string>();
					}
				}
				{
					List<string> FileRegex;
					if (BundleConfig.GetArray(SectionName, "FileRegex", out FileRegex))
					{
						Bundle.FileRegex = FileRegex;
					}
					else
					{
						Bundle.FileRegex = new List<string>();
					}
				}
				{
					List<string> Files;
					if (BundleConfig.GetArray(SectionName, "Files", out Files))
					{
						Bundle.Files = Files;
					}
					else
					{
						Bundle.Files = new List<string>();
					}
				}
				{
					List<string> Subsets;
					if (BundleConfig.GetArray(SectionName, "Subsets", out Subsets))
					{
						Bundle.Subsets = Subsets;
					}
					else
					{
						Bundle.Subsets = new List<string>();
					}
				}
				{
					bool bContainsShaderLibrary;
					if (BundleConfig.GetBool(SectionName, "ContainsShaderLibrary", out bContainsShaderLibrary))
					{
						Bundle.bContainsShaderLibrary = bContainsShaderLibrary;
					}
					else 
					{
						Bundle.bContainsShaderLibrary = false;
					}
				}

				{
					bool bUseChunkDBs;
					if (!BundleConfig.GetBool(SectionName, "UseChunkDBs", out bUseChunkDBs))
					{
						Bundle.UseChunkDBs = false;
					}
					else
					{
						Bundle.UseChunkDBs = bUseChunkDBs;
					}
					{
						bool bUseDetailedInstallSizes;
						if (!BundleConfig.GetBool(SectionName, "UseDetailedInstallSizes", out bUseDetailedInstallSizes))
						{
							Bundle.UseDetailedInstallSizes = true; // default to true
						}
						else
						{
							Bundle.UseDetailedInstallSizes = bUseDetailedInstallSizes;
						}
					}

				}
				{
					if (BundleConfig.GetString(SectionName, "CloudAppNameOverride", out string CloudAppNameOverride))
					{
						Bundle.CloudAppNameOverride = CloudAppNameOverride;
					}
					else 
					{
						Bundle.CloudAppNameOverride = "";
					}
				}
				GetPlatformSettings(Bundle, BundleConfig, BundleDefinitionPrefix + Bundle.Name);

				Results.Add(Bundle);
			}

			// Use OrderBy and not Sort because OrderBy is stable
			Bundles = Results.OrderBy(b => b.Order).ToDictionary(b => b.Name, b => b);
		}

		public static void LoadBundleConfig<TPlatformBundleSettings>(DirectoryReference ProjectDir, UnrealTargetPlatform Platform, string CustomConfig,
			out IReadOnlyDictionary<string, TPlatformBundleSettings> Bundles,
			Action<TPlatformBundleSettings, ConfigHierarchy, string> GetPlatformSettings)
			where TPlatformBundleSettings : BundleSettings, new()
		{
			ConfigHierarchy BundleConfig = LoadConfigHierarchy(ProjectDir, Platform, CustomConfig);
			LoadBundleConfig(BundleConfig, out Bundles, GetPlatformSettings);
		}

		public static void LoadBundleSubsetConfig(ConfigHierarchy BundleConfig, out IReadOnlyDictionary<string, BundleSubsetSettings> BundlesSubsets)
		{
			var Results = new Dictionary<string, BundleSubsetSettings>();

			const string BundleDefinitionSubsetPrefix = "InstallBundleSubsetDefinition ";

			foreach (string SectionName in BundleConfig.SectionNames)
			{
				if (!SectionName.StartsWith(BundleDefinitionSubsetPrefix))
				{
					continue;
				}

				BundleSubsetSettings Settings = new BundleSubsetSettings();
				Settings.Name = SectionName.Substring(BundleDefinitionSubsetPrefix.Length);

				{
					List<string> Tags;
					if (BundleConfig.GetArray(SectionName, "Tags", out Tags))
					{
						Settings.Tags = Tags;
					}
					else
					{
						Settings.Tags = new List<string>();
					}
				}
				{
					List<string> FileRegex;
					if (BundleConfig.GetArray(SectionName, "FileRegex", out FileRegex))
					{
						Settings.FileRegex = FileRegex;
					}
					else
					{
						Settings.FileRegex = new List<string>();
					}
				}

				Results.Add(Settings.Name, Settings);
			}

			BundlesSubsets = Results;
		}

		public static void LoadBundleSubsetConfig(DirectoryReference ProjectDir, UnrealTargetPlatform Platform, string CustomConfig,
			out IReadOnlyDictionary<string, BundleSubsetSettings> BundlesSubsets)
		{
			ConfigHierarchy BundleConfig = LoadConfigHierarchy(ProjectDir, Platform, CustomConfig);
			LoadBundleSubsetConfig(BundleConfig, out BundlesSubsets);
		}

		public static TPlatformBundleSettings MatchBundleSettings<TPlatformBundleSettings>(
			string FileName, IReadOnlyDictionary<string, TPlatformBundleSettings> InstallBundles) where TPlatformBundleSettings : BundleSettings
		{
			// Try to find a matching chunk regex or exact filename
			foreach (var Bundle in InstallBundles.Values)
			{
				foreach (string RegexString in Bundle.FileRegex)
				{
					if (Regex.Match(FileName, RegexString, RegexOptions.IgnoreCase).Success)
					{
						return Bundle;
					}
				}
				foreach(string FileString in Bundle.Files)
				{
					if (FileString.Equals(FileName, StringComparison.OrdinalIgnoreCase))
					{
						return Bundle;
					}
				}
			}

			return null;
		}

		public static IList<BundleSubsetSettings> MatchBundleSubsetSettings(BundleSettings Bundle, string FileName,
			IReadOnlyDictionary<string, BundleSubsetSettings> InstallBundleSubsets)
		{
			List<BundleSubsetSettings> Results = new List<BundleSubsetSettings>();

			// Find matching subsets in order specified by bundle config
			foreach (string Subset in Bundle.Subsets)
			{
				if (InstallBundleSubsets.TryGetValue(Subset, out BundleSubsetSettings SubsetSettings))
				{
					foreach (string RegexString in SubsetSettings.FileRegex)
					{
						if (Regex.Match(FileName, RegexString, RegexOptions.IgnoreCase).Success)
						{
							Results.Add(SubsetSettings);
							break;
						}
					}
				}
			}

			return Results;
		}

		public static IEnumerable<string> GetCloudAppsForBundles<TPlatformBundleSettings>(IReadOnlyDictionary<string, TPlatformBundleSettings> InstallBundles) where TPlatformBundleSettings : BundleSettings
		{
			// Gather all bundle clouda app name overrides
			var CloudAppNames = new HashSet<string>();
			foreach (var Bundle in InstallBundles.Values)
			{
				CloudAppNames.Add(Bundle.CloudAppNameOverride);
			}
			return CloudAppNames;
		}

		public static IEnumerable<TPlatformBundleSettings> GetBundleDependencies<TPlatformBundleSettings>(
			TPlatformBundleSettings Bundle, IReadOnlyDictionary<string, TPlatformBundleSettings> InstallBundles) where TPlatformBundleSettings : BundleSettings
		{
			var FoundDependencies = new Dictionary<string, TPlatformBundleSettings>();

			var CurrentDependencies = new List<TPlatformBundleSettings>();
			CurrentDependencies.Add(Bundle);

			while (CurrentDependencies.Count > 0)
			{
				var NextDependencies = new List<TPlatformBundleSettings>();
				foreach (var Dep in CurrentDependencies)
				{
					if (FoundDependencies.ContainsKey(Dep.Name))
						continue;
					
					FoundDependencies.Add(Dep.Name, Dep);

					foreach (var NextDepName in Dep.Dependencies)
					{
						if (InstallBundles.TryGetValue(NextDepName, out TPlatformBundleSettings NextDep))
						{
							NextDependencies.Add(NextDep);
						}
					}
				}
				CurrentDependencies = NextDependencies;
			}

			return FoundDependencies.Values;
		}

		public static bool HasPlatformBundleSource(DirectoryReference ProjectDir, UnrealTargetPlatform Platform, string CustomConfig)
		{
			ConfigHierarchy BundleConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.InstallBundle, ProjectDir, Platform, CustomConfig);
			return 
				BundleConfig.GetArray("InstallBundleManager.BundleSources", "DefaultBundleSources", out List<string> InstallBundleSources) && 
				InstallBundleSources.Contains("Platform");
		}
	}
}
