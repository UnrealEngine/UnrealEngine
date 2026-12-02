// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// Collection of output files for this project
		/// </summary>
		public List<ExportedTargetInfo> ExportedTargetProjects { get; set; } = [];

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
		/// Write project file info in JSON file.
		/// For every combination of <c>UnrealTargetPlatform</c>, <c>UnrealTargetConfiguration</c> and <c>TargetType</c>
		/// will be generated separate JSON file.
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
		/// <param name="projectGenerationDescriptionData"></param>
		/// <param name="vcFormat"></param>
		/// <returns></returns>
		public bool WriteProjectFile(List<UnrealTargetPlatform> inPlatforms,
			List<UnrealTargetConfiguration> inConfigurations,
			PlatformProjectGeneratorCollection platformProjectGenerators,
			JsonWriterStyle minimize,
			ILogger logger,
			Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData,
			VCProjectFileFormat vcFormat)
		{
			DirectoryReference projectRootFolder = RootPath;

			ProcessProjectFiles(
				inPlatforms,
				inConfigurations,
				projectGenerationDescriptionData,
				(UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget projectTarget) => Task.Run(async () =>
				{
					bool buildByDefault = ShouldBuildByDefaultForSolutionTargets && projectTarget.SupportedPlatforms.Contains(platform);

					UnrealArchitectures projectArchitectures = UEBuildPlatform
						.GetBuildPlatform(platform)
						.ArchitectureConfig.ActiveArchitectures(projectTarget.UnrealProjectFilePath, projectTarget.Name);

					TargetDescriptor targetDesc = new(projectTarget.UnrealProjectFilePath, projectTarget.Name,
						platform, configuration, projectArchitectures, _arguments);
					targetDesc.IntermediateEnvironment = UnrealIntermediateEnvironment.GenerateProjectFiles;
					targetDesc.GenerationContext = _generationContext;

					try
					{
						foreach (UnrealArch architecture in targetDesc.Architectures.Architectures)
						{
							UEBuildTarget buildTarget = UEBuildTarget.Create(targetDesc, false, false, false, UnrealIntermediateEnvironment.GenerateProjectFiles, logger);
							buildTarget.PreBuildSetup(logger);

							ExportedTargetInfo targetInfo = ExportTarget(buildTarget, architecture, buildByDefault, platformProjectGenerators, logger, vcFormat);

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

							FileReference outputFile = FileReference.Combine(projectRootFolder, sb.ToString());

							DirectoryReference.CreateDirectory(outputFile.Directory);
							using FileStream stream = new(outputFile.FullName, FileMode.Create, FileAccess.Write);
							await JsonSerializer.SerializeAsync(stream, targetInfo, options: GetJsonSerializerOptions(minimize));

							lock (ExportedTargetProjects)
							{
								ExportedTargetProjects.Add(targetInfo);
							}
						}
					}
					catch (Exception ex)
					{
						logger.LogWarning(
							ex,
							"Failed to generate include data for Target:{TargetName}, Platform: {Platform}, Configuration: {Configuration}",
							targetDesc.Name,
							platform.ToString(),
							configuration.ToString());
					}
				}));

			return true;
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
			List<Task> tasks = [];
			foreach (UnrealTargetConfiguration configuration in inConfigurations)
			{
				foreach (UnrealTargetPlatform platform in inPlatforms)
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
						if (projectTarget.TargetRules.Type == TargetType.Editor &&
							(BuildHostPlatform.Current.Platform != platform ||
							(configuration == UnrealTargetConfiguration.Test || configuration == UnrealTargetConfiguration.Shipping)))
						{
							continue;
						}

						// Skip invalid platforms for the current TargetType
						if (!projectTarget.SupportedPlatforms.Contains(platform))
						{
							continue;
						}

						if (ShouldSkipConfiguration(projectGenerationDescriptionData, configuration, platform, projectTarget))
						{
							continue;
						}

						tasks.Add(handler(configuration, platform, projectTarget));
					}
				}

				Task.WaitAll([.. tasks]);
			}
		}

		/// <summary>
		/// Write a Target to a JSON writer. Is array is empty, don't write anything
		/// </summary>
		/// <param name="target"></param>
		/// <param name="architecture"></param>
		/// <param name="buildByDefault"></param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="logger">Logger for output</param>
		/// <param name="vcFormat">Project file format.</param>
		private ExportedTargetInfo ExportTarget(
			UEBuildTarget target, UnrealArch? architecture, bool buildByDefault, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger, VCProjectFileFormat vcFormat)
		{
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

			UEToolChain targetToolChain = target.CreateToolchain(target.Platform, logger);
			CppCompileEnvironment globalCompileEnvironment = target.CreateCompileEnvironmentForProjectFiles(logger);

			HashSet<string> moduleNames = [];
			foreach (UEBuildBinary binary in target.Binaries)
			{
				CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);
				IEnumerable<UEBuildModuleCPP> candidateModules = binary.Modules.OfType<UEBuildModuleCPP>();

				foreach (UEBuildModuleCPP moduleCpp in candidateModules)
				{
					if (!moduleNames.Add(moduleCpp.Name))
					{
						continue;
					}

					CppCompileEnvironment moduleCompileEnvironment = moduleCpp.CreateCompileEnvironmentForIntellisense(target.Rules, binaryCompileEnvironment, logger);
					targetInfo.ModuleToCompileSettings.Add(moduleCpp.Name, ExportModule(moduleCpp, targetToolChain, moduleCompileEnvironment));

					foreach (DirectoryItem moduleDirectory in moduleCpp.ModuleDirectories)
					{
						targetInfo.DirToModule.TryAdd(moduleDirectory.FullName, moduleCpp.Name);
					}

					if (moduleCpp.GeneratedCodeDirectory != null)
					{
						targetInfo.DirToModule.TryAdd(moduleCpp.GeneratedCodeDirectory.FullName, moduleCpp.Name);
					}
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
		private static ExportedModuleInfo ExportModule(UEBuildModuleCPP module, UEToolChain targetToolChain, CppCompileEnvironment moduleCompileEnvironment)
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
			VCProjectFile.BuildCommandBuilder buildCommandBuilder = new(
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
