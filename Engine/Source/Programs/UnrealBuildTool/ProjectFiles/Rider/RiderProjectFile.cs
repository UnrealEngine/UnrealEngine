// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	internal class RiderProjectFile : ProjectFile
	{
		private readonly DirectoryReference _rootPath;
		private readonly HashSet<TargetType> _targetTypes;
		private readonly CommandLineArguments _arguments;
		private readonly ProjectGenerationContext _generationContext;

		public RiderProjectFile(FileReference inProjectFilePath, DirectoryReference baseDir,
			DirectoryReference rootPath, HashSet<TargetType> targetTypes, CommandLineArguments arguments, ProjectGenerationContext generationContext)
			: base(inProjectFilePath, baseDir)
		{
			_rootPath = rootPath;
			_targetTypes = targetTypes;
			_arguments = arguments;
			_generationContext = generationContext;
		}

		/// <summary>
		/// Creates one request per JSON file of this project: one for every platform, configuration and target that the Rider matrix includes.
		/// The consumer of a request writes {root}/{Platform}/{Configuration}/{TargetType}/{ProjectName}.json and nothing else
		/// </summary>
		/// <param name="inPlatforms">The platforms to write</param>
		/// <param name="inConfigurations">The configurations to write</param>
		/// <param name="platformProjectGenerators">The platform project generators</param>
		/// <param name="minimize">The style of the JSON files</param>
		/// <param name="requestFinished">Called after a consumer has written its file. It is called from several threads at once, so it must be thread-safe</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>The requests in matrix order, whose consumers return the written file</returns>
		internal IReadOnlyList<ProjectTargetRequest<FileReference>> CreateRequests(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, JsonWriterStyle minimize, System.Action requestFinished, ILogger logger)
		{
			string projectName = ProjectFilePath.GetFileNameWithoutAnyExtensions();
			DirectoryReference projectRootFolder = _rootPath;
			List<ProjectTargetRequest<FileReference>> requests = [];

			List<ProjectTarget> projectTargets = [.. ProjectTargets.OfType<ProjectTarget>()];
			foreach ((UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget projectTarget) in ProjectTargetMatrix.Enumerate(ProjectTargetMatrixPolicy.Rider(_targetTypes), inConfigurations, inPlatforms, projectTargets))
			{
				TargetType targetType = projectTarget.TargetRules?.Type ?? throw new BuildException("Target {0} has no rules", projectTarget.Name);

				bool buildByDefault = ShouldBuildByDefaultForSolutionTargets && projectTarget.SupportedPlatforms.Contains(platform);

				DirectoryReference configurationFolder = DirectoryReference.Combine(projectRootFolder, platform.ToString(), configuration.ToString());

				DirectoryReference targetFolder =
					DirectoryReference.Combine(configurationFolder, targetType.ToString());

				FileReference outputFile = FileReference.Combine(targetFolder, $"{projectName}.json");
				requests.Add(new(CreateKey(projectTarget, platform, configuration, _arguments, _generationContext), model => CreateModuleFilter(model.Binaries), (model, modules) =>
				{
					SerializeTarget(outputFile, model, modules, platformProjectGenerators, minimize, buildByDefault, logger);
					requestFinished();
					return outputFile;
				}));
			}

			return requests;
		}

		/// <summary>
		/// Creates the key of a target for a platform and configuration, with the GenerateProjectFiles rules environment and the arguments of a target descriptor made from the given arguments
		/// </summary>
		/// <param name="projectTarget">The target</param>
		/// <param name="platform">The platform</param>
		/// <param name="configuration">The configuration</param>
		/// <param name="arguments">The command-line arguments, which are not changed</param>
		/// <param name="generationContext">The project generation context of the descriptor</param>
		/// <returns>The key, with the active architectures of the platform and the indices of the arguments that are used</returns>
		internal static TargetKey CreateKey(ProjectTarget projectTarget, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, CommandLineArguments arguments, ProjectGenerationContext generationContext)
		{
			UnrealArchitectures projectArchitectures = UEBuildPlatform
				.GetBuildPlatform(platform)
				.ArchitectureConfig.ActiveArchitectures(projectTarget.UnrealProjectFilePath, projectTarget.Name);
			return new(projectTarget.UnrealProjectFilePath, projectTarget.Name, platform, configuration, projectArchitectures, arguments.GetRawArray(), [.. Enumerable.Range(0, arguments.Count).Where(arguments.HasBeenUsed)], null, UnrealIntermediateEnvironment.GenerateProjectFiles, false, false, generationContext);
		}

		/// <summary>
		/// Creates a module filter that accepts a module only in the first binary that holds a module of its name
		/// </summary>
		/// <param name="binaries">The binaries of the target, in order</param>
		/// <returns>The filter, which only reads a map made before it returns and so can be called from several threads at once</returns>
		internal static Func<UEBuildBinary, UEBuildModuleCPP, bool> CreateModuleFilter(IReadOnlyList<UEBuildBinary> binaries)
		{
			Dictionary<string, UEBuildBinary> firstBinary = [];
			foreach (UEBuildBinary binary in binaries)
			{
				foreach (UEBuildModule module in binary.Modules)
				{
					firstBinary.TryAdd(module.Name, binary);
				}
			}
			return (binary, module) => firstBinary[module.Name] == binary;
		}

		/// <summary>
		/// Gets the private include paths of a module and the user include paths of its compile environment
		/// </summary>
		/// <param name="module">The module, which is not changed</param>
		/// <param name="moduleCompileEnvironment">The compile environment of the module, or null for none</param>
		/// <returns>A new set with the comparer of the module set: the module paths in their order, then the user include paths that the module set lacks</returns>
		internal static HashSet<DirectoryReference> GetPrivateIncludePaths(UEBuildModule module, CppCompileEnvironment? moduleCompileEnvironment)
		{
			HashSet<DirectoryReference> privateIncludePaths = new(module.PrivateIncludePaths, module.PrivateIncludePaths.Comparer);
			if (moduleCompileEnvironment != null)
			{
				privateIncludePaths.UnionWith(moduleCompileEnvironment.UserIncludePaths);
			}
			return privateIncludePaths;
		}

		/// <summary>
		/// Logs two warnings for each failed result, in result order: the target, platform and configuration of its key, then its exception
		/// </summary>
		/// <param name="results">The results</param>
		/// <param name="logger">Logger for output</param>
		internal static void LogFailures(IReadOnlyList<ProjectTargetResult<FileReference>> results, ILogger logger)
		{
			foreach (ProjectTargetResult<FileReference> result in results)
			{
				if ((result.CreateException ?? result.ConsumerException) is Exception ex)
				{
					TargetKey key = result.Request.Key;
					logger.LogWarning("Exception while generating include data for Target:{Target}, Platform: {Platform}, Configuration: {Configuration}", key.TargetName, key.Platform.ToString(), key.Configuration.ToString());
					logger.LogWarning("{Ex}", ex.ToString());
				}
			}
		}

		private void SerializeTarget(FileReference outputFile, TargetModel model, IReadOnlyList<TargetModuleEnvironment> modules, PlatformProjectGeneratorCollection platformProjectGenerators, JsonWriterStyle minimize, bool buildByDefault, ILogger logger)
		{
			DirectoryReference.CreateDirectory(outputFile.Directory);
			using (JsonWriter writer = new(outputFile, minimize))
			{
				ExportTarget(model, modules, writer, platformProjectGenerators, buildByDefault, logger);
			}
		}

		/// <summary>
		/// Write a Target to a JSON writer. Is array is empty, don't write anything
		/// </summary>
		/// <param name="model">The model of the target</param>
		/// <param name="modules">The module environments of the target</param>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="buildByDefault"></param>
		/// <param name="logger">Logger for output</param>
		private void ExportTarget(TargetModel model, IReadOnlyList<TargetModuleEnvironment> modules, JsonWriter writer, PlatformProjectGeneratorCollection platformProjectGenerators, bool buildByDefault, ILogger logger)
		{
			UEBuildTarget target = model.Target;
			ToolchainInfo rootToolchainInfo = GenerateToolchainInfo(target, model.GlobalEnvironment, TargetCompileEnvironments.CreateToolchainDefines(model.GlobalEnvironment, model.ToolChain));

			writer.WriteObjectStart();

			writer.WriteValue("Name", target.TargetName);
			writer.WriteValue("Configuration", target.Configuration.ToString());
			writer.WriteValue("Platform", target.Platform.ToString());
			writer.WriteValue("TargetFile", target.TargetRulesFile.FullName);
			if (target.ProjectFile != null)
			{
				writer.WriteValue("ProjectFile", target.ProjectFile.FullName);
			}

			ExportEnvironmentToJson(model, rootToolchainInfo, writer, platformProjectGenerators, buildByDefault, logger);

			if (target.Binaries.Count != 0)
			{
				writer.WriteArrayStart("Binaries");
				foreach (UEBuildBinary binary in target.Binaries)
				{
					writer.WriteObjectStart();
					ExportBinary(binary, writer);
					writer.WriteObjectEnd();
				}
				writer.WriteArrayEnd();
			}

			Dictionary<UEBuildModuleCPP, TargetModuleEnvironment> moduleEnvironments = modules.ToDictionary(x => x.Module);
			HashSet<string> moduleNames = [];
			writer.WriteObjectStart("Modules");
			foreach (UEBuildBinary binary in target.Binaries)
			{
				foreach (UEBuildModule module in binary.Modules)
				{
					if (moduleNames.Add(module.Name))
					{
						writer.WriteObjectStart(module.Name);
						CppCompileEnvironment? moduleCompileEnvironment = null;
						UEBuildModuleCPP? moduleCpp = module as UEBuildModuleCPP;
						if (moduleCpp != null)
						{
							TargetModuleEnvironment moduleEnvironment = moduleEnvironments[moduleCpp];
							moduleCompileEnvironment = moduleEnvironment.CompileEnvironment;
							ExportModuleCpp(moduleCpp, moduleCompileEnvironment, GenerateToolchainInfo(target, moduleCompileEnvironment, model.GetToolchainDefines(moduleEnvironment)), rootToolchainInfo, writer, logger);
						}
						ExportModule(module, GetPrivateIncludePaths(module, moduleCompileEnvironment), binary.OutputDir, target.GetExecutableDir(), writer, logger);
						writer.WriteObjectEnd();
					}
				}
			}
			writer.WriteObjectEnd();

			ExportPluginsFromTarget(model.Plugins, writer);

			writer.WriteObjectEnd();
		}

		private static void ExportModuleCpp(UEBuildModuleCPP moduleCPP, CppCompileEnvironment moduleCompileEnvironment, ToolchainInfo moduleToolchainInfo, ToolchainInfo rootToolchainInfo, JsonWriter writer, ILogger logger)
		{
			writer.WriteValue("GeneratedCodeDirectory", moduleCPP.GeneratedCodeDirectory != null ? moduleCPP.GeneratedCodeDirectory.FullName : String.Empty);

			if (!moduleToolchainInfo.Equals(rootToolchainInfo))
			{
				writer.WriteObjectStart("ToolchainInfo");
				moduleToolchainInfo.WriteDiff(rootToolchainInfo, writer, logger);
				writer.WriteObjectEnd();
			}

			if (moduleCompileEnvironment.PrecompiledHeaderIncludeFilename != null)
			{
				string correctFilePathPch;
				if (ExtractWrappedIncludeFile(moduleCompileEnvironment.PrecompiledHeaderIncludeFilename, logger, out correctFilePathPch))
				{
					writer.WriteValue("SharedPCHFilePath", correctFilePathPch);
				}
			}
		}

		private static bool ExtractWrappedIncludeFile(FileSystemReference fileRef, ILogger logger, out string correctFilePathPch)
		{
			const string Prefix = "// Generated by UnrealBuildTool (UEBuildModuleCPP.cs) : PCH for ";
			correctFilePathPch = "";
			using StreamReader reader = new(fileRef.FullName);
			string? line = reader.ReadLine();
			if (line != null && line.StartsWith(Prefix, StringComparison.Ordinal))
			{
				correctFilePathPch = line.Substring(Prefix.Length).Trim();
				return true;
			}

			logger.LogDebug("Couldn't extract path to PCH from {FileRef}", fileRef);
			return false;
		}

		/// <summary>
		/// Write a Module to a JSON writer. If array is empty, don't write anything
		/// </summary>
		/// <param name="binaryOutputDir"></param>
		/// <param name="targetOutputDir"></param>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="module"></param>
		/// <param name="privateIncludePaths">The private include paths to write for the module</param>
		/// <param name="logger"></param>
		private static void ExportModule(UEBuildModule module, IEnumerable<DirectoryReference> privateIncludePaths, DirectoryReference binaryOutputDir, DirectoryReference targetOutputDir, JsonWriter writer, ILogger logger)
		{
			writer.WriteValue("Name", module.Name);
			writer.WriteValue("Directory", module.ModuleDirectory.FullName);
			writer.WriteValue("Rules", module.RulesFile.FullName);
			ExportJsonStringArray(writer, "SubRules", module.Rules.SubclassRules);
			writer.WriteValue("PCHUsage", module.Rules.PCHUsage.ToString());

			if (module.Rules.PrivatePCHHeaderFile != null)
			{
				writer.WriteValue("PrivatePCH", FileReference.Combine(module.ModuleDirectory, module.Rules.PrivatePCHHeaderFile).FullName);
			}

			if (module.Rules.SharedPCHHeaderFile != null)
			{
				writer.WriteValue("SharedPCH", FileReference.Combine(module.ModuleDirectory, module.Rules.SharedPCHHeaderFile).FullName);
			}

			ExportJsonModuleArray(writer, "PublicDependencyModules", module.PublicDependencyModules);
			ExportJsonModuleArray(writer, "PublicIncludePathModules", module.PublicIncludePathModules);
			ExportJsonModuleArray(writer, "PrivateDependencyModules", module.PrivateDependencyModules);
			ExportJsonModuleArray(writer, "PrivateIncludePathModules", module.PrivateIncludePathModules);
			ExportJsonModuleArray(writer, "DynamicallyLoadedModules", module.DynamicallyLoadedModules);

			ExportJsonStringArray(writer, "PublicSystemIncludePaths", module.PublicSystemIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicIncludePaths", module.PublicIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "InternalIncludePaths", module.InternalIncludePaths.Select(x => x.FullName));

			ExportJsonStringArray(writer, "LegacyPublicIncludePaths", module.LegacyPublicIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "LegacyParentIncludePaths", module.LegacyParentIncludePaths.Select(x => x.FullName));

			ExportJsonStringArray(writer, "PrivateIncludePaths", privateIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicLibraryPaths", module.PublicSystemLibraryPaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicAdditionalLibraries", module.PublicSystemLibraries.Concat(module.PublicLibraries.Select(x => x.FullName)));
			ExportJsonStringArray(writer, "PublicFrameworks", module.PublicFrameworks);
			ExportJsonStringArray(writer, "PublicWeakFrameworks", module.PublicWeakFrameworks);
			ExportJsonStringArray(writer, "PublicDelayLoadDLLs", module.PublicDelayLoadDLLs);
			ExportJsonStringArray(writer, "PublicDefinitions", module.PublicDefinitions);
			ExportJsonStringArray(writer, "PrivateDefinitions", module.Rules.PrivateDefinitions.Concat(EngineIncludeOrderHelper.GetDeprecationDefines(module.Rules.IncludeOrderVersion)));
			ExportJsonStringArray(writer, "ProjectDefinitions", /* TODO: Add method ShouldAddProjectDefinitions */ !module.Rules.bTreatAsEngineModule ? module.Rules.Target.ProjectDefinitions : []);
			ExportJsonStringArray(writer, "ApiDefinitions", module.GetEmptyApiMacros());
			writer.WriteValue("ShouldAddLegacyPublicIncludePaths", module.Rules.bLegacyPublicIncludePaths);
			writer.WriteValue("ShouldAddLegacyParentIncludePaths", module.Rules.bLegacyParentIncludePaths);

			if (module.Rules.CircularlyReferencedDependentModules.Count != 0)
			{
				writer.WriteArrayStart("CircularlyReferencedModules");
				foreach (string moduleName in module.Rules.CircularlyReferencedDependentModules)
				{
					writer.WriteValue(moduleName);
				}
				writer.WriteArrayEnd();
			}

			if (module.Rules.RuntimeDependencies.Inner.Any())
			{
				// We don't use info from RuntimeDependencies for code analyzes (at the moment)
				// So we're OK with skipping some values if they are not presented
				writer.WriteArrayStart("RuntimeDependencies");
				foreach (ModuleRules.RuntimeDependency runtimeDependency in module.Rules.RuntimeDependencies.Inner)
				{
					writer.WriteObjectStart();

					try
					{
						writer.WriteValue("Path",
							module.ExpandPathVariables(runtimeDependency.Path, binaryOutputDir, targetOutputDir));
					}
					catch (BuildException buildException)
					{
						logger.LogDebug("Value {Value} for module {ModuleName} will not be stored. Reason: {Ex}", "Path", module.Name, buildException);
					}

					if (runtimeDependency.SourcePath != null)
					{
						try
						{
							writer.WriteValue("SourcePath",
								module.ExpandPathVariables(runtimeDependency.SourcePath, binaryOutputDir,
									targetOutputDir));
						}
						catch (BuildException buildException)
						{
							logger.LogDebug("Value {Value} for module {ModuleName} will not be stored. Reason: {Ex}", "SourcePath", module.Name, buildException);
						}
					}

					writer.WriteValue("Type", runtimeDependency.Type.ToString());

					writer.WriteObjectEnd();
				}
				writer.WriteArrayEnd();
			}
		}

		/// <summary>
		/// Write an array of Modules to a JSON writer. If array is empty, don't write anything
		/// </summary>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="arrayName">Name of the array property</param>
		/// <param name="modules">Sequence of Modules to write. May be null.</param>
		private static void ExportJsonModuleArray(JsonWriter writer, string arrayName, IEnumerable<UEBuildModule>? modules)
		{
			if (modules == null || !modules.Any())
			{
				return;
			}

			writer.WriteArrayStart(arrayName);
			foreach (UEBuildModule module in modules)
			{
				writer.WriteValue(module.Name);
			}
			writer.WriteArrayEnd();
		}

		/// <summary>
		/// Write an array of strings to a JSON writer. Ifl array is empty, don't write anything
		/// </summary>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="arrayName">Name of the array property</param>
		/// <param name="strings">Sequence of strings to write. May be null.</param>
		private static void ExportJsonStringArray(JsonWriter writer, string arrayName, IEnumerable<string>? strings)
		{
			if (strings == null || !strings.Any())
			{
				return;
			}

			writer.WriteArrayStart(arrayName);
			foreach (string value in strings)
			{
				writer.WriteValue(value);
			}
			writer.WriteArrayEnd();
		}

		/// <summary>
		/// Write uplugin content to a JSON writer
		/// </summary>
		/// <param name="plugin">Uplugin description</param>
		/// <param name="writer">JSON writer</param>
		private static void ExportPlugin(UEBuildPlugin plugin, JsonWriter writer)
		{
			writer.WriteObjectStart(plugin.Name);

			writer.WriteValue("File", plugin.File.FullName);
			writer.WriteValue("Type", plugin.Type.ToString());
			if (plugin.Dependencies != null && plugin.Dependencies.Count != 0)
			{
				writer.WriteStringArrayField("Dependencies", plugin.Dependencies.Select(it => it.Name));
			}
			if (plugin.Modules.Count != 0)
			{
				writer.WriteStringArrayField("Modules", plugin.Modules.Select(it => it.Name));
			}

			writer.WriteObjectEnd();
		}

		/// <summary>
		/// Write the plugins of a target to JSON writer. Don't write anything if there are no plugins
		/// </summary>
		/// <param name="plugins">The plugins of the target</param>
		/// <param name="writer"></param>
		private static void ExportPluginsFromTarget(IReadOnlyList<UEBuildPlugin> plugins, JsonWriter writer)
		{
			if (plugins.Count == 0)
			{
				return;
			}

			writer.WriteObjectStart("Plugins");
			foreach (UEBuildPlugin plugin in plugins)
			{
				ExportPlugin(plugin, writer);
			}
			writer.WriteObjectEnd();
		}

		/// <summary>
		/// Write information about this binary to a JSON file
		/// </summary>
		/// <param name="binary"></param>
		/// <param name="writer">Writer for this binary's data</param>
		private static void ExportBinary(UEBuildBinary binary, JsonWriter writer)
		{
			writer.WriteValue("File", binary.OutputFilePath.FullName);
			writer.WriteValue("Type", binary.Type.ToString());

			writer.WriteArrayStart("Modules");
			foreach (UEBuildModule module in binary.Modules)
			{
				writer.WriteValue(module.Name);
			}
			writer.WriteArrayEnd();
		}

		/// <summary>
		/// Write C++ toolchain information to JSON writer
		/// </summary>
		/// <param name="model">The model of the target</param>
		/// <param name="rootToolchainInfo">The toolchain information of the global environment</param>
		/// <param name="writer"></param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="buildByDefault"></param>
		/// <param name="logger"></param>
		private void ExportEnvironmentToJson(TargetModel model, ToolchainInfo rootToolchainInfo, JsonWriter writer, PlatformProjectGeneratorCollection platformProjectGenerators, bool buildByDefault, ILogger logger)
		{
			UEBuildTarget target = model.Target;
			CppCompileEnvironment globalCompileEnvironment = model.GlobalEnvironment;

			writer.WriteObjectStart("ToolchainInfo");
			rootToolchainInfo.WriteAllFields(writer, logger);
			writer.WriteObjectEnd();

			ExportBuildInfo(writer, target, platformProjectGenerators, buildByDefault, logger);

			writer.WriteArrayStart("EnvironmentIncludePaths");
			foreach (DirectoryReference path in globalCompileEnvironment.UserIncludePaths)
			{
				writer.WriteValue(path.FullName);
			}
			foreach (DirectoryReference path in globalCompileEnvironment.SystemIncludePaths)
			{
				writer.WriteValue(path.FullName);
			}

			PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(target.Platform, true);
			if (projGenerator != null)
			{
				foreach (string path in projGenerator.GetSystemIncludeSearchPaths(target))
				{
					writer.WriteValue(path);
				}
			}

			writer.WriteArrayEnd();

			writer.WriteArrayStart("EnvironmentDefinitions");
			foreach (string definition in globalCompileEnvironment.Definitions)
			{
				writer.WriteValue(definition);
			}
			writer.WriteArrayEnd();
		}

		private void ExportBuildInfo(JsonWriter writer, UEBuildTarget target, PlatformProjectGeneratorCollection platformProjectGenerators,
			bool buildByDefault, ILogger logger)
		{
			if (IsStubProject)
			{
				return;
			}

			try
			{
				string buildScript;
				string rebuildScript;
				string cleanScript;
				string buildArguments;
				string rebuildArguments;
				string cleanArguments;
				string output = target.Binaries[0].OutputFilePath.FullName;

				ProjectTarget projectTarget = ProjectTargets.OfType<ProjectTarget>().Single(it => target.TargetRulesFile == it.TargetFilePath);
				string uprojectPath = IsForeignProject ? String.Format("\"{0}\"", projectTarget.UnrealProjectFilePath!.FullName) : "";
				UnrealTargetPlatform hostPlatform = BuildHostPlatform.Current.Platform;
				if (hostPlatform.IsInGroup(UnrealPlatformGroup.Windows))
				{
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(target.Platform, true);
					BuildCommandBuilder buildCommandBuilder =
						new(
							new PlatformProjectGenerator.VSSettings(target.Platform, target.Configuration, VCProjectFileFormat.Default, null),
							projectTarget, uprojectPath)
						{
							ProjectGenerator = projGenerator,
							IsForeignProject = IsForeignProject
						};

					buildArguments = rebuildArguments = cleanArguments = buildCommandBuilder.GetBuildArguments();
					buildScript = EscapePath(buildCommandBuilder.BuildScript.FullName);
					rebuildScript = EscapePath(buildCommandBuilder.RebuildScript.FullName);
					cleanScript = EscapePath(buildCommandBuilder.CleanScript.FullName);
				}
				else
				{
					buildScript = cleanScript = GetBuildScript(hostPlatform);
					buildArguments = BuildScriptArguments.GetBuildShArguments(projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions(), target.Platform, target.Configuration, IsForeignProject ? uprojectPath : null, BuildScriptArguments.GetBuildShFlags(hostPlatform, target.TargetType, target.Platform, false));
					cleanArguments = BuildScriptArguments.GetBuildShArguments(projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions(), target.Platform, target.Configuration, IsForeignProject ? uprojectPath : null, BuildScriptArguments.GetBuildShFlags(hostPlatform, target.TargetType, target.Platform, true));
					rebuildScript = rebuildArguments = "";
				}

				writer.WriteObjectStart("BuildInfo");
				writer.WriteValue("bBuildByDefault", buildByDefault);
				WriteCommand(writer, "BuildCmd", buildScript, buildArguments);
				WriteCommand(writer, "RebuildCmd", rebuildScript, rebuildArguments);
				WriteCommand(writer, "CleanCmd", cleanScript, cleanArguments);
				writer.WriteValue("Output", output);
				writer.WriteObjectEnd();
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex,
					"Exception while generating build info for Target: {Target}, Platform: {Platform}, Configuration: {Configuration}",
					target.TargetName, target.Platform.ToString(), target.Configuration.ToString());
			}
		}

		private static string GetBuildScript(UnrealTargetPlatform hostPlatform)
		{
			return EscapePath(BuildScriptResolver.GetScript(BuildScriptKind.Build, hostPlatform).FullName);
		}

		private static void WriteCommand(JsonWriter writer, string commandName, string command, string arguments)
		{
			writer.WriteObjectStart(commandName);
			writer.WriteValue("Command", command);
			writer.WriteValue("Args", arguments);
			writer.WriteObjectEnd();
		}

		/// <summary>
		/// Creates the toolchain information of a compile environment
		/// </summary>
		/// <param name="target">The target of the environment</param>
		/// <param name="compileEnvironment">The compile environment, which is not changed</param>
		/// <param name="defines">The toolchain definitions and undefinitions of the environment</param>
		/// <returns>The toolchain information. A multi-architecture environment gives that of its first architecture</returns>
		internal static ToolchainInfo GenerateToolchainInfo(UEBuildTarget target, CppCompileEnvironment compileEnvironment, ToolchainDefines defines)
		{
			if (compileEnvironment.Architectures.bIsMultiArch)
			{
				compileEnvironment = new(compileEnvironment, compileEnvironment.Architectures.Architectures[0]);
			}

			ToolchainInfo toolchainInfo = new()
			{
				CppStandard = compileEnvironment.CppStandard,
				Configuration = compileEnvironment.Configuration.ToString(),
				EnableExceptions = compileEnvironment.EnableExceptions,
				OptimizeCode = compileEnvironment.OptimizeCode,
				UseInlining = compileEnvironment.UseInlining,
				UseUnity = compileEnvironment.UseUnity,
				CreateDebugInfo = compileEnvironment.CreateDebugInfo,
				IsBuildingLibrary = compileEnvironment.IsBuildingLibrary,
				MinCpuArchX64 = compileEnvironment.MinCpuArchX64,
				IsBuildingDLL = compileEnvironment.IsBuildingDLL,
				UseDebugCRT = compileEnvironment.UseDebugCRT,
				UseRTTI = compileEnvironment.UseRTTI,
				UseStaticCRT = compileEnvironment.UseStaticCRT,
				PrecompiledHeaderAction = compileEnvironment.PrecompiledHeaderAction.ToString(),
				PrecompiledHeaderFile = compileEnvironment.PrecompiledHeaderFile?.ToString(),
				ForceIncludeFiles = [.. compileEnvironment.ForceIncludeFiles.Select(item => item.ToString())],
				EnableCoroutines = compileEnvironment.EnableCoroutines,
				Definitions = defines.Definitions,
				Undefinitions = defines.Undefinitions
			};

			if (compileEnvironment.Architectures.Architectures.Count >= 1)
			{
				toolchainInfo = toolchainInfo with { Architecture = compileEnvironment.Architectures.Architectures[0].ToString() };
			}

			if (target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				toolchainInfo = toolchainInfo with
				{
					EnableAddressSanitizer = target.Rules.WindowsPlatform.bEnableAddressSanitizer,
					UpdatedCPPMacro = target.Rules.WindowsPlatform.bUpdatedCPPMacro,
					Compiler = target.Rules.WindowsPlatform.Compiler.ToString(),
					StrictConformanceMode = target.Rules.WindowsPlatform.Compiler.IsMSVC() && target.Rules.WindowsPlatform.bStrictConformanceMode,
					StrictPreprocessorConformanceMode = target.Rules.WindowsPlatform.Compiler.IsMSVC(),
				};
			}
			else
			{
				string platformName = $"{target.Platform}Platform";
				object? value = typeof(ReadOnlyTargetRules).GetProperty(platformName)?.GetValue(target.Rules);
				object? compilerField = value?.GetType().GetProperty("Compiler")?.GetValue(value);
				if (compilerField?.ToString() is string compiler)
				{
					toolchainInfo = toolchainInfo with { Compiler = compiler };
				}
			}

			return toolchainInfo;
		}
	}
}
