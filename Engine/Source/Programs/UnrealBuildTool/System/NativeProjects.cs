// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Utility functions for querying native projects (ie. those found via a .uprojectdirs query)
	/// </summary>
	public static class NativeProjects
	{
		private readonly record struct TargetProjectCandidate(FileReference? TargetFile, FileReference ProjectFile);

		/// <summary>
		/// Object used for synchronizing access to static fields
		/// </summary>
		private static readonly Lock s_lockObject = new();

		private static Dictionary<string, FileReference>? s_cachedTargetNameToProjectFile;

		/// <summary>
		/// The target type suffixes that follow the "{ProjectName}{TargetType}" naming convention (except Program, whose name is arbitrary).
		/// </summary>
		private static readonly string[] s_modularTargetTypeSuffixes =
		[..
			Enum.GetValues<TargetType>().Where(type => type != TargetType.Program).Select(type => type.ToString()),
		];

		/// <summary>
		/// Clear our cached properties. Generally only needed if your script has modified local files...
		/// </summary>
		public static void ClearCache()
		{
			NativeProjectsBase.ClearCacheBase();
			s_cachedTargetNameToProjectFile = null;
		}

		/// <summary>
		/// Get the project folder for the given target name
		/// </summary>
		/// <param name="inTargetName">Name of the target of interest</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="outProjectFileName">The project filename</param>
		/// <returns>True if the target was found</returns>
		public static bool TryGetProjectForTarget(string inTargetName, ILogger logger, [NotNullWhen(true)] out FileReference? outProjectFileName)
		{
			if (s_cachedTargetNameToProjectFile == null)
			{
				lock (s_lockObject)
				{
#pragma warning disable CA1508 // Avoid dead conditional code - required to check for null again after locking
					s_cachedTargetNameToProjectFile ??= BuildTargetNameToProjectFileMap(logger);
#pragma warning restore CA1508
				}
			}
			return s_cachedTargetNameToProjectFile.TryGetValue(inTargetName, out outProjectFileName);
		}

		/// <summary>
		/// Enumerates every native project and builds the map of target name to owning project. Any target name declared
		/// by more than one project is resolved to its best fit (with a warning) or, if undecidable, reported by throwing.
		/// This runs once, so duplicate target names are surfaced the first time any target is resolved rather than only
		/// when the affected target happens to be built.
		/// </summary>
		private static Dictionary<string, FileReference> BuildTargetNameToProjectFileMap(ILogger logger)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("Find target files");

			IEnumerable<DirectoryReference> allPotentialTargetDirectories = NativeProjectsBase.EnumerateProjectFiles(logger)
				.SelectMany(projectFile => Unreal.GetExtensionDirs(projectFile.Directory))
				.SelectMany(ExpandSource);
			Rules.Populate(allPotentialTargetDirectories);

			// Collect every project that declares a target of each name. A name mapping to more than one project is invalid.
			Dictionary<string, List<TargetProjectCandidate>> targetNameToCandidates = [];
			foreach (FileReference projectFile in NativeProjectsBase.EnumerateProjectFiles(logger))
			{
				IEnumerable<DirectoryReference> projectTargetDirectories = Unreal.GetExtensionDirs(projectFile.Directory).SelectMany(ExpandSource);
				List<FileReference> targetFiles = Rules.Get(projectTargetDirectories, Rules.RulesFileType.Target);
				foreach (FileReference targetFile in targetFiles)
				{
					string targetName = targetFile.GetFileNameWithoutAnyExtensions();
					AddTargetCandidate(targetNameToCandidates, targetName, new TargetProjectCandidate(targetFile, projectFile));
				}

				// Programs are a special case where the .uproject files are separated from the main project source code- in this case,
				// we guarantee that a project under the Programs dir will always have an associated target file with the same name.
				string projectName = projectFile.GetFileNameWithoutAnyExtensions();
				if (!targetNameToCandidates.ContainsKey(projectName) && projectFile.ContainsName("Programs", 0))
				{
					AddTargetCandidate(targetNameToCandidates, projectName, new TargetProjectCandidate(null, projectFile));
				}
			}

			// Resolve each target name to a single project, reporting any duplicate target names as we go.
			Dictionary<string, FileReference> targetNameToProjectFile = new(targetNameToCandidates.Count);
			foreach ((string targetName, List<TargetProjectCandidate> candidates) in targetNameToCandidates)
			{
				targetNameToProjectFile.Add(targetName, candidates.Count == 1 ? candidates[0].ProjectFile : ResolveBestFitProject(targetName, candidates, logger));
			}
			return targetNameToProjectFile;
		}

		private static void AddTargetCandidate(
			Dictionary<string, List<TargetProjectCandidate>> targetNameToCandidates,
			string targetName,
			TargetProjectCandidate candidate)
		{
			if (!targetNameToCandidates.TryGetValue(targetName, out List<TargetProjectCandidate>? candidates))
			{
				candidates = [];
				targetNameToCandidates.Add(targetName, candidates);
			}
			if (!candidates.Any(existing => existing.ProjectFile == candidate.ProjectFile))
			{
				candidates.Add(candidate);
			}
		}

		/// <summary>
		/// Resolves which project a target belongs to when more than one project declares a target with the same name.
		/// For example, "LyraEditor" best fits the project "Lyra". Warns if a best fit exists, errors if a best fit isn't found.
		/// </summary>
		private static FileReference ResolveBestFitProject(string targetName, List<TargetProjectCandidate> candidates, ILogger logger)
		{
			List<TargetProjectCandidate> bestFits = [.. candidates.Where(candidate => IsBestFitProjectForTarget(targetName, candidate.ProjectFile))];

			// Undecidable if no candidate follows the naming convention, or if more than one does.
			if (bestFits.Count != 1)
			{
				throw new BuildException(
					$"Target '{targetName}' is declared by multiple projects and a best fit could not be found from:" +
					$"\n{FormatCandidateList(candidates)}\n" +
					"Duplicate target names within the same Unreal root are unsafe. Rename or remove the conflicting targets so this name is unique.");
			}

			TargetProjectCandidate bestFit = bestFits[0];
			FileReference bestFitProject = bestFit.ProjectFile;

			IEnumerable<TargetProjectCandidate> unchosenCandidates = candidates
				.Where(candidate => candidate != bestFits[0]);
			logger.LogWarning(
				"Target '{TargetName}' is declared by multiple projects within the same Unreal root, which is unsafe. " +
				"Using best fit '{BestFit}' because its name matches the '{{ProjectName}}{{TargetType}}' convention. " +
				"The full list of conflicting targets is:\n{CandidateList}\n" +
				"Rename or remove the conflicting targets so this name is unique.",
				targetName, bestFitProject, FormatCandidateList(unchosenCandidates));

			return bestFitProject;
		}

		/// <summary>
		/// Returns true if the target name follows the "{ProjectName}{TargetType}" naming convention. A Game target may
		/// be named either "{ProjectName}" (no suffix) or "{ProjectName}Game"; all other target types append their name.
		/// </summary>
		private static bool IsBestFitProjectForTarget(string targetName, FileReference projectFile)
		{
			string projectName = projectFile.GetFileNameWithoutAnyExtensions();
			return targetName.Equals(projectName, StringComparison.OrdinalIgnoreCase)
				|| s_modularTargetTypeSuffixes.Any(suffix => targetName.Equals(projectName + suffix, StringComparison.OrdinalIgnoreCase));
		}

		private static string FormatCandidateList(IEnumerable<TargetProjectCandidate> candidates)
		{
			return String.Join("\n", candidates.Select(candidate =>
				candidate.TargetFile != null
					? $"    {candidate.TargetFile} (project {candidate.ProjectFile})"
					: $"    {candidate.ProjectFile} (program project)"));
		}

		#region Hybrid content-only/code-based project

		/// <summary>
		/// Returns true if this project is a Hybrid content only project that requires it to be built as code
		/// </summary>
		/// <param name="uprojectFile"></param>
		/// <param name="reason"></param>
		/// <param name="logger"></param>
		/// <returns></returns>
		public static bool IsHybridContentOnlyProject(FileReference uprojectFile, [NotNullWhen(true)] out string? reason, ILogger logger)
		{
			return RequiresTempTarget(
				uprojectFile,
				[UnrealTargetConfiguration.Development, UnrealTargetConfiguration.Shipping],
				out reason,
				logger);
		}

		/// <summary>
		/// Creates temporary target files, if needed, for a hybrid content only project
		/// </summary>
		/// <param name="uprojectFile"></param>
		/// <param name="logger"></param>
		/// <returns>True if the project is hybrid</returns>
		public static bool ConditionalMakeTempTargetForHybridProject(FileReference uprojectFile, ILogger logger)
		{
			string? reason;
			bool isHybrid = IsHybridContentOnlyProject(uprojectFile, out reason, logger);

			DirectoryReference tempDir = DirectoryReference.Combine(uprojectFile.Directory, "Intermediate", "Source");

			// Get the project name for use in temporary files
			string projectName = uprojectFile.GetFileNameWithoutExtension();
			Dictionary<TargetType, FileReference> targetFiles = new()
			{
				{ TargetType.Editor, FileReference.Combine(tempDir, $"{projectName}Editor.Target.cs") },
				{ TargetType.Game, FileReference.Combine(tempDir, $"{projectName}.Target.cs") },
				{ TargetType.Client, FileReference.Combine(tempDir, $"{projectName}Client.Target.cs") },
				{ TargetType.Server, FileReference.Combine(tempDir, $"{projectName}Server.Target.cs") },
			};
			FileReference moduleLocation = FileReference.Combine(tempDir, projectName + ".Build.cs");
			FileReference sourceFileLocation = FileReference.Combine(tempDir, projectName + ".cpp");

			// if all files exist, early out
			bool wasHybrid = targetFiles.Values.All(x => FileReference.Exists(x)) && FileReference.Exists(moduleLocation) && FileReference.Exists(sourceFileLocation);
			if (!isHybrid)
			{
				// clean up if needed
				if (wasHybrid)
				{
					logger.LogWarning("Cleaning old temporary Target files for {Project} because it no longer being treated as a code-based project for any enabled platform.", projectName);
					DirectoryReference.Delete(tempDir, recursive: true);
				}
				return false;
			}

			// if the files existed, just leave them be
			if (isHybrid && wasHybrid)
			{
				return true;
			}

			logger.LogInformation("{Reason} Creating temporary .Target.cs files.", reason);

			// make sure directory exists
			DirectoryReference.CreateDirectory(tempDir);

			// Create a target.cs file
			foreach (TargetType targetType in targetFiles.Keys)
			{
				string targetTypeString = targetType == TargetType.Game ? "" : targetType.ToString();

				MemoryStream targetStream = new();
				using (StreamWriter writer = new(targetStream))
				{
					writer.WriteLine("using UnrealBuildTool;");
					writer.WriteLine();
					writer.WriteLine("public class {0}{1}Target : TargetRules", projectName, targetTypeString);
					writer.WriteLine("{");
					writer.WriteLine("\tpublic {0}{1}Target(TargetInfo Target) : base(Target)", projectName, targetTypeString);
					writer.WriteLine("\t{");
					writer.WriteLine("\t\tDefaultBuildSettings = BuildSettingsVersion.Latest;");
					writer.WriteLine("\t\tIncludeOrderVersion = EngineIncludeOrderVersion.Latest;");
					writer.WriteLine("\t\tType = TargetType.{0};", targetType);
					writer.WriteLine("\t\tExtraModuleNames.Add(\"{0}\");", projectName);
					writer.WriteLine("\t}");
					writer.WriteLine("}");
				}
				FileReference.WriteAllBytesIfDifferent(targetFiles[targetType], targetStream.ToArray());
			}

			// Create a build.cs file
			MemoryStream moduleStream = new();
			using (StreamWriter writer = new(moduleStream))
			{
				writer.WriteLine("using UnrealBuildTool;");
				writer.WriteLine();
				writer.WriteLine("public class {0} : ModuleRules", projectName);
				writer.WriteLine("{");
				writer.WriteLine("\tpublic {0}(ReadOnlyTargetRules Target) : base(Target)", projectName);
				writer.WriteLine("\t{");
				writer.WriteLine("\t\tPCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;");
				writer.WriteLine();
				writer.WriteLine("\t\tPrivateDependencyModuleNames.Add(\"Core\");");
				writer.WriteLine("\t\tPrivateDependencyModuleNames.Add(\"Core\");");
				writer.WriteLine("\t}");
				writer.WriteLine("}");
			}
			FileReference.WriteAllBytesIfDifferent(moduleLocation, moduleStream.ToArray());

			// Create a main module cpp file
			MemoryStream sourceFileStream = new();
			using (StreamWriter writer = new(sourceFileStream))
			{
				writer.WriteLine("#include \"CoreTypes.h\"");
				writer.WriteLine("#include \"Modules/ModuleManager.h\"");
				writer.WriteLine();
				writer.WriteLine("IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultModuleImpl, {0}, \"{0}\");", projectName);
			}
			FileReference.WriteAllBytesIfDifferent(sourceFileLocation, sourceFileStream.ToArray());

			// need to clear out some caches now that we've added a Target
			ClearCache();
			Rules.InvalidateRulesFileCache(uprojectFile.Directory.FullName);
			Rules.InvalidateRulesFileCache(tempDir.FullName);
			DirectoryItem.ResetCachedInfo(uprojectFile.Directory.FullName);
			DirectoryItem.ResetCachedInfo(tempDir.FullName);

			return true;
		}

		/// <summary>
		/// Determines if a project (given a .uproject file) has source code. This is determined by finding at least one .Target.cs file
		/// </summary>
		/// <param name="uprojectFile">Path to a .uproject file</param>
		/// <param name="checkForTempTargets">If true, search Intermediate/Source for target files</param>
		/// <returns>True if this is a source-based project</returns>
		public static bool ProjectHasCode(FileReference uprojectFile, bool checkForTempTargets)
		{
			DirectoryReference sourceDir = DirectoryReference.Combine(uprojectFile.Directory, "Source");
			DirectoryReference tempSourceDir = DirectoryReference.Combine(uprojectFile.Directory, "Intermediate", "Source");

			// check to see if we have a Target.cs file in Source or Intermediate/Source
			if (DirectoryReference.Exists(sourceDir) && DirectoryReference.EnumerateFiles(sourceDir, "*.Target.cs", SearchOption.TopDirectoryOnly).Any())
			{
				return true;
			}
			if (checkForTempTargets && DirectoryReference.Exists(tempSourceDir) && DirectoryReference.EnumerateFiles(tempSourceDir, "*.Target.cs", SearchOption.TopDirectoryOnly).Any())
			{
				return true;
			}
			return false;
		}

		private static IEnumerable<DirectoryReference> ExpandSource(DirectoryReference item)
		{
			yield return DirectoryReference.Combine(item, "Source");
			yield return DirectoryReference.Combine(item, "Intermediate", "Source");
		}

		private static bool RequiresTempTarget(FileReference uprojectFile, List<UnrealTargetConfiguration> configurations, [NotNullWhen(true)] out string? reason, ILogger logger)
		{
			// no reason by default
			reason = null;

			// never create temp targets for the Template projects
			if (uprojectFile.ContainsName("Templates", 0))
			{
				return false;
			}

			List<UnrealTargetPlatform> platforms = [.. DataDrivenPlatformInfo.GetAllPlatformInfos()
				.Where(x => x.Value.IsEnabled)
				.Select(x => UnrealTargetPlatform.Parse(x.Key.Replace("Windows", "Win64", StringComparison.Ordinal)))];

			bool hasCode = ProjectHasCode(uprojectFile, checkForTempTargets: false);
			foreach (UnrealTargetPlatform platform in platforms)
			{
				foreach (UnrealTargetConfiguration configuration in configurations)
				{
					string? innerReason;
					if (RequiresTempTarget(uprojectFile, hasCode, platform, configuration, TargetType.Game, out innerReason, logger))
					{
						string platformNames = String.Join(", ", platforms.Select(x => x.ToString()));
						reason = $"{uprojectFile.GetFileName()} is has no code, but is being treated as a code-based project for platforms {platformNames} because: {innerReason}.";
						return true;
					}
				}
			}
			return false;
		}

		/// <summary>
		/// NOTE: This function must mirror the functionality of TargetPlatformBase::RequiresTempTarget
		/// </summary>
		private static bool RequiresTempTarget(FileReference rawProjectPath, bool projectHasCode, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, TargetType targetType, out string? outReason, ILogger logger)
		{
			// check to see if we already have a Target.cs file
			if (projectHasCode)
			{
				outReason = null;
				return false;
			}

			// Check if encryption or signing is enabled
			EncryptionAndSigning.CryptoSettings settings = EncryptionAndSigning.ParseCryptoSettings(rawProjectPath.Directory, platform, Log.Logger);
			if (settings.IsAnyEncryptionEnabled() || settings.IsPakSigningEnabled())
			{
				outReason = "encryption/signing is enabled";
				return true;
			}

			// check the target platforms for any differences in build settings or additional plugins
			if (!Unreal.IsEngineInstalled() && !PlatformExports.HasDefaultBuildConfig(rawProjectPath, platform))
			{
				outReason = "project has non-default build configuration";
				return true;
			}
			if (PlatformExports.RequiresBuild(rawProjectPath, platform))
			{
				outReason = "overriden by target platform";
				return true;
			}

			// Read the project descriptor, and find all the plugins available to this project
			ProjectDescriptor project = ProjectDescriptor.FromFile(rawProjectPath);

			// Enumerate all the available plugins
			List<PluginInfo> enabledPlugins = Plugins.ReadAvailablePlugins(Unreal.EngineDirectory, DirectoryReference.FromFile(rawProjectPath), null);

			// instead of using .ToDictionary, we do this in a loop so that the non-engine plugins replace engine plugins with the same name
			Dictionary<string, PluginInfo> allPlugins = new(StringComparer.OrdinalIgnoreCase);
			foreach (PluginInfo plugin in enabledPlugins)
			{
				// if we don't already have it, or we do but this one is in the game directory, use it
				if (!allPlugins.ContainsKey(plugin.Name) || plugin.File.IsUnderDirectory(DirectoryReference.FromFile(rawProjectPath)))
				{
					allPlugins[plugin.Name] = plugin;
				}
			}

			// find if there are any plugins enabled or disabled which differ from the default
			string? reason;
			if (RequiresTempTargetForCodePlugin(project, platform, configuration, targetType, allPlugins, out reason, logger))
			{
				outReason = reason;
				return true;
			}

			outReason = null;
			return false;
		}

		/// <summary>
		/// NOTE: This function must mirror FPluginManager::RequiresTempTargetForCodePlugin
		/// </summary>
		static bool RequiresTempTargetForCodePlugin(ProjectDescriptor projectDescriptor, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, TargetType targetType, Dictionary<string, PluginInfo> allPlugins, out string? outReason, ILogger logger)
		{
			PluginReferenceDescriptor? missingPlugin;

			HashSet<string> projectCodePlugins = new(StringComparer.OrdinalIgnoreCase);
			if (!GetCodePluginsForTarget(projectDescriptor, platform, configuration, targetType, projectCodePlugins, allPlugins, out missingPlugin, logger))
			{
				outReason = String.Format("{0} plugin is referenced by target but not found", missingPlugin!.Name);
				return true;
			}

			HashSet<string> defaultCodePlugins = new(StringComparer.OrdinalIgnoreCase);
			if (!GetCodePluginsForTarget(null, platform, configuration, targetType, defaultCodePlugins, allPlugins, out missingPlugin, logger))
			{
				outReason = String.Format("{0} plugin is referenced by the default target but not found", missingPlugin!.Name);
				return true;
			}

			foreach (string projectCodePlugin in projectCodePlugins)
			{
				if (!defaultCodePlugins.Contains(projectCodePlugin))
				{
					outReason = String.Format("{0} plugin is enabled", projectCodePlugin);
					return true;
				}
			}

			foreach (string defaultCodePlugin in defaultCodePlugins)
			{
				if (!projectCodePlugins.Contains(defaultCodePlugin))
				{
					outReason = String.Format("{0} plugin is disabled", defaultCodePlugin);
					return true;
				}
			}

			outReason = null;
			return false;
		}

		/// <summary>
		/// NOTE: This function must mirror FPluginManager::GetCodePluginsForTarget
		/// </summary>
		static bool GetCodePluginsForTarget(ProjectDescriptor? projectDescriptor, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, TargetType targetType, HashSet<string> codePluginNames, Dictionary<string, PluginInfo> allPlugins, out PluginReferenceDescriptor? outMissingPlugin, ILogger logger)
		{
			bool loadPluginsForTargetPlatforms = (targetType == TargetType.Editor);

			// Map of all enabled plugins
			Dictionary<string, PluginInfo> enabledPlugins = new(StringComparer.OrdinalIgnoreCase);

			// Keep a set of all the plugin names that have been configured. We read configuration data from different places, but only configure a plugin from the first place that it's referenced.
			HashSet<string> configuredPluginNames = new(StringComparer.OrdinalIgnoreCase);

			bool allowEnginePluginsEnabledByDefault = true;

			// Find all the plugin references in the project file
			if (projectDescriptor != null)
			{
				allowEnginePluginsEnabledByDefault = !projectDescriptor.DisableEnginePluginsByDefault;
				if (projectDescriptor.Plugins != null)
				{
					// Copy the plugin references, since we may modify the project if any plugins are missing
					foreach (PluginReferenceDescriptor pluginReference in projectDescriptor.Plugins)
					{
						if (!configuredPluginNames.Contains(pluginReference.Name))
						{
							PluginReferenceDescriptor? missingPlugin;
							if (!ConfigureEnabledPluginForTarget(pluginReference, null, platform, configuration, targetType, loadPluginsForTargetPlatforms, allPlugins, enabledPlugins, out missingPlugin, logger))
							{
								outMissingPlugin = missingPlugin;
								return false;
							}
							configuredPluginNames.Add(pluginReference.Name);
						}
					}
				}
			}

			// Add the plugins which are enabled by default
			foreach (KeyValuePair<string, PluginInfo> pluginPair in allPlugins)
			{
				if (pluginPair.Value.IsEnabledByDefault(allowEnginePluginsEnabledByDefault) && !configuredPluginNames.Contains(pluginPair.Key))
				{
					PluginReferenceDescriptor? missingPlugin;
					if (!ConfigureEnabledPluginForTarget(new PluginReferenceDescriptor(pluginPair.Key, null, true), null, platform, configuration, targetType, loadPluginsForTargetPlatforms, allPlugins, enabledPlugins, out missingPlugin, logger))
					{
						outMissingPlugin = missingPlugin;
						return false;
					}
					configuredPluginNames.Add(pluginPair.Key);
				}
			}

			// Figure out which plugins have code 
			bool buildDeveloperTools = (targetType == TargetType.Editor || targetType == TargetType.Program || (configuration != UnrealTargetConfiguration.Test && configuration != UnrealTargetConfiguration.Shipping));
			bool requiresCookedData = (targetType != TargetType.Editor);
			foreach (KeyValuePair<string, PluginInfo> pair in enabledPlugins)
			{
				if (pair.Value.Descriptor.Modules != null)
				{
					foreach (ModuleDescriptor module in pair.Value.Descriptor.Modules)
					{
						if (module.IsCompiledInConfiguration(platform, configuration, "", targetType, buildDeveloperTools, requiresCookedData))
						{
							codePluginNames.Add(pair.Key);
							break;
						}
					}
				}
			}

			outMissingPlugin = null;
			return true;
		}

		/// <summary>
		/// NOTE: This function should mirror FPluginManager::ConfigureEnabledPluginForTarget
		/// </summary>
		static bool ConfigureEnabledPluginForTarget(PluginReferenceDescriptor firstReference, string? targetName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, TargetType targetType, bool loadPluginsForTargetPlatforms, Dictionary<string, PluginInfo> allPlugins, Dictionary<string, PluginInfo> enabledPlugins, out PluginReferenceDescriptor? outMissingPlugin, ILogger logger)
		{
			if (!enabledPlugins.ContainsKey(firstReference.Name))
			{
				// Set of plugin names we've added to the queue for processing
				HashSet<string> newPluginNames = new(StringComparer.OrdinalIgnoreCase);
				newPluginNames.Add(firstReference.Name);

				// Queue of plugin references to consider
				List<PluginReferenceDescriptor> newPluginReferences = [firstReference];

				// Loop through the queue of plugin references that need to be enabled, queuing more items as we go
				for (int idx = 0; idx < newPluginReferences.Count; idx++)
				{
					PluginReferenceDescriptor reference = newPluginReferences[idx];

					// Check if the plugin is required for this platform
					if (!reference.IsEnabledForPlatform(platform) || !reference.IsEnabledForTargetConfiguration(configuration) || !reference.IsEnabledForTarget(targetType))
					{
						logger.LogDebug("Ignoring plugin '{Arg0}' for platform/configuration", reference.Name);
						continue;
					}

					// Check if the plugin is required for this platform
					if (!loadPluginsForTargetPlatforms && !reference.IsSupportedTargetPlatform(platform))
					{
						logger.LogDebug("Ignoring plugin '{Arg0}' due to unsupported platform", reference.Name);
						continue;
					}

					// Find the plugin being enabled
					PluginInfo? plugin;
					if (!allPlugins.TryGetValue(reference.Name, out plugin))
					{
						// Ignore any optional plugins
						if (reference.Optional)
						{
							logger.LogDebug("Ignored optional reference to '{Plugin}' plugin; plugin was not found.", reference.Name);
							continue;
						}

						// Add it to the missing list
						outMissingPlugin = reference;
						return false;
					}

					// Check the plugin supports this platform
					if (!loadPluginsForTargetPlatforms && !plugin.Descriptor.SupportsTargetPlatform(platform))
					{
						logger.LogDebug("Ignoring plugin '{Arg0}' due to unsupported platform in plugin descriptor", reference.Name);
						continue;
					}

					// Check that this plugin supports the current program
					if (targetType == TargetType.Program && !plugin.Descriptor.SupportedPrograms!.Contains(targetName))
					{
						logger.LogDebug("Ignoring plugin '{Arg0}' due to absence from the supported programs list", reference.Name);
						continue;
					}

					// Add references to all its dependencies
					if (plugin.Descriptor.Plugins != null)
					{
						foreach (PluginReferenceDescriptor nextReference in plugin.Descriptor.Plugins)
						{
							if (!enabledPlugins.ContainsKey(nextReference.Name) && !newPluginNames.Contains(nextReference.Name))
							{
								newPluginNames.Add(nextReference.Name);
								newPluginReferences.Add(nextReference);
							}
						}
					}

					// Add the plugin
					enabledPlugins.Add(plugin.Name, plugin);
				}
			}

			outMissingPlugin = null;
			return true;
		}
		#endregion
	}
}
