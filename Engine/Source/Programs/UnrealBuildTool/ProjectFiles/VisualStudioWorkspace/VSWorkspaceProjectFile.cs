// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using static UnrealBuildTool.VCProjectFile;

namespace UnrealBuildTool
{
	internal class VSWorkspaceProjectFile : ProjectFile
	{
		private readonly HashSet<TargetType> _targetTypes;
		private readonly CommandLineArguments _arguments;
		private readonly ProjectGenerationContext _generationContext;

		private static readonly JsonSerializerOptions s_readableJsonSerializerOptions = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };
		private static readonly JsonSerializerOptions s_compactJsonSerializerOptions = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };

		/// <summary>
		/// Labels of the output files for this project
		/// </summary>
		public List<ExportedTargetLabels> ExportedTargetProjects { get; set; } = [];

		public DirectoryReference RootPath { get; }

		public VSWorkspaceProjectFile(FileReference inProjectFilePath, DirectoryReference baseDir,
			DirectoryReference rootPath, HashSet<TargetType> targetTypes, CommandLineArguments arguments, ProjectGenerationContext generationContext)
			: base(inProjectFilePath, baseDir)
		{
			RootPath = rootPath;
			_targetTypes = targetTypes;
			_arguments = arguments;
			_generationContext = generationContext;
		}

		/// <summary>
		/// Collect available configurations for the project storing it at <c>availableConfigurations</c> dictionary.
		/// </summary>
		/// <remarks>
		/// Keys for the dictionary are available project names.
		/// </remarks>
		/// <param name="availableConfigurations"></param>
		/// <param name="inPlatforms"></param>
		/// <param name="inConfigurations"></param>
		public void CollectAvailableConfigurations(Dictionary<string, AvailableConfiguration> availableConfigurations,
			List<UnrealTargetPlatform> inPlatforms,
			List<UnrealTargetConfiguration> inConfigurations)
		{
			ProcessProjectFiles(
				inPlatforms,
				inConfigurations,
				// always provide null in here as we want to collect all available data.
				null,
				(UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget projectTarget) =>
				{
					if (!availableConfigurations.TryGetValue(projectTarget.Name, out AvailableConfiguration? availableConfiguration))
					{
						availableConfiguration = new AvailableConfiguration();
						availableConfigurations.Add(projectTarget.Name, availableConfiguration);
					}
					availableConfiguration.TargetType = projectTarget.TargetRules?.Type.ToString() ?? String.Empty;
					availableConfiguration.Configurations.Add(configuration.ToString());
					availableConfiguration.Platforms.Add(platform.ToString());
					availableConfiguration.TargetPath = projectTarget.TargetFilePath.FullName;
					availableConfiguration.ProjectPath = projectTarget.UnrealProjectFilePath?.FullName ?? String.Empty;

					return Task.CompletedTask;
				});
		}

		/// <summary>
		/// Creates the pipeline key of a target in a configuration and platform
		/// </summary>
		/// <param name="projectTarget">The target</param>
		/// <param name="platform">The platform</param>
		/// <param name="configuration">The configuration</param>
		/// <param name="arguments">The command-line arguments. The key copies their values and the indices that are marked as used at the call</param>
		/// <param name="generationContext">The project generation context</param>
		/// <returns>The key, with the active architectures of the target on the platform and the GenerateProjectFiles intermediate environment</returns>
		internal static TargetKey CreateKey(ProjectTarget projectTarget, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, CommandLineArguments arguments, ProjectGenerationContext generationContext)
		{
			UnrealArchitectures projectArchitectures = UEBuildPlatform
				.GetBuildPlatform(platform)
				.ArchitectureConfig.ActiveArchitectures(projectTarget.UnrealProjectFilePath, projectTarget.Name);

			return new(projectTarget.UnrealProjectFilePath, projectTarget.Name, platform, configuration, projectArchitectures, [.. arguments], [.. Enumerable.Range(0, arguments.Count).Where(arguments.HasBeenUsed)], UnrealIntermediateEnvironment.GenerateProjectFiles, UnrealIntermediateEnvironment.GenerateProjectFiles, false, false, generationContext);
		}

		/// <summary>
		/// Creates a module filter that accepts each C++ module name only in the first binary that lists it
		/// </summary>
		/// <param name="binaries">The binaries of the target, in order</param>
		/// <returns>The filter, which can be called from several threads at once</returns>
		internal static Func<UEBuildBinary, UEBuildModuleCPP, bool> CreateModuleFilter(IReadOnlyList<UEBuildBinary> binaries)
		{
			Dictionary<string, UEBuildBinary> moduleToBinary = [];
			foreach (UEBuildBinary binary in binaries)
			{
				foreach (UEBuildModuleCPP moduleCpp in binary.Modules.OfType<UEBuildModuleCPP>())
				{
					moduleToBinary.TryAdd(moduleCpp.Name, binary);
				}
			}

			return (binary, moduleCpp) => moduleToBinary.TryGetValue(moduleCpp.Name, out UEBuildBinary? firstBinary) && firstBinary == binary;
		}

		/// <summary>
		/// Creates one pipeline request for every configuration, platform and target of the project. Each request writes the JSON files of its target, one per architecture, and returns their labels.
		/// </summary>
		/// <param name="inPlatforms">The platforms</param>
		/// <param name="inConfigurations">The configurations</param>
		/// <param name="platformProjectGenerators">The platform project generators</param>
		/// <param name="style">The style of the JSON files</param>
		/// <param name="projectGenerationDescriptionData">The targets, configurations and platforms to generate, or null for all of them</param>
		/// <param name="vcFormat">Project file format</param>
		/// <param name="progress">Called after each request has written its files, or null</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>The requests, in configuration, platform and target order</returns>
		internal List<ProjectTargetRequest<IReadOnlyList<ExportedTargetLabels>>> CreateRequests(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, JsonWriterStyle style, Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData, VCProjectFileFormat vcFormat, System.Action? progress, ILogger logger)
		{
			List<ProjectTargetRequest<IReadOnlyList<ExportedTargetLabels>>> requests = [];
			ProcessProjectFiles(
				inPlatforms,
				inConfigurations,
				projectGenerationDescriptionData,
				(UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget projectTarget) =>
				{
					bool buildByDefault = ShouldBuildByDefaultForSolutionTargets && projectTarget.SupportedPlatforms.Contains(platform);
					TargetKey key = CreateKey(projectTarget, platform, configuration, _arguments, _generationContext);
					requests.Add(new(key, model => CreateModuleFilter(model.Binaries), (model, moduleEnvironments) => WriteTargetFiles(model, moduleEnvironments, projectTarget, buildByDefault, platformProjectGenerators, style, vcFormat, progress, logger)));

					return Task.CompletedTask;
				});
			return requests;
		}

		/// <summary>
		/// Adds the labels of the successful results to <see cref="ExportedTargetProjects"/> and logs a warning for each failed result, in result order
		/// </summary>
		/// <param name="results">The results of the requests of this project</param>
		/// <param name="logger">Logger for output</param>
		internal void AddResults(IReadOnlyList<ProjectTargetResult<IReadOnlyList<ExportedTargetLabels>>> results, ILogger logger)
		{
			foreach (ProjectTargetResult<IReadOnlyList<ExportedTargetLabels>> result in results)
			{
				if (!result.Succeeded)
				{
					logger.LogWarning(
						result.CreateException ?? result.ConsumerException,
						"Failed to generate include data for Target:{TargetName}, Platform: {Platform}, Configuration: {Configuration}",
						result.Request.Key.TargetName,
						result.Request.Key.Platform.ToString(),
						result.Request.Key.Configuration.ToString());
				}
				else if (result.Value is IReadOnlyList<ExportedTargetLabels> labels)
				{
					ExportedTargetProjects.AddRange(labels);
				}
			}
		}

		/// <summary>
		/// Writes one JSON file for each architecture of a created target
		/// </summary>
		/// <param name="model">The created target</param>
		/// <param name="moduleEnvironments">The module environments that the module filter accepted, in binary then module order</param>
		/// <param name="projectTarget">The target</param>
		/// <param name="buildByDefault">Whether the target builds by default</param>
		/// <param name="platformProjectGenerators">The platform project generators</param>
		/// <param name="style">The style of the JSON files</param>
		/// <param name="vcFormat">Project file format</param>
		/// <param name="progress">Called after the files are written, or null</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>The labels of the written files, in architecture order</returns>
		private List<ExportedTargetLabels> WriteTargetFiles(TargetModel model, IReadOnlyList<TargetModuleEnvironment> moduleEnvironments, ProjectTarget projectTarget, bool buildByDefault, PlatformProjectGeneratorCollection platformProjectGenerators, JsonWriterStyle style, VCProjectFileFormat vcFormat, System.Action? progress, ILogger logger)
		{
			List<ExportedTargetLabels> labels = [];
			foreach (UnrealArch architecture in model.Key.Architectures.Architectures)
			{
				ExportedTargetInfo targetInfo = ExportTarget(model, moduleEnvironments, architecture, buildByDefault, platformProjectGenerators, logger, vcFormat);

				StringBuilder sb = new();
				sb.Append(projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions());
				sb.Append('_');
				sb.Append(targetInfo.Configuration);
				sb.Append('_');
				sb.Append(targetInfo.Platform);

				if (!String.IsNullOrEmpty(targetInfo.Architecture))
				{
					sb.Append('_');
					sb.Append(targetInfo.Architecture);
				}

				sb.Append(".json");

				FileReference outputFile = FileReference.Combine(RootPath, sb.ToString());

				DirectoryReference.CreateDirectory(outputFile.Directory);
				using FileStream stream = new(outputFile.FullName, FileMode.Create, FileAccess.Write);
				JsonSerializer.Serialize(stream, targetInfo, GetJsonSerializerOptions(style));

				labels.Add(new(targetInfo.TargetName, targetInfo.TargetType, targetInfo.TargetPath, targetInfo.ProjectPath, targetInfo.Configuration, targetInfo.Platform, targetInfo.Architecture));
			}

			progress?.Invoke();
			return labels;
		}

		/// <summary>
		/// Options for the workspace's JSON files, written in the given style
		/// </summary>
		internal static JsonSerializerOptions GetJsonSerializerOptions(JsonWriterStyle style)
		{
			return style == JsonWriterStyle.Readable ? s_readableJsonSerializerOptions : s_compactJsonSerializerOptions;
		}

		/// <summary>
		/// Filter configurations based on what is supported by the project.
		/// </summary>
		/// <param name="inPlatforms"></param>
		/// <param name="inConfigurations"></param>
		/// <param name="projectGenerationDescriptionData"></param>
		/// <param name="handler"></param>
		private void ProcessProjectFiles(List<UnrealTargetPlatform> inPlatforms,
			List<UnrealTargetConfiguration> inConfigurations,
			Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData,
			Func<UnrealTargetConfiguration, UnrealTargetPlatform, ProjectTarget, Task> handler)
		{
			ProjectTargetMatrixPolicy policy = ProjectTargetMatrixPolicy.VSWorkspace(_targetTypes, (configuration, platform, projectTarget) => ShouldSkipConfiguration(projectGenerationDescriptionData, configuration, platform, projectTarget));
			List<ProjectTarget> projectTargets = [.. ProjectTargets.OfType<ProjectTarget>()];
			List<Task> tasks = [];
			UnrealTargetConfiguration? previousConfiguration = null;
			foreach ((UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget projectTarget) in ProjectTargetMatrix.Enumerate(policy, inConfigurations, inPlatforms, projectTargets))
			{
				if (previousConfiguration != null && previousConfiguration != configuration)
				{
					Task.WaitAll([.. tasks]);
				}
				previousConfiguration = configuration;

				tasks.Add(handler(configuration, platform, projectTarget));
			}

			Task.WaitAll([.. tasks]);
		}

		/// <summary>
		/// Creates the exported data of one architecture of a created target
		/// </summary>
		/// <param name="model">The created target</param>
		/// <param name="moduleEnvironments">The module environments to export, in binary then module order; the first environment of each module name wins</param>
		/// <param name="architecture">The architecture</param>
		/// <param name="buildByDefault">Whether the target builds by default</param>
		/// <param name="platformProjectGenerators">The platform project generators</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="vcFormat">Project file format.</param>
		/// <returns>The exported data</returns>
		private ExportedTargetInfo ExportTarget(
			TargetModel model, IReadOnlyList<TargetModuleEnvironment> moduleEnvironments, UnrealArch? architecture, bool buildByDefault, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger, VCProjectFileFormat vcFormat)
		{
			UEBuildTarget target = model.Target;
			ExportedTargetInfo targetInfo = new()
			{
				TargetName = target.TargetName,
				TargetPath = target.TargetRulesFile.FullName,
				ProjectPath = target.ProjectFile?.FullName ?? String.Empty,
				TargetType = target.TargetType.ToString(),
				Platform = target.Platform.ToString(),
				VCPlatform = GetVCPlatform(target, architecture, platformProjectGenerators, vcFormat),
				Configuration = target.Configuration.ToString(),
				VCConfiguration = GetVCConfiguration(target, architecture, platformProjectGenerators, vcFormat),
				Architecture = GetArchitecture(target, architecture, platformProjectGenerators, vcFormat),
				BuildInfo = ExportBuildInfo(target, architecture, platformProjectGenerators, buildByDefault, logger)
			};

			UEToolChain targetToolChain = model.ToolChain;

			HashSet<string> moduleNames = [];
			foreach (TargetModuleEnvironment moduleEnvironment in moduleEnvironments)
			{
				UEBuildModuleCPP moduleCpp = moduleEnvironment.Module;
				if (!moduleNames.Add(moduleCpp.Name))
				{
					continue;
				}

				ToolchainDefines toolchainDefines = architecture != null && model.Key.Architectures.bIsMultiArch ? TargetCompileEnvironments.CreateToolchainDefines(new CppCompileEnvironment(moduleEnvironment.CompileEnvironment, architecture.Value), targetToolChain) : model.GetToolchainDefines(moduleEnvironment);
				targetInfo.ModuleToCompileSettings.Add(moduleCpp.Name, ExportModule(moduleCpp, targetToolChain, moduleEnvironment.CompileEnvironment, toolchainDefines));

				foreach (DirectoryItem moduleDirectory in moduleCpp.ModuleDirectories)
				{
					targetInfo.DirToModule.TryAdd(moduleDirectory.FullName, moduleCpp.Name);
				}

				if (moduleCpp.GeneratedCodeDirectory != null)
				{
					targetInfo.DirToModule.TryAdd(moduleCpp.GeneratedCodeDirectory.FullName, moduleCpp.Name);
				}
			}

			return targetInfo;
		}

		private static bool ShouldSkipConfiguration(Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData,
			UnrealTargetConfiguration configuration,
			UnrealTargetPlatform platform,
			ProjectTarget projectTarget)
		{
			// No restrictions were provided, we should not skip anything.
			if (projectGenerationDescriptionData == null)
			{
				return false;
			}

			// Configs were provided, but we could not find it in the dictionary, so we should not skip it.
			if (!projectGenerationDescriptionData.TryGetValue(projectTarget.Name, out AvailableConfiguration? availableConfiguration))
			{
				return true;
			}

			return !availableConfiguration.Configurations.Contains(configuration.ToString()) || !availableConfiguration.Platforms.Contains(platform.ToString());
		}

		/// <summary>
		/// Write a Module to a JSON writer. If array is empty, don't write anything
		/// </summary>
		/// <param name="targetToolChain"></param>
		/// <param name="moduleCompileEnvironment"></param>
		/// <param name="module"></param>
		/// <param name="toolchainDefines">The preprocessor definitions that the toolchain adds to the compiler arguments of the module</param>
		private static ExportedModuleInfo ExportModule(UEBuildModuleCPP module, UEToolChain targetToolChain, CppCompileEnvironment moduleCompileEnvironment, ToolchainDefines toolchainDefines)
		{
			ExportedModuleInfo result = new()
			{
				Name = module.Name,
				Directory = module.ModuleDirectory.FullName,
				Rules = module.RulesFile.FullName,
				GeneratedCodeDirectory = module.GeneratedCodeDirectory != null ? module.GeneratedCodeDirectory.FullName : String.Empty,
				Standard = moduleCompileEnvironment.CppStandard.ToString(),
			};

			result.IncludePaths.AddRange(module.PublicIncludePaths.Select(x => x.FullName));
			result.IncludePaths.AddRange(module.PublicSystemIncludePaths.Select(x => x.FullName));
			result.IncludePaths.AddRange(module.InternalIncludePaths.Select(x => x.FullName));
			result.IncludePaths.AddRange(module.LegacyPublicIncludePaths.Select(x => x.FullName));
			result.IncludePaths.AddRange(module.LegacyParentIncludePaths.Select(x => x.FullName));
			result.IncludePaths.AddRange(module.PrivateIncludePaths.Select(x => x.FullName));

			result.IncludePaths.AddRange(moduleCompileEnvironment.UserIncludePaths.Select(x => x.FullName));

			result.IncludePaths.AddRange(module.PublicSystemLibraryPaths.Select(x => x.FullName));
			result.IncludePaths.AddRange(module.PublicSystemLibraries.Concat(module.PublicLibraries.Select(x => x.FullName)));

			if (targetToolChain is VCToolChain targetVCToolChain)
			{
				result.IncludePaths.AddRange(targetVCToolChain.GetVCIncludePaths().Select(x => x.ToString()));
			}

			result.Defines.AddRange(module.PublicDefinitions);
			result.Defines.AddRange(module.Rules.PrivateDefinitions);
			result.Defines.AddRange(module.Rules.bTreatAsEngineModule ? [] : module.Rules.Target.ProjectDefinitions);
			result.Defines.AddRange(module.GetEmptyApiMacros());

			HashSet<string> defines = new(result.Defines, StringComparer.Ordinal);
			foreach (string definition in toolchainDefines.Definitions)
			{
				if (defines.Add(definition))
				{
					result.Defines.Add(definition);
				}
			}

			List<FileItem> forcedIncludes = [.. moduleCompileEnvironment.ForceIncludeFiles];
			if (moduleCompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
			{
				FileItem includeHeader = FileItem.GetItemByFileReference(moduleCompileEnvironment.PrecompiledHeaderIncludeFilename!);
				forcedIncludes.Insert(0, includeHeader);

				result.PrecompiledHeader = includeHeader.FullName;
			}

			result.ForcedIncludes.AddRange(forcedIncludes.Select(x => x.FullName));

			result.CompilerPath = targetToolChain.GetCppCompilerPath()?.ToString();
			result.CompilerArgs.AddRange(targetToolChain.GetGlobalCommandLineArgs(moduleCompileEnvironment));
			result.CompilerAdditionalArgs.Add("c", [.. targetToolChain.GetCCommandLineArgs(moduleCompileEnvironment)]);
			result.CompilerAdditionalArgs.Add("cpp", [.. targetToolChain.GetCPPCommandLineArgs(moduleCompileEnvironment)]);

			return result;
		}

		private TargetBuildInfo? ExportBuildInfo(UEBuildTarget target, UnrealArch? architecture, PlatformProjectGeneratorCollection platformProjectGenerators, bool buildByDefault, ILogger logger)
		{
			if (!BuildHostPlatform.Current.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				logger.LogWarning("Unsupported platform for Build Information: {Platform}", BuildHostPlatform.Current.Platform.ToString());
				return null;
			}

			if (IsStubProject)
			{
				return null;
			}

			ProjectTarget projectTarget = ProjectTargets.OfType<ProjectTarget>().Single(it => target.TargetRulesFile == it.TargetFilePath);
			UnrealTargetPlatform platform = target.Platform;
			UnrealTargetConfiguration configuration = target.Configuration;

			string uprojectPath = "";
			if (IsForeignProject)
			{
				uprojectPath = String.Format("\"{0}\"", projectTarget.UnrealProjectFilePath!.FullName);
			}

			PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
			BuildCommandBuilder buildCommandBuilder = new(
				new PlatformProjectGenerator.VSSettings(platform, configuration, VCProjectFileFormat.Default, architecture), projectTarget, uprojectPath)
			{
				ProjectGenerator = projGenerator,
				IsForeignProject = IsForeignProject
			};

			string buildArguments = buildCommandBuilder.GetBuildArguments();

			return new TargetBuildInfo()
			{
				BuildCmd = $"\"{buildCommandBuilder.BuildScript.FullName}\" {buildArguments}",
				RebuildCmd = $"\"{buildCommandBuilder.RebuildScript.FullName}\" {buildArguments}",
				CleanCmd = $"\"{buildCommandBuilder.CleanScript.FullName}\" {buildArguments}",
				PrimaryOutput = target.Binaries[0].OutputFilePath.FullName,
				BuildByDefault = buildByDefault,
			};
		}

		private static string GetVCPlatform(UEBuildTarget target, UnrealArch? architecture, PlatformProjectGeneratorCollection generators, VCProjectFileFormat vcFormat)
		{
			PlatformProjectGenerator? generator = generators.GetPlatformProjectGenerator(target.Platform, true);
			if (generator != null)
			{
				PlatformProjectGenerator.VSSettings vsSettings = new(target.Platform, target.Configuration, vcFormat, architecture);
				if (generator.HasVisualStudioSupport(vsSettings))
				{
					return generator.GetVisualStudioPlatformName(vsSettings);
				}

				return DefaultPlatformName;
			}

			return String.Empty;
		}

		private static string GetVCConfiguration(UEBuildTarget target, UnrealArch? architecture, PlatformProjectGeneratorCollection generators, VCProjectFileFormat vcFormat)
		{
			PlatformProjectGenerator? generator = generators.GetPlatformProjectGenerator(target.Platform, true);
			if (generator != null)
			{
				PlatformProjectGenerator.VSSettings vsSettings = new(target.Platform, target.Configuration, vcFormat, architecture);
				if (generator.HasVisualStudioSupport(vsSettings))
				{
					if (!generator.RequiresDistinctVisualStudioConfigurationName(vsSettings))
					{
						return target.Configuration.ToString();
					}
				}

				return String.Format("{0}{1}_{2}", target.Platform.ToString(), architecture != null ? "_" + architecture.ToString() : String.Empty, target.Configuration.ToString());
			}

			return String.Empty;
		}

		private static string GetArchitecture(UEBuildTarget target, UnrealArch? architecture, PlatformProjectGeneratorCollection generators, VCProjectFileFormat vcFormat)
		{
			PlatformProjectGenerator? generator = generators.GetPlatformProjectGenerator(target.Platform, true);
			if (generator != null)
			{
				PlatformProjectGenerator.VSSettings vsSettings = new(target.Platform, target.Configuration, vcFormat, architecture);
				if (generator.HasVisualStudioSupport(vsSettings))
				{
					if (!generator.RequiresDistinctVisualStudioConfigurationName(vsSettings))
					{
						return String.Empty;
					}
				}

				if (architecture != null)
				{
					string? result = architecture.ToString();
					return result != null ? result : String.Empty;
				}
			}

			return String.Empty;
		}

		internal class ExportedTargetInfo
		{
			public string TargetName { get; set; } = String.Empty;
			public string TargetPath { get; set; } = String.Empty;
			public string ProjectPath { get; set; } = String.Empty;
			public string TargetType { get; set; } = String.Empty;
			public string Platform { get; set; } = String.Empty;
			public string VCPlatform { get; set; } = String.Empty;
			public string Configuration { get; set; } = String.Empty;
			public string VCConfiguration { get; set; } = String.Empty;
			public string Architecture { get; set; } = String.Empty;
			public TargetBuildInfo? BuildInfo { get; set; }
			public Dictionary<string, ExportedModuleInfo> ModuleToCompileSettings { get; set; } = [];
			public Dictionary<string, string> DirToModule { get; set; } = [];
		}

		/// <summary>
		/// The labels of one target JSON file that the workspace file lists
		/// </summary>
		/// <param name="TargetName">The name of the target</param>
		/// <param name="TargetType">The type of the target</param>
		/// <param name="TargetPath">The path of the target rules file</param>
		/// <param name="ProjectPath">The path of the project file, or an empty string</param>
		/// <param name="Configuration">The configuration</param>
		/// <param name="Platform">The platform</param>
		/// <param name="Architecture">The architecture, or an empty string</param>
		internal sealed record ExportedTargetLabels(string TargetName, string TargetType, string TargetPath, string ProjectPath, string Configuration, string Platform, string Architecture);

		internal class ExportedModuleInfo
		{
			public string Name { get; set; } = String.Empty;
			public string Directory { get; set; } = String.Empty;
			public string Rules { get; set; } = String.Empty;
			public string GeneratedCodeDirectory { get; set; } = String.Empty;
			public List<string> IncludePaths { get; set; } = [];
			public List<string> Defines { get; set; } = [];
			public string? Standard { get; set; }
			public string? PrecompiledHeader { get; set; }
			public List<string> ForcedIncludes { get; set; } = [];
			public string? CompilerPath { get; set; }
			public List<string> CompilerArgs { get; set; } = [];
			public Dictionary<string, List<string>> CompilerAdditionalArgs { get; set; } = [];
			public string? WindowsSdkVersion { get; set; }
		}

		internal class TargetBuildInfo
		{
			public string BuildCmd { get; set; } = String.Empty;
			public string RebuildCmd { get; set; } = String.Empty;
			public string CleanCmd { get; set; } = String.Empty;
			public string PrimaryOutput { get; set; } = String.Empty;
			public bool BuildByDefault { get; internal set; }
		}
	}
}
