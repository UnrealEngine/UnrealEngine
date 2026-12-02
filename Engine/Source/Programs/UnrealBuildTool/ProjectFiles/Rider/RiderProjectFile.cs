// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	internal class TargetEntry
	{
		public TargetEntry(FileReference outputFile, UEBuildTarget buildTarget, bool buildByDefault)
		{
			OutputFile = outputFile;
			BuildTarget = buildTarget;
			BuildByDefault = buildByDefault;
		}

		public readonly FileReference OutputFile;
		public readonly UEBuildTarget BuildTarget;
		public readonly bool BuildByDefault;
	}

	internal class RiderProjectFile : ProjectFile
	{
		private readonly DirectoryReference _rootPath;
		private readonly HashSet<TargetType> _targetTypes;
		private readonly CommandLineArguments _arguments;
		private readonly ProjectGenerationContext _generationContext;

		private ToolchainInfo _rootToolchainInfo = new();
		private UEBuildTarget? _currentTarget;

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
		/// Write project file info in JSON file.
		/// For every combination of <c>UnrealTargetPlatform</c>, <c>UnrealTargetConfiguration</c> and <c>TargetType</c>
		/// will be generated separate JSON file.
		/// Project file will be stored:
		/// For UE:  {UnrealRoot}/Engine/Intermediate/ProjectFiles/.Rider/{Platform}/{Configuration}/{TargetType}/{ProjectName}.json
		/// For game: {GameRoot}/Intermediate/ProjectFiles/.Rider/{Platform}/{Configuration}/{TargetType}/{ProjectName}.json
		/// </summary>
		/// <remarks>
		/// * <c>TargetType.Editor</c> will be generated for current platform only and will ignore <c>UnrealTargetConfiguration.Test</c> and <c>UnrealTargetConfiguration.Shipping</c> configurations
		/// * <c>TargetType.Program</c>  will be generated for current platform only and <c>UnrealTargetConfiguration.Development</c> configuration only 
		/// </remarks>
		/// <param name="inPlatforms"></param>
		/// <param name="inConfigurations"></param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="minimize"></param>
		/// <param name="logger"></param>
		/// <returns></returns>
		public bool WriteProjectFile(List<UnrealTargetPlatform> inPlatforms,
			List<UnrealTargetConfiguration> inConfigurations,
			PlatformProjectGeneratorCollection platformProjectGenerators, JsonWriterStyle minimize, ILogger logger)
		{
			string projectName = ProjectFilePath.GetFileNameWithoutAnyExtensions();
			DirectoryReference projectRootFolder = _rootPath;
			List<TargetEntry> fileToTarget = [];

			foreach (UnrealTargetPlatform platform in inPlatforms)
			{
				foreach (UnrealTargetConfiguration configuration in inConfigurations)
				{
					foreach (ProjectTarget projectTarget in ProjectTargets.OfType<ProjectTarget>())
					{
						if (_targetTypes.Count != 0 && !_targetTypes.Contains(projectTarget.TargetRules!.Type))
						{
							continue;
						}

						// Skip Programs for all configs except for current platform + Development & Debug configurations
						if (projectTarget.TargetRules!.Type == TargetType.Program &&
							(BuildHostPlatform.Current.Platform != platform ||
							 !(configuration == UnrealTargetConfiguration.Development || configuration == UnrealTargetConfiguration.Debug)))
						{
							continue;
						}

						// Skip Editor for all platforms except for current platform
						if (projectTarget.TargetRules.Type == TargetType.Editor && (BuildHostPlatform.Current.Platform != platform || (configuration == UnrealTargetConfiguration.Test || configuration == UnrealTargetConfiguration.Shipping)))
						{
							continue;
						}

						// Skip invalid platforms for the current TargetType
						if (!projectTarget.SupportedPlatforms.Contains(platform))
						{
							continue;
						}

						bool buildByDefault = ShouldBuildByDefaultForSolutionTargets && projectTarget.SupportedPlatforms.Contains(platform);

						DirectoryReference configurationFolder = DirectoryReference.Combine(projectRootFolder, platform.ToString(), configuration.ToString());

						DirectoryReference targetFolder =
							DirectoryReference.Combine(configurationFolder, projectTarget.TargetRules.Type.ToString());

						UnrealArchitectures projectArchitectures = UEBuildPlatform
							.GetBuildPlatform(platform)
							.ArchitectureConfig.ActiveArchitectures(projectTarget.UnrealProjectFilePath, projectTarget.Name);
						TargetDescriptor targetDesc = new(projectTarget.UnrealProjectFilePath, projectTarget.Name,
							platform, configuration, projectArchitectures, _arguments);
						targetDesc.GenerationContext = _generationContext;
						try
						{
							UEBuildTarget buildTarget = UEBuildTarget.Create(targetDesc, false, false, false, UnrealIntermediateEnvironment.GenerateProjectFiles, logger);

							FileReference outputFile = FileReference.Combine(targetFolder, $"{projectName}.json");
							fileToTarget.Add(new TargetEntry(outputFile, buildTarget, buildByDefault));
						}
						catch (Exception ex)
						{
							logger.LogWarning("Exception while generating include data for Target:{Target}, Platform: {Platform}, Configuration: {Configuration}", targetDesc.Name, platform.ToString(), configuration.ToString());
							logger.LogWarning("{Ex}", ex.ToString());
						}
					}
				}
			}
			foreach (TargetEntry targetEntry in fileToTarget)
			{
				try
				{
					_currentTarget = targetEntry.BuildTarget;
					_currentTarget.PreBuildSetup(logger);
					SerializeTarget(targetEntry.OutputFile, _currentTarget, platformProjectGenerators, minimize, targetEntry.BuildByDefault, logger);
				}
				catch (Exception ex)
				{
					logger.LogWarning("Exception while generating include data for Target:{Target}, Platform: {Platform}, Configuration: {Configuration}",
						targetEntry.BuildTarget.AppName, targetEntry.BuildTarget.Platform.ToString(), targetEntry.BuildTarget.Configuration.ToString());
					logger.LogWarning("{Ex}", ex.ToString());
				}
			}

			return true;
		}

		private void SerializeTarget(FileReference outputFile, UEBuildTarget buildTarget, PlatformProjectGeneratorCollection platformProjectGenerators, JsonWriterStyle minimize, bool buildByDefault, ILogger logger)
		{
			DirectoryReference.CreateDirectory(outputFile.Directory);
			using (JsonWriter writer = new(outputFile, minimize))
			{
				ExportTarget(buildTarget, writer, platformProjectGenerators, buildByDefault, logger);
			}
		}

		/// <summary>
		/// Write a Target to a JSON writer. Is array is empty, don't write anything
		/// </summary>
		/// <param name="target"></param>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="buildByDefault"></param>
		/// <param name="logger">Logger for output</param>
		private void ExportTarget(UEBuildTarget target, JsonWriter writer, PlatformProjectGeneratorCollection platformProjectGenerators, bool buildByDefault, ILogger logger)
		{
			writer.WriteObjectStart();

			writer.WriteValue("Name", target.TargetName);
			writer.WriteValue("Configuration", target.Configuration.ToString());
			writer.WriteValue("Platform", target.Platform.ToString());
			writer.WriteValue("TargetFile", target.TargetRulesFile.FullName);
			if (target.ProjectFile != null)
			{
				writer.WriteValue("ProjectFile", target.ProjectFile.FullName);
			}

			ExportEnvironmentToJson(target, writer, platformProjectGenerators, buildByDefault, logger);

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

			CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(logger);
			HashSet<string> moduleNames = [];
			writer.WriteObjectStart("Modules");
			foreach (UEBuildBinary binary in target.Binaries)
			{
				CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);
				foreach (UEBuildModule module in binary.Modules)
				{
					if (moduleNames.Add(module.Name))
					{
						writer.WriteObjectStart(module.Name);
						UEBuildModuleCPP? moduleCpp = module as UEBuildModuleCPP;
						if (moduleCpp != null)
						{
							CppCompileEnvironment moduleCompileEnvironment = moduleCpp.CreateCompileEnvironmentForIntellisense(target.Rules, binaryCompileEnvironment, logger);
							ExportModuleCpp(moduleCpp, moduleCompileEnvironment, writer, logger);
							module.PrivateIncludePaths.UnionWith(moduleCompileEnvironment.UserIncludePaths);
						}
						ExportModule(module, binary.OutputDir, target.GetExecutableDir(), writer, logger);
						writer.WriteObjectEnd();
					}
				}
			}
			writer.WriteObjectEnd();

			ExportPluginsFromTarget(target, writer, logger);

			writer.WriteObjectEnd();
		}

		private void ExportModuleCpp(UEBuildModuleCPP moduleCPP, CppCompileEnvironment moduleCompileEnvironment, JsonWriter writer, ILogger logger)
		{
			writer.WriteValue("GeneratedCodeDirectory", moduleCPP.GeneratedCodeDirectory != null ? moduleCPP.GeneratedCodeDirectory.FullName : String.Empty);

			ToolchainInfo moduleToolchainInfo = GenerateToolchainInfo(moduleCompileEnvironment);
			if (!moduleToolchainInfo.Equals(_rootToolchainInfo))
			{
				writer.WriteObjectStart("ToolchainInfo");
				moduleToolchainInfo.WriteDiff(_rootToolchainInfo, writer, logger);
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
		/// <param name="logger"></param>
		private static void ExportModule(UEBuildModule module, DirectoryReference binaryOutputDir, DirectoryReference targetOutputDir, JsonWriter writer, ILogger logger)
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

			ExportJsonStringArray(writer, "PrivateIncludePaths", module.PrivateIncludePaths.Select(x => x.FullName));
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
		/// Setup plugins for Target and write plugins to JSON writer. Don't write anything if there are no plugins 
		/// </summary>
		/// <param name="target"></param>
		/// <param name="writer"></param>
		/// <param name="logger"></param>
		private static void ExportPluginsFromTarget(UEBuildTarget target, JsonWriter writer, ILogger logger)
		{
			target.SetupPlugins(logger);
			if (target.BuildPlugins == null || target.BuildPlugins.Count == 0)
			{
				return;
			}

			writer.WriteObjectStart("Plugins");
			foreach (UEBuildPlugin plugin in target.BuildPlugins!)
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
		/// <param name="target"></param>
		/// <param name="writer"></param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="buildByDefault"></param>
		/// <param name="logger"></param>
		private void ExportEnvironmentToJson(UEBuildTarget target, JsonWriter writer, PlatformProjectGeneratorCollection platformProjectGenerators, bool buildByDefault, ILogger logger)
		{
			CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(logger);

			_rootToolchainInfo = GenerateToolchainInfo(globalCompileEnvironment);

			writer.WriteObjectStart("ToolchainInfo");
			_rootToolchainInfo.WriteAllFields(writer, logger);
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
				foreach (string path in projGenerator.GetSystemIncludePaths(target))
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
					VCProjectFile.BuildCommandBuilder buildCommandBuilder =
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
					buildArguments = GetBuildArguments(hostPlatform, projectTarget, target, uprojectPath, false);
					cleanArguments = GetBuildArguments(hostPlatform, projectTarget, target, uprojectPath, true);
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
			DirectoryReference batchFilesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles");
			string scriptExtension = hostPlatform.IsInGroup(UnrealPlatformGroup.Windows) ? ".bat" : ".sh";
			if (hostPlatform.IsInGroup(UnrealPlatformGroup.Linux))
			{
				batchFilesDirectory = DirectoryReference.Combine(batchFilesDirectory, "Linux");
			}
			else if (hostPlatform == UnrealTargetPlatform.Mac)
			{
				batchFilesDirectory = DirectoryReference.Combine(batchFilesDirectory, "Mac");
			}

			return EscapePath(FileReference.Combine(batchFilesDirectory, "Build" + scriptExtension).FullName);
		}

		private string GetBuildArguments(UnrealTargetPlatform hostPlatform, ProjectTarget projectTarget, UEBuildTarget target, string uprojectPath, bool isClean)
		{
			UnrealTargetConfiguration configuration = target.Configuration;
			UnrealTargetPlatform platform = target.Platform;
			string targetName = projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions();
			StringBuilder buildArguments = new();
			buildArguments.AppendFormat("{0} {1} {2}", targetName, platform.ToString(), configuration.ToString());

			if (IsForeignProject)
			{
				buildArguments.AppendFormat(" -Project={0}", uprojectPath);
			}

			if (target.TargetType == TargetType.Editor)
			{
				buildArguments.Append(" -buildscw");
			}

			if (isClean)
			{
				buildArguments.Append(" -clean");
			}
			else if (hostPlatform.IsInGroup(UnrealPlatformGroup.Apple) &&
					 (platform == UnrealTargetPlatform.TVOS || platform == UnrealTargetPlatform.IOS))
			{
				buildArguments.Append(" -deploy");
			}

			return buildArguments.ToString();
		}

		private static void WriteCommand(JsonWriter writer, string commandName, string command, string arguments)
		{
			writer.WriteObjectStart(commandName);
			writer.WriteValue("Command", command);
			writer.WriteValue("Args", arguments);
			writer.WriteObjectEnd();
		}

		private ToolchainInfo GenerateToolchainInfo(CppCompileEnvironment compileEnvironment)
		{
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
				EnableCoroutines = compileEnvironment.EnableCoroutines
			};

			if (compileEnvironment.Architectures.Architectures.Count >= 1)
			{
				toolchainInfo = toolchainInfo with { Architecture = compileEnvironment.Architectures.Architectures[0].ToString() };
			}

			if (_currentTarget!.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				toolchainInfo = toolchainInfo with
				{
					EnableAddressSanitizer = _currentTarget.Rules.WindowsPlatform.bEnableAddressSanitizer,
					UpdatedCPPMacro = _currentTarget.Rules.WindowsPlatform.bUpdatedCPPMacro,
					Compiler = _currentTarget.Rules.WindowsPlatform.Compiler.ToString(),
					StrictConformanceMode = _currentTarget.Rules.WindowsPlatform.Compiler.IsMSVC() && _currentTarget.Rules.WindowsPlatform.bStrictConformanceMode,
					StrictPreprocessorConformanceMode = _currentTarget.Rules.WindowsPlatform.Compiler.IsMSVC(),
				};
			}
			else
			{
				string platformName = $"{_currentTarget.Platform}Platform";
				object? value = typeof(ReadOnlyTargetRules).GetProperty(platformName)?.GetValue(_currentTarget.Rules);
				object? compilerField = value?.GetType().GetProperty("Compiler")?.GetValue(value);
				if (compilerField != null)
				{
					toolchainInfo = toolchainInfo with { Compiler = compilerField.ToString()! };
				}
			}

			return toolchainInfo;
		}
	}
}
