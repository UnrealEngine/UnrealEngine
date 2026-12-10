// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Class which compiles (and caches) rules assemblies for different folders.
	/// </summary>
	public static class RulesCompiler
	{
		/// <summary>
		/// 
		/// </summary>
		const string FrameworkAssemblyExtension = ".dll";

		/// <summary>
		/// 
		/// </summary>
		const BuildSettingsVersion DefaultEngineBuildSettingsVersion = BuildSettingsVersion.Latest;

		/// <summary>
		/// Find all the module rules files under a given directory
		/// </summary>
		/// <param name="baseDirectory">The directory to search under</param>
		/// <param name="moduleContext">The module context for each found rules instance</param>
		/// <param name="moduleFileToContext">Map of module files to their context</param>
		private static void AddModuleRulesWithContext(DirectoryReference baseDirectory, ModuleRulesContext moduleContext, Dictionary<FileReference, ModuleRulesContext> moduleFileToContext)
		{
			IReadOnlyList<FileReference> rulesFiles = Rules.Get([baseDirectory], Rules.RulesFileType.Module);
			foreach (FileReference rulesFile in rulesFiles)
			{
				moduleFileToContext[rulesFile] = moduleContext;
			}
		}

		/// <summary>
		/// Lock for creating engine rule assembly
		/// </summary>
		private static readonly Lock s_engineRulesAssemblyLock = new();

		/// <summary>
		/// The cached rules assembly for engine modules and targets.
		/// </summary>
		private static RulesAssembly? s_engineRulesAssembly;

		/// <summary>
		/// Map of assembly names we've already compiled and loaded to their Assembly and list of game folders.  This is used to prevent
		/// trying to recompile the same assembly when ping-ponging between different types of targets
		/// </summary>
		private static readonly ConcurrentDictionary<FileReference, Lazy<RulesAssembly>> s_loadedAssemblyMap = new();

		/// <summary>
		/// Creates the engine rules assembly
		/// </summary>
		/// <param name="usePrecompiled">Whether to use a precompiled engine</param>
		/// <param name="skipCompile">Whether to skip compilation for this assembly</param>
		/// <param name="forceCompile">Whether to always compile this assembly</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>New rules assembly</returns>
		public static RulesAssembly CreateEngineRulesAssembly(bool usePrecompiled, bool skipCompile, bool forceCompile, ILogger logger)
		{
			lock (s_engineRulesAssemblyLock)
			{
				if (s_engineRulesAssembly == null)
				{
					// Prevent multiple conflicting processes building rules assembly at the same time
					using IDisposable _ = SingleInstanceMutex.Acquire(GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_CreateTargetRulesAssembly", Unreal.EngineDirectory));
					{
						List<PluginInfo> enginePlugins = [];
						List<PluginInfo> marketplacePlugins = [];
						{
							using TelemetrySpan span = UbtTracer.StartActiveSpan("EngineRulesPlugins");
							DirectoryReference marketplaceDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Plugins", "Marketplace");
							foreach (PluginInfo pluginInfo in Plugins.ReadEnginePlugins(Unreal.EngineDirectory))
							{
								if (pluginInfo.File.IsUnderDirectory(marketplaceDirectory))
								{
									marketplacePlugins.Add(pluginInfo);
								}
								else
								{
									enginePlugins.Add(pluginInfo);
								}
							}
						}
						s_engineRulesAssembly = CreateEngineRulesAssemblyInternal(Unreal.GetExtensionDirs(Unreal.EngineDirectory), ProjectFileGenerator.EngineRulesAssemblyName, enginePlugins, Unreal.IsEngineInstalled() || usePrecompiled, skipCompile, forceCompile, null, logger);

						if (marketplacePlugins.Count > 0)
						{
							s_engineRulesAssembly = CreateMarketplaceRulesAssembly(marketplacePlugins, Unreal.IsEngineInstalled() || usePrecompiled, skipCompile, forceCompile, s_engineRulesAssembly, logger);
						}
					}
				}
				return s_engineRulesAssembly;
			}
		}

		/// <summary>
		/// Creates a rules assembly
		/// </summary>
		/// <param name="rootDirectories">The root directories to create rules for</param>
		/// <param name="assemblyPrefix">A prefix for the assembly file name</param>
		/// <param name="plugins">List of plugins to include in this assembly</param>
		/// <param name="readOnly">Whether the assembly should be marked as installed</param>
		/// <param name="skipCompile">Whether to skip compilation for this assembly</param>
		/// <param name="forceCompile">Whether to always compile this assembly</param>
		/// <param name="parent">The parent rules assembly</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>New rules assembly</returns>
		private static RulesAssembly CreateEngineRulesAssemblyInternal(List<DirectoryReference> rootDirectories, string assemblyPrefix, IReadOnlyList<PluginInfo> plugins, bool readOnly, bool skipCompile, bool forceCompile, RulesAssembly? parent, ILogger logger)
		{
			// Scope hierarchy
			RulesScope scope = new("Engine", null);
			RulesScope pluginsScope = new("Engine Plugins", scope);
			RulesScope programsScope = new("Engine Programs", pluginsScope);

			// Find the shared modules, excluding the programs directory. These are used to create an assembly with the bContainsEngineModules flag set to true.
			Dictionary<FileReference, ModuleRulesContext> moduleFileToContext = [];
			ModuleRulesContext defaultModuleContext = new(scope, rootDirectories[0]);
			List<FileReference> programTargetFiles = [];

			// We want to prefetch the directories in one call to make it go as wide as possible against filesystem.
			// Only the root directories' searches can be saved between processes, one file each.
			{
				using TelemetrySpan fdt = UbtTracer.StartActiveSpan("EngineRulesFetchDirs");

				List<DirectoryReference> populateDirs = [];
				foreach (PluginInfo info in plugins)
				{
					populateDirs.Add(DirectoryReference.Combine(info.Directory, "Source"));
					populateDirs.Add(DirectoryReference.Combine(info.Directory, "Tests"));
					foreach (FileReference childFile in info.ChildFiles)
					{
						populateDirs.Add(DirectoryReference.Combine(childFile.Directory, "Source"));
						populateDirs.Add(DirectoryReference.Combine(childFile.Directory, "Tests"));
					}
				}

				List<DirectoryReference> rootPopulateDirs = [];
				foreach (DirectoryReference rootDirectory in rootDirectories)
				{
					rootPopulateDirs.Add(DirectoryReference.Combine(rootDirectory, "Source"));
					rootPopulateDirs.Add(DirectoryReference.Combine(rootDirectory, "Shaders"));
				}
				Rules.Populate(rootPopulateDirs, populateDirs);
			}

			foreach (DirectoryReference rootDirectory in rootDirectories)
			{
				using (UbtTracer.StartActiveSpan("Finding engine modules"))
				{
					static void AddEngineModuleRulesWithContext(DirectoryReference baseDirectory, string subDirectoryName, ModuleRulesContext baseModuleContext, UHTModuleType? defaultUHTModuleType, Dictionary<FileReference, ModuleRulesContext> moduleFileToContext)
					{
						DirectoryReference directory = DirectoryReference.Combine(baseDirectory, subDirectoryName);
						if (DirectoryLookupCache.DirectoryExists(directory))
						{
							ModuleRulesContext moduleContext = new(baseModuleContext) { DefaultUHTModuleType = defaultUHTModuleType, CanHotReload = true };

							IReadOnlyList<FileReference> rulesFiles = Rules.Get([directory], Rules.RulesFileType.Module);
							foreach (FileReference rulesFile in rulesFiles)
							{
								moduleFileToContext[rulesFile] = moduleContext;
							}
						}
					}

					DirectoryReference sourceDirectory = DirectoryReference.Combine(rootDirectory, "Source");

					AddEngineModuleRulesWithContext(sourceDirectory, "Runtime", defaultModuleContext, UHTModuleType.EngineRuntime, moduleFileToContext);
					AddEngineModuleRulesWithContext(sourceDirectory, "Developer", defaultModuleContext, UHTModuleType.EngineDeveloper, moduleFileToContext);
					AddEngineModuleRulesWithContext(sourceDirectory, "Editor", defaultModuleContext, UHTModuleType.EngineEditor, moduleFileToContext);
					AddEngineModuleRulesWithContext(sourceDirectory, "ThirdParty", defaultModuleContext, UHTModuleType.EngineThirdParty, moduleFileToContext);
					AddEngineModuleRulesWithContext(rootDirectory, "Shaders", defaultModuleContext, UHTModuleType.EngineThirdParty, moduleFileToContext);
				}
			}

			// Add all the plugin modules too (don't need to loop over RootDirectories since the plugins come in already found
			using (UbtTracer.StartActiveSpan("Finding plugin modules"))
			{
				ModuleRulesContext pluginsModuleContext = new(pluginsScope, rootDirectories[0]);
				pluginsModuleContext.CanHotReload = true;
				FindModuleRulesForPlugins(plugins, pluginsModuleContext, moduleFileToContext);
				// Plugin test target rules only
				FindTestRulesForPlugins(plugins, pluginsModuleContext, moduleFileToContext, programTargetFiles);
			}

			// Create the assembly
			using TelemetrySpan erat = UbtTracer.StartActiveSpan("EngineRulesAssembly");
			DirectoryReference assemblyDir = rootDirectories[0];
			FileReference engineAssemblyFileName = FileReference.Combine(assemblyDir, "Intermediate", "Build", "BuildRules", assemblyPrefix + "Rules" + FrameworkAssemblyExtension);
			RulesAssembly engineAssembly = new(scope, rootDirectories, plugins, moduleFileToContext, [], engineAssemblyFileName, containsEngineModules: true, defaultBuildSettings: DefaultEngineBuildSettingsVersion, readOnly: readOnly, skipCompile: skipCompile, forceCompile: forceCompile, parent: parent, logger: logger);
			erat.End();

			using TelemetrySpan prat = UbtTracer.StartActiveSpan("ProgramRulesAssembly");
			Dictionary<FileReference, ModuleRulesContext> programModuleFiles = [];
			foreach (DirectoryReference rootDirectory in rootDirectories)
			{
				DirectoryReference sourceDirectory = DirectoryReference.Combine(rootDirectory, "Source");
				DirectoryReference programsDirectory = DirectoryReference.Combine(sourceDirectory, "Programs");

				// Also create a scope for them, and update the UHT module type
				ModuleRulesContext programsModuleContext = new(programsScope, rootDirectory);
				programsModuleContext.DefaultUHTModuleType = UHTModuleType.Program;

				using (UbtTracer.StartActiveSpan("Finding program modules"))
				{
					// Find all the rules files
					AddModuleRulesWithContext(programsDirectory, programsModuleContext, programModuleFiles);
				}

				using (UbtTracer.StartActiveSpan("Finding program targets"))
				{
					programTargetFiles.AddRange(Rules.Get([sourceDirectory], Rules.RulesFileType.Target));
				}
			}

			// Create a path to the assembly that we'll either load or compile
			FileReference programAssemblyFileName = FileReference.Combine(assemblyDir, "Intermediate", "Build", "BuildRules", assemblyPrefix + "ProgramRules" + FrameworkAssemblyExtension);
			RulesAssembly programAssembly = new(programsScope, rootDirectories, new List<PluginInfo>().AsReadOnly(), programModuleFiles, programTargetFiles, programAssemblyFileName, containsEngineModules: false, defaultBuildSettings: DefaultEngineBuildSettingsVersion, readOnly: readOnly, skipCompile: skipCompile, forceCompile: forceCompile, parent: engineAssembly, logger: logger);

			// Return the combined assembly
			return programAssembly;
		}

		/// <summary>
		/// Creates a rules assembly
		/// </summary>
		/// <param name="plugins">List of plugins to include in this assembly</param>
		/// <param name="readOnly">Whether the assembly should be marked as installed</param>
		/// <param name="skipCompile">Whether to skip compilation for this assembly</param>
		/// <param name="forceCompile">Whether to always compile this assembly</param>
		/// <param name="parent">The parent rules assembly</param>
		/// <param name="logger"></param>
		/// <returns>New rules assembly</returns>
		private static RulesAssembly CreateMarketplaceRulesAssembly(IReadOnlyList<PluginInfo> plugins, bool readOnly, bool skipCompile, bool forceCompile, RulesAssembly parent, ILogger logger)
		{
			RulesScope marketplaceScope = new("Marketplace", parent._scope);

			// We want to prefetch the directories in one call to make it go as wide as possible against filesystem
			{
				List<DirectoryReference> populateDirs = [];
				foreach (PluginInfo info in plugins)
				{
					populateDirs.Add(DirectoryReference.Combine(info.Directory, "Source"));
					populateDirs.Add(DirectoryReference.Combine(info.Directory, "Tests"));
					foreach (FileReference childFile in info.ChildFiles)
					{
						populateDirs.Add(DirectoryReference.Combine(childFile.Directory, "Source"));
						populateDirs.Add(DirectoryReference.Combine(childFile.Directory, "Tests"));
					}
				}
				Rules.PopulateWithoutSaving(populateDirs);
			}

			// Add all the plugin modules too (don't need to loop over RootDirectories since the plugins come in already found
			Dictionary<FileReference, ModuleRulesContext> moduleFileToContext = [];
			using (UbtTracer.StartActiveSpan("Finding marketplace plugin modules"))
			{
				ModuleRulesContext pluginsModuleContext = new(marketplaceScope, Unreal.EngineDirectory);
				FindModuleRulesForPlugins(plugins, pluginsModuleContext, moduleFileToContext);
			}

			// Create the assembly
			FileReference assemblyFileName = FileReference.Combine(Unreal.WritableEngineDirectory, "Intermediate", "Build", "BuildRules", "MarketplaceRules.dll");
			return new RulesAssembly(marketplaceScope, [DirectoryReference.Combine(Unreal.EngineDirectory, "Plugins", "Marketplace")], plugins, moduleFileToContext, [], assemblyFileName, containsEngineModules: true, defaultBuildSettings: null, readOnly: readOnly, skipCompile: skipCompile, forceCompile: forceCompile, parent: parent, logger: logger);
		}

		/// <summary>
		/// Creates a rules assembly with the given parameters.
		/// </summary>
		/// <param name="projectFileName">The project file to create rules for. Null for the engine.</param>
		/// <param name="usePrecompiled">Whether to use a precompiled engine</param>
		/// <param name="skipCompile">Whether to skip compilation for this assembly</param>
		/// <param name="forceCompile">Whether to always compile this assembly</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>New rules assembly</returns>
		public static RulesAssembly CreateProjectRulesAssembly(FileReference projectFileName, bool usePrecompiled, bool skipCompile, bool forceCompile, ILogger logger)
		{
			// Check if there's an existing assembly for this project
			return s_loadedAssemblyMap.GetOrAdd(projectFileName, new Lazy<RulesAssembly>(() =>
			{
				// Prevent multiple conflicting processes building rules assembly at the same time
				using IDisposable _ = SingleInstanceMutex.Acquire(GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_CreateTargetRulesAssembly", projectFileName));

				logger.LogTrace("Creating project rules assembly for {Project}...", projectFileName);

				ProjectDescriptor project = ProjectDescriptor.FromFile(projectFileName);

				// Create the parent assembly
				RulesAssembly parent = CreateEngineRulesAssembly(usePrecompiled, skipCompile, forceCompile, logger);

				using TelemetrySpan ite = UbtTracer.StartActiveSpan("ProjectRulesAssembly");

				DirectoryReference mainProjectDirectory = projectFileName.Directory;
				//DirectoryReference MainProjectSourceDirectory = DirectoryReference.Combine(MainProjectDirectory, "Source");

				// Create a scope for things in this assembly
				RulesScope scope = new("Project", parent._scope);

				// Create a new context for modules created by this assembly
				ModuleRulesContext defaultModuleContext = new(scope, mainProjectDirectory);
				defaultModuleContext.CanBuildDebugGame = true;
				defaultModuleContext.CanHotReload = true;
				defaultModuleContext.ClassifyAsGameModuleForUHT = true;
				defaultModuleContext.CanUseForSharedPCH = false;

				// gather modules from project and platforms
				Dictionary<FileReference, ModuleRulesContext> moduleFiles = [];
				List<FileReference> targetFiles = [];

				// Find all the project directories
				List<DirectoryReference> projectDirectories = Unreal.GetExtensionDirs(projectFileName.Directory);
				if (project.AdditionalRootDirectories != null)
				{
					projectDirectories.AddRange(project.AdditionalRootDirectories);
				}

				// Find all the project plugins
				List<PluginInfo> projectPlugins = [.. Plugins.ReadProjectPlugins(mainProjectDirectory)];

				// Add the project's additional plugin directories plugins too
				if (project.AdditionalPluginDirectories != null)
				{
					foreach (DirectoryReference additionalPluginDirectory in project.AdditionalPluginDirectories)
					{
						projectPlugins.AddRange(Plugins.ReadAdditionalPlugins(additionalPluginDirectory, logger));
					}
				}

				// We want to prefetch the directories in one call to make it go as wide as possible against filesystem.
				// Only the project directories' Source searches can be saved between processes, one file each.
				{
					List<DirectoryReference> populateDirs = [];
					foreach (PluginInfo info in projectPlugins)
					{
						populateDirs.Add(DirectoryReference.Combine(info.Directory, "Source"));
						populateDirs.Add(DirectoryReference.Combine(info.Directory, "Tests"));
						foreach (FileReference childFile in info.ChildFiles)
						{
							populateDirs.Add(DirectoryReference.Combine(childFile.Directory, "Source"));
							populateDirs.Add(DirectoryReference.Combine(childFile.Directory, "Tests"));
						}
					}
					foreach (DirectoryReference rootDirectory in projectDirectories)
					{
						populateDirs.Add(DirectoryReference.Combine(rootDirectory, "Intermediate", "Source"));
					}
					Rules.Populate(projectDirectories.Select(x => DirectoryReference.Combine(x, "Source")), populateDirs);
				}

				// Find all the rules/plugins under the project source directories
				foreach (DirectoryReference projectDirectory in projectDirectories)
				{
					DirectoryReference projectSourceDirectory = DirectoryReference.Combine(projectDirectory, "Source");
					AddModuleRulesWithContext(projectSourceDirectory, defaultModuleContext, moduleFiles);
					targetFiles.AddRange(Rules.Get([projectSourceDirectory], Rules.RulesFileType.Target));
				}

				logger.LogTrace(" Found {Count} Plugins:", projectPlugins.Count);
				projectPlugins.ForEach(x => { logger.LogTrace("  {Plugin}", x.File); });

				// Find all the plugin module rules as well as plugin test target and module rules
				FindModuleRulesForPlugins(projectPlugins, defaultModuleContext, moduleFiles);
				FindTestRulesForPlugins(projectPlugins, defaultModuleContext, moduleFiles, targetFiles);

				logger.LogTrace(" Found {Count} Modules:", moduleFiles.Count);
				foreach (KeyValuePair<FileReference, ModuleRulesContext> item in moduleFiles)
				{
					logger.LogTrace("  {Module}", item.Key);
				}

				// Add the games project's intermediate source folder
				DirectoryReference projectIntermediateSourceDirectory = DirectoryReference.Combine(mainProjectDirectory, "Intermediate", "Source");
				if (DirectoryReference.Exists(projectIntermediateSourceDirectory))
				{
					AddModuleRulesWithContext(projectIntermediateSourceDirectory, defaultModuleContext, moduleFiles);
					targetFiles.AddRange(Rules.Get([projectIntermediateSourceDirectory], Rules.RulesFileType.Target));
				}

				RulesAssembly projectRulesAssembly;
				// Compile the assembly. If there are no module or target files, just use the parent assembly.
				FileReference assemblyFileName = FileReference.Combine(mainProjectDirectory, "Intermediate", "Build", "BuildRules", projectFileName.GetFileNameWithoutExtension() + "ModuleRules" + FrameworkAssemblyExtension);
				if (moduleFiles.Count == 0 && targetFiles.Count == 0 && projectPlugins.Count == 0)
				{
					projectRulesAssembly = parent;
				}
				else
				{
					projectRulesAssembly = new RulesAssembly(scope, [mainProjectDirectory], projectPlugins, moduleFiles, targetFiles, assemblyFileName, containsEngineModules: false, defaultBuildSettings: null, readOnly: Unreal.IsProjectInstalled(), skipCompile: skipCompile, forceCompile: forceCompile, parent: parent, logger: logger);
				}
				return projectRulesAssembly;
			})).Value;
		}

		/// <summary>
		/// Creates a rules assembly with the given parameters.
		/// </summary>
		/// <param name="pluginFileName">The plugin file to create rules for</param>
		/// <param name="skipCompile">Whether to skip compilation for this assembly</param>
		/// <param name="forceCompile">Whether to always compile this assembly</param>
		/// <param name="parent">The parent rules assembly</param>
		/// <param name="buildPluginAsLocal">Whether the plugin should be built as though it is a local plugin.</param>
		/// <param name="containsEngineModules">Whether the plugin contains engine modules. Used to initialize the default value for ModuleRules.bTreatAsEngineModule.</param>
		/// <param name="logger">Logger for ouptut</param>
		/// <returns>The new rules assembly</returns>
		public static RulesAssembly CreatePluginRulesAssembly(FileReference pluginFileName, bool skipCompile, bool forceCompile, RulesAssembly parent, bool buildPluginAsLocal, bool containsEngineModules, ILogger logger)
		{
			// Check if there's an existing assembly for this project
			return s_loadedAssemblyMap.GetOrAdd(pluginFileName, new Lazy<RulesAssembly>(() =>
			{
				// Prevent multiple conflicting processes building rules assembly at the same time
				using IDisposable _ = SingleInstanceMutex.Acquire(GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_CreateTargetRulesAssembly", pluginFileName));

				logger.LogTrace("Creating plugin rules assembly for {Plugin}...", pluginFileName);

				// Find all the rules source files
				Dictionary<FileReference, ModuleRulesContext> moduleFiles = [];
				List<FileReference> targetFiles = [];

				// Create a list of plugins for this assembly. We need to override the parent plugin, if it exists, due to overriding the
				// setting for bClassifyAsGameModuleForUHT below.
				List<PluginInfo> foreignPlugins = [];
				if (!parent.EnumeratePlugins().Any(x => x.ChoiceVersion != null && x.ChoiceVersion.File == pluginFileName && x.ChoiceVersion.Type == PluginType.Engine))
				{
					PluginInfo foreignPluginInfo = new(pluginFileName, PluginType.External)
					{
						ExplicitPluginTarget = true
					};
					foreignPlugins.Add(foreignPluginInfo);
				}

				logger.LogTrace(" Found {Count} ForeignPlugins:", foreignPlugins.Count);
				foreignPlugins.ForEach(x => { logger.LogTrace("  {ForeignPlugin}", x.File); });

				// Create a new scope for the plugin. It should not reference anything else.
				RulesScope scope = new("Plugin", parent._scope);

				// Find all the modules
				ModuleRulesContext pluginModuleContext = new(scope, pluginFileName.Directory);
				pluginModuleContext.ClassifyAsGameModuleForUHT = !containsEngineModules;
				if (buildPluginAsLocal)
				{
					pluginModuleContext.CanBuildDebugGame = true;
					pluginModuleContext.CanHotReload = true;
					pluginModuleContext.ClassifyAsGameModuleForUHT = true;
					pluginModuleContext.CanUseForSharedPCH = false;
				}
				FindModuleRulesForPlugins(foreignPlugins, pluginModuleContext, moduleFiles);

				logger.LogTrace(" Found {Count} Modules:", moduleFiles.Count);
				foreach (KeyValuePair<FileReference, ModuleRulesContext> item in moduleFiles)
				{
					logger.LogTrace("  {Module}", item.Key);
				}

				// Compile the assembly
				FileReference assemblyFileName = FileReference.Combine(pluginFileName.Directory, "Intermediate", "Build", "BuildRules", Path.GetFileNameWithoutExtension(pluginFileName.FullName) + "ModuleRules" + FrameworkAssemblyExtension);
				return new RulesAssembly(scope, [pluginFileName.Directory], foreignPlugins, moduleFiles, targetFiles, assemblyFileName, containsEngineModules, defaultBuildSettings: null, readOnly: false, skipCompile: skipCompile, forceCompile: forceCompile, parent: parent, logger: logger);
			})).Value;
		}

		/// <summary>
		/// Compile a rules assembly for the current target
		/// </summary>
		/// <param name="projectFile">The project file being compiled</param>
		/// <param name="targetName">The target being built</param>
		/// <param name="skipRulesCompile">Whether to skip compiling any rules assemblies</param>
		/// <param name="forceRulesCompile">Whether to always compile all rules assemblies</param>
		/// <param name="usePrecompiled">Whether to use a precompiled engine build</param>
		/// <param name="foreignPlugin">Foreign plugin to be compiled</param>
		/// <param name="buildPluginAsLocal">Whether the plugin should be built as though it is a local plugin</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>The compiled rules assembly</returns>
		public static RulesAssembly CreateTargetRulesAssembly(FileReference? projectFile, string targetName, bool skipRulesCompile, bool forceRulesCompile, bool usePrecompiled, FileReference? foreignPlugin, bool buildPluginAsLocal, ILogger logger)
		{
			RulesAssembly rulesAssembly;
			if (projectFile != null)
			{
				rulesAssembly = CreateProjectRulesAssembly(projectFile, usePrecompiled, skipRulesCompile, forceRulesCompile, logger);
			}
			else
			{
				rulesAssembly = CreateEngineRulesAssembly(usePrecompiled, skipRulesCompile, forceRulesCompile, logger);
			}
			if (foreignPlugin != null)
			{
				rulesAssembly = CreatePluginRulesAssembly(foreignPlugin, skipRulesCompile, forceRulesCompile, rulesAssembly, buildPluginAsLocal, true, logger);
			}
			return rulesAssembly;
		}

		/// <summary>
		/// Finds all the module rules for plugins under the given directory.
		/// </summary>
		/// <param name="plugins">The list of plugins to search modules for</param>
		/// <param name="defaultContext">The default context for any files that are enumerated</param>
		/// <param name="moduleFileToContext">Dictionary which is filled with mappings from the module file to its corresponding context</param>
		private static void FindModuleRulesForPlugins(IReadOnlyList<PluginInfo> plugins, ModuleRulesContext defaultContext, Dictionary<FileReference, ModuleRulesContext> moduleFileToContext)
		{
			foreach (PluginInfo plugin in plugins)
			{
				FindModuleRulesForPluginInFolder(plugin, "Source", defaultContext, moduleFileToContext);
			}
		}

		/// <summary>
		/// Finds all the module and target rules for plugins' tests.
		/// </summary>
		/// <param name="plugins">The list of plugins to search test rules for</param>
		/// <param name="defaultContext">The default context for any files that are enumerated</param>
		/// <param name="moduleFileToContext">Dictionary which is filled with mappings from the module file to its corresponding context</param>
		/// <param name="targetFiles">List of target files to add test target rules to</param>
		private static void FindTestRulesForPlugins(IReadOnlyList<PluginInfo> plugins, ModuleRulesContext defaultContext, Dictionary<FileReference, ModuleRulesContext> moduleFileToContext, List<FileReference> targetFiles)
		{
			foreach (PluginInfo plugin in plugins)
			{
				FindModuleRulesForPluginInFolder(plugin, "Tests", defaultContext, moduleFileToContext);
				targetFiles.AddRange(Rules.Get([DirectoryReference.Combine(plugin.Directory, "Tests")], Rules.RulesFileType.Target));
			}
		}

		/// <summary>
		/// Finds all the module rules for a given plugin in a specified folder.
		/// </summary>
		/// <param name="plugin">The plugin to search module rules for</param>
		/// <param name="folder">The folder relative to the plugin root to look into, usually "Source" or "Tests"</param>
		/// <param name="defaultContext">The default context for any files that are enumerated</param>
		/// <param name="moduleFileToContext">Dictionary which is filled with mappings from the module file to its corresponding context</param>
		private static void FindModuleRulesForPluginInFolder(PluginInfo plugin, string folder, ModuleRulesContext defaultContext, Dictionary<FileReference, ModuleRulesContext> moduleFileToContext)
		{
			List<FileReference> pluginModuleFiles = [];
			pluginModuleFiles.AddRange(Rules.Get([DirectoryReference.Combine(plugin.Directory, folder)], Rules.RulesFileType.Module));
			foreach (FileReference childFile in plugin.ChildFiles)
			{
				pluginModuleFiles.AddRange(Rules.Get([DirectoryReference.Combine(childFile.Directory, folder)], Rules.RulesFileType.Module));
			}
			foreach (FileReference moduleFile in pluginModuleFiles)
			{
				ModuleRulesContext pluginContext = new(defaultContext);
				pluginContext.DefaultOutputBaseDir = plugin.Directory;
				pluginContext.Plugin = plugin;
				moduleFileToContext[moduleFile] = pluginContext;
			}
		}

		/// <summary>
		/// Gets the filename that declares the given type.
		/// </summary>
		/// <param name="existingType">The type to search for.</param>
		/// <returns>The filename that declared the given type, or null</returns>
		public static string? GetFileNameFromType(Type existingType)
		{
			FileReference? fileName;
			if (s_engineRulesAssembly != null && s_engineRulesAssembly.TryGetFileNameFromType(existingType, out fileName))
			{
				return fileName.FullName;
			}

			foreach (Lazy<RulesAssembly> rulesAssembly in s_loadedAssemblyMap.Values)
			{
				if (rulesAssembly.Value.TryGetFileNameFromType(existingType, out fileName))
				{
					return fileName.FullName;
				}
			}
			return null;
		}
	}
}
