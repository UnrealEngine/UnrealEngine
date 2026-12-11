// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class VSWorkspaceProjectFileGenerator : ProjectFileGenerator
	{
		public override string ProjectFileExtension => ".json";

		// These properties are used by Visual Studio to determine where to read the project files.
		// So they must remain constant.
		private const string VSUnrealWorkspaceFileName = ".vs-unreal-workspace";
		private const string ProjectFilesFolder = "VisualStudio";
		private const string WorkspaceGeneratorVersion = "1.0.0";

		private readonly CommandLineArguments _arguments;

		/// <summary>
		/// List of deprecated platforms.
		/// Don't generate project model for these platforms unless they are specified in "Platforms" console arguments.
		/// </summary>
		/// <returns></returns>
		private readonly HashSet<UnrealTargetPlatform> _deprecatedPlatforms = [];

		/// <summary>
		/// The file hash cache of the intermediate project files directory while the project files are written, or null
		/// </summary>
		private FileHashCache? _fileHashCache;

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Target types to generate project files for
		/// </summary>
		[CommandLine("-TargetTypes=", ListSeparator = '+')]
		HashSet<TargetType> _targetTypes = [];

		/// <summary>
		/// Target configurations to generate project files for
		/// </summary>
		[CommandLine("-TargetConfigurations=", ListSeparator = '+')]
		HashSet<UnrealTargetConfiguration> _targetConfigurations = [];

		/// <summary>
		/// Projects to generate project files for
		/// </summary>
		[CommandLine("-ProjectNames=", ListSeparator = '+')]
		HashSet<string> _projectNames = [];

		/// <summary>
		/// Style of the JSON files: compact without indents by default, or indented with -Indented
		/// </summary>
		[CommandLine("-Minimize", Value = nameof(JsonWriterStyle.Compact))]
		[CommandLine("-Indented", Value = nameof(JsonWriterStyle.Readable))]
		private JsonWriterStyle _jsonStyle = JsonWriterStyle.Compact;

		[CommandLine("-Query=", Description = "Outputs all the available configurations, platforms and targets to a file provided by the user.")]
		private string _query = String.Empty;

		[CommandLine("-TargetDescriptionFile=", Description = "")]
		private string _targetDescriptionFile = String.Empty;

		[CommandLine("-WorkspaceGeneratorVersion", Description = "Show version information and exit.")]
		private bool _showVersionInfo = false;

		[CommandLine("-GenerateVsConfigOnly", Description = "Generate .vsconfig file with dependencies and exit")]
		private bool _generateVsConfigOnly = false;
#pragma warning restore IDE0044

		public VSWorkspaceProjectFileGenerator(
			FileReference? inOnlyGameProject,
			CSharpProjectCache csharpProjCache,
			CommandLineArguments inArguments)
			: base(inOnlyGameProject, csharpProjCache)
		{
			_arguments = inArguments;
			_arguments.ApplyTo(this);
		}

		/// <summary>
		/// The style of the JSON files
		/// </summary>
		internal JsonWriterStyle JsonStyle => _jsonStyle;

		public override bool ShouldGenerateIntelliSenseData() => true;

		/// <inheritdoc/>
		internal override bool RunsSharedGenerationSteps => false;

		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName,
			DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
			DirectoryReference.Delete(inPrimaryProjectDirectory);
		}

		protected override void ConfigureProjectFileGeneration(string[] arguments, ref bool includeAllPlatforms, ILogger logger)
		{
			base.ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);
		}

		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			VSWorkspaceProjectFile projectFile = new(initFilePath, baseDir, rootPath: initFilePath.Directory,
				arguments: _arguments, targetTypes: _targetTypes, generationContext: GenerationContext);
			return projectFile;
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			VCProjectFile.ClearWrittenSharedPropsFiles();
			Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData = ReadProjectGenerateDescriptionFilePath()?.Targets;
			using ProgressWriter progress = new("Writing project files...", true, logger);
			List<ProjectFile> projectsToGenerate = [.. GeneratedProjectFiles];
			if (_projectNames.Count != 0)
			{
				projectsToGenerate = [.. projectsToGenerate.Where(project =>
					_projectNames.Contains(project.ProjectFilePath.GetFileNameWithoutAnyExtensions()))];
			}

			int totalProjectFileCount = projectsToGenerate.Count;

			HashSet<UnrealTargetPlatform> platformsToGenerate = [.. SupportedPlatforms];
			if (ProjectPlatforms.Count != 0)
			{
				platformsToGenerate.IntersectWith(ProjectPlatforms);
			}

			List<UnrealTargetPlatform> filteredPlatforms = [.. platformsToGenerate.Where(platform =>
			{
				// Skip deprecated unless explicitly listed in the Platforms setting or on the command line.
				return (!_deprecatedPlatforms.Contains(platform) || ProjectPlatforms.Contains(platform)) && UEBuildPlatform.IsPlatformAvailable(platform);
			})];

			HashSet<UnrealTargetConfiguration> configurationsToGenerate = [.. SupportedConfigurations];
			if (_targetConfigurations.Count != 0)
			{
				configurationsToGenerate.IntersectWith(_targetConfigurations);
			}

			List<UnrealTargetConfiguration> configurations = [.. configurationsToGenerate];
			VCProjectFileFormat vcFormat = GetVCProjectFileFormat(logger);
			bool wroteVCProjectFiles = false;

			List<VSWorkspaceProjectFile> workspaceProjects = [];
			foreach (ProjectFile project in projectsToGenerate)
			{
				if (project is not VSWorkspaceProjectFile workspaceProject)
				{
					return false;
				}
				workspaceProjects.Add(workspaceProject);
			}

			ProjectTargetPipeline pipeline = new(_arguments);
			int finished = 0;
			int total = 0;
			List<ProjectTargetRequest<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> requests = [];
			List<int> requestCounts = [];
			foreach (VSWorkspaceProjectFile workspaceProject in workspaceProjects)
			{
				List<ProjectTargetRequest<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> projectRequests = workspaceProject.CreateRequests(filteredPlatforms, configurations, platformProjectGenerators, _jsonStyle, projectGenerationDescriptionData, vcFormat, () => progress.Write(Interlocked.Increment(ref finished), total), logger);
				requests.AddRange(projectRequests);
				requestCounts.Add(projectRequests.Count);
			}
			total = requests.Count + totalProjectFileCount;

			IReadOnlyList<ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> results = pipeline.Run(requests, new NullActionGraphBuilder(logger, _fileHashCache), null, logger);

			int firstResultIndex = 0;
			for (int projectFileIndex = 0; projectFileIndex < workspaceProjects.Count; ++projectFileIndex)
			{
				VSWorkspaceProjectFile currentProject = workspaceProjects[projectFileIndex];
				currentProject.AddResults([.. results.Skip(firstResultIndex).Take(requestCounts[projectFileIndex])], logger);
				firstResultIndex += requestCounts[projectFileIndex];

				foreach (ProjectTarget target in currentProject.ProjectTargets.OfType<ProjectTarget>())
				{
					if (_targetTypes.Count == 0 || (target.TargetRules != null && _targetTypes.Contains(target.TargetRules.Type)))
					{
						// Ignore errors.
						WriteVCProjectFileForTarget(currentProject.RootPath, target, vcFormat, filteredPlatforms, configurations, platformProjectGenerators, projectGenerationDescriptionData, logger);
						wroteVCProjectFiles = true;
					}
				}

				progress.Write(Interlocked.Increment(ref finished), total);
			}

			if (wroteVCProjectFiles)
			{
				DirectoryReference commonPropsDirectory = DirectoryReference.Combine(IntermediateProjectFilesPath, ProjectFilesFolder);
				try
				{
					string? systemIncludePaths = VCProjectFileGenerator.GetDefaultSystemIncludePaths(vcFormat, SupportedPlatforms.Contains(UnrealTargetPlatform.Win64), logger);
					VCProjectFileGenerator.WriteCommonPropsFile(commonPropsDirectory, vcFormat, systemIncludePaths, logger);
				}
				catch (Exception ex)
				{
					logger.LogWarning(ex, "Failed to create workspace project file {ProjectFilePath}.", FileReference.Combine(commonPropsDirectory, "UECommon.props").FullName);
				}
			}

			progress.Write(total, total);

			return true;
		}

		private bool WriteAvailableConfigurations()
		{
			Dictionary<string, AvailableConfiguration> availableConfigurations = [];
			HashSet<UnrealTargetPlatform> platformsToGenerate = [.. SupportedPlatforms];
			List<UnrealTargetPlatform> filteredPlatforms = [.. platformsToGenerate.Where(platform =>
			{
				// Skip deprecated unless explicitly listed in the Platforms setting or on the command line.
				return (!_deprecatedPlatforms.Contains(platform) || ProjectPlatforms.Contains(platform)) && UEBuildPlatform.IsPlatformAvailable(platform);
			})];

			for (int projectFileIndex = 0; projectFileIndex < GeneratedProjectFiles.Count; ++projectFileIndex)
			{
				if (GeneratedProjectFiles[projectFileIndex] is not VSWorkspaceProjectFile currentProject)
				{
					return false;
				}

				currentProject.CollectAvailableConfigurations(availableConfigurations, filteredPlatforms, new HashSet<UnrealTargetConfiguration>(SupportedConfigurations).ToList());
			}

			FileReference outputFile = FileReference.Combine(IntermediateProjectFilesPath, ProjectFilesFolder, _query);
			DirectoryReference.CreateDirectory(outputFile.Directory);
			using FileStream stream = new(outputFile.FullName, FileMode.Create, FileAccess.Write);

			var result = new
			{
				Targets = availableConfigurations,
			};
			JsonSerializer.Serialize(stream, result, options: VSWorkspaceProjectFile.GetJsonSerializerOptions(_jsonStyle));

			return true;
		}

		public override async Task<bool> GenerateProjectFilesAsync(PlatformProjectGeneratorCollection platformProjectGenerators, string[] arguments, ILogger logger)
		{
			if (_showVersionInfo)
			{
				logger.LogInformation("Workspace Generator Version: {WorkspaceGeneratorVersion}", WorkspaceGeneratorVersion);
				return true;
			}

			WriteVsConfigFile(logger, OnlyGameProject!.Directory);
			if (_generateVsConfigOnly)
			{
				return true;
			}

			bool includeAllPlatforms = true;
			ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);

			if (GeneratingGameProjectFiles || Unreal.IsEngineInstalled())
			{
				PrimaryProjectDirectory = OnlyGameProject!.Directory;
				PrimaryProjectName = OnlyGameProject.GetFileNameWithoutExtension();

				IntermediateProjectFilesDirectory =
					DirectoryReference.Combine(PrimaryProjectDirectory, "Intermediate", "ProjectFiles");
			}

			SetupSupportedPlatformsAndConfigurations(includeAllPlatforms: true, logger, out string supportedPlatformNames);
			logger.LogDebug("Supported platforms: {Platforms}", supportedPlatformNames);

			List<FileReference> allGames = FindGameProjects(logger);

			{
				// Find all of the target files.
				List<FileReference> allTargetFiles = DiscoverTargets(
					allGames,
					logger,
					OnlyGameProject,
					SupportedPlatforms,
					includeEngineSource: IncludeEngineSource,
					includeTempTargets: IncludeTempTargets);

				// If there are multiple targets of a given type for a project, use the order to determine which one gets a suffix.
				allTargetFiles = [.. allTargetFiles.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)];

				List<ProjectFile> engineProjects = [];
				List<ProjectFile> gameProjects = [];
				List<ProjectFile> modProjects = [];
				Dictionary<FileReference, ProjectFile> programProjects = [];
				Dictionary<RulesAssembly, DirectoryReference> rulesAssemblies = [];
				Dictionary<ProjectFile, FileReference> projectFileToUProjectFile = [];

				AddProjectsForAllTargets(
					platformProjectGenerators,
					allGames,
					allTargetFiles,
					arguments,
					engineProjects,
					gameProjects,
					projectFileToUProjectFile,
					programProjects,
					rulesAssemblies,
					logger);

				AddAllGameProjects(gameProjects);
			}

			if (!String.IsNullOrEmpty(_query))
			{
				return WriteAvailableConfigurations();
			}

			_fileHashCache = AcquireFileHashCache(IntermediateProjectFilesDirectory, logger);
			try
			{
				WriteProjectFiles(platformProjectGenerators, logger);
				WritePrimaryProjectFile(UBTProject, platformProjectGenerators, logger);
			}
			finally
			{
				await ReleaseFileHashCacheAsync(IntermediateProjectFilesDirectory, logger);
				_fileHashCache = null;
			}

			return true;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject,
			PlatformProjectGeneratorCollection platformProjectGenerators,
			ILogger logger)
		{
			try
			{
				FileReference primaryProjectFile = FileReference.Combine(
					IntermediateProjectFilesPath, ProjectFilesFolder, VSUnrealWorkspaceFileName);

				DirectoryReference.CreateDirectory(primaryProjectFile.Directory);

				// Collect all the resulting project files and aggregate the target-level data
				var aggregatedProjectInfo = GeneratedProjectFiles
					.Where(project => project is VSWorkspaceProjectFile)
					.OfType<VSWorkspaceProjectFile>()
					.SelectMany(project => project.ExportedTargetProjects)
					.GroupBy(targetProject => targetProject.TargetName)
					.Select(g => (g.Key, Target: new
					{
						TargetType = g.Select(i => i.TargetType).Distinct().Single(),
						TargetPath = g.Select(i => i.TargetPath).Distinct().Single(),
						ProjectPath = g.Select(i => i.ProjectPath).Distinct().Single(),
						Configurations = g.Select(i => i.Configuration).Distinct().ToList(),
						Platforms = g.Select(i => i.Platform).Distinct().ToList(),
						Architectures = g.Select(i => i.Architecture).Where(i => !String.IsNullOrEmpty(i)).Distinct().ToList(),
						ConfigurationsAndPlatforms = g.Select(i => String.Format("{0}-{1}{2}", i.Configuration, i.Platform, !String.IsNullOrEmpty(i.Architecture) ? "-" + i.Architecture : String.Empty)).Distinct().ToList(),
					}));

				// The inner Targets object is needed for schema compatibility with the Query Mode API.
				var result = new
				{
					Targets = aggregatedProjectInfo.ToDictionary(item => item.Key, item => item.Target)
				};

				using FileStream stream = new(primaryProjectFile.FullName, FileMode.Create, FileAccess.Write);
				JsonSerializer.Serialize(stream, result, VSWorkspaceProjectFile.GetJsonSerializerOptions(_jsonStyle));
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Failed to write root project file");
				return false;
			}

			return true;
		}

		/// <inheritdoc />
		protected override FileReference GetProjectLocation(string baseName)
		{
			return FileReference.Combine(IntermediateProjectFilesPath, ProjectFilesFolder, baseName + ProjectFileExtension);
		}

		private AvailableTargetsConfigurations? ReadProjectGenerateDescriptionFilePath()
		{
			if (String.IsNullOrEmpty(_targetDescriptionFile))
			{
				return null;
			}

			using FileStream stream = new(_targetDescriptionFile, FileMode.Open, FileAccess.Read);
			return JsonSerializer.Deserialize<AvailableTargetsConfigurations>(stream, VSWorkspaceProjectFile.GetJsonSerializerOptions(_jsonStyle));
		}

		private static readonly Dictionary<string, string> s_nodesToUpdate = new()
		{
			{ "NMakeBuildCommandLine", "$(_UProjectNMakeBuildCommandLine)" },
			{ "NMakeCleanCommandLine", "$(_UProjectNMakeCleanCommandLine)" },
			{ "NMakeCompileFileCommandLine", "$(_UProjectNMakeCompileFileCommandLine)" },
			{ "NMakeOutput", "$(_UProjectNMakeOutput)" },
			{ "NMakeReBuildCommandLine", "$(_UProjectNMakeReBuildCommandLine)" }
		};

		private static readonly HashSet<string> s_nodesAllowList =
		[
			"CleanDependsOn",
			"Configuration",
			"CppCleanDependsOn",
			"Import",
			"ImportGroup",
			"ItemDefinitionGroup",
			"ItemGroup",
			"NMakeBuildCommandLine",
			"NMakeCleanCommandLine",
			"NMakeCompile",
			"NMakeCompileFileCommandLine",
			"NMakeOutput",
			"NMakeReBuildCommandLine",
			"Platform",
			"Project",
			"ProjectConfiguration",
			"ProjectGuid",
			"PropertyGroup",
			"RootNamespace",
			"xml"
		];

		private static readonly HashSet<string> s_nodesBlockedList =
		[
			"AdditionalOptions",
			"ClCompile",
			"ClInclude",
			"IncludePath",
			"Manifest",
			"NMakeAssemblySearchPath",
			"NMakeForcedIncludes",
			"NMakeForcedUsingAssemblies",
			"NMakePreprocessorDefinitions",
			"None",
			"ProjectForcedIncludeFiles",
			"PropertyPageSchema",
			"ResourceCompile",
			"SourcePath",
			"UEModuleIncludePaths"
		];

		private static readonly List<Regex> s_blockedNodesListRegEx =
		[
			new Regex($"^{VCProjectFile.IncludeSearchPathsPropertyName}(_[0-9]+)?$"),
			new Regex($"^{VCProjectFile.PrecompiledHeaderOptionsPropertyName}(_[0-9]+)?$"),
			new Regex($"^{VCProjectFile.ForceIncludePathsPropertyName}(_[0-9]+)?$"),
			new Regex("ProjectAdditionalIncludeDirectories*"),
			new Regex("ProjectForcedIncludeFiles*")
		];

		/// <summary>
		/// Checks whether a pattern of the blocked nodes matches a node name
		/// </summary>
		/// <param name="nodeName">Name of the node</param>
		/// <returns>True if any pattern matches the name</returns>
		internal static bool IsBlockedByPattern(string nodeName) => s_blockedNodesListRegEx.Any(regEx => regEx.IsMatch(nodeName));

		private static VCProjectFileFormat GetVCProjectFileFormat(ILogger logger)
		{
			// Enumerate all the valid installations. This list is already sorted by preference.
			List<VisualStudioInstallation> installations = [.. MicrosoftPlatformSDK.FindVisualStudioInstallations(logger).Where(x => WindowsPlatform.HasCompiler(x.Compiler, UnrealArch.X64, logger))];

			// Get the corresponding project file format
			VCProjectFileFormat format = VCProjectFileFormat.Default;
			foreach (VisualStudioInstallation installation in installations)
			{
				if (installation.Compiler == WindowsCompiler.VisualStudio2022)
				{
					format = VCProjectFileFormat.VisualStudio2022;
					break;
				}
				else if (installation.Compiler == WindowsCompiler.VisualStudio2026)
				{
					format = VCProjectFileFormat.VisualStudio2026;
					break;
				}
			}

			return format;
		}

		private static bool IncludePlatform(AvailableConfiguration? availableConfiguration, UnrealTargetPlatform platform, IList<UnrealTargetPlatform> filteredPlatforms)
		{
			if (availableConfiguration == null || availableConfiguration.Platforms.Contains(platform.ToString()))
			{
				filteredPlatforms.Add(platform);
				return true;
			}

			return false;
		}

		private static bool IncludeConfiguration(AvailableConfiguration? availableConfiguration, UnrealTargetConfiguration configuration, IList<UnrealTargetConfiguration> filteredConfigurations)
		{
			if (availableConfiguration == null || availableConfiguration.Configurations.Contains(configuration.ToString()))
			{
				filteredConfigurations.Add(configuration);
				return true;
			}

			return false;
		}

		private static bool WriteVCProjectFileForTarget(
			DirectoryReference rootPath,
			ProjectTarget target,
			VCProjectFileFormat format,
			List<UnrealTargetPlatform> platforms,
			List<UnrealTargetConfiguration> configurations,
			PlatformProjectGeneratorCollection platformProjectGenerators,
			Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData,
			ILogger logger)
		{
			AvailableConfiguration? availableConfiguration = null;
			List<UnrealTargetPlatform> filteredPlatforms = platforms;
			List<UnrealTargetConfiguration> filteredConfigurations = configurations;
			FileReference output = FileReference.Combine(rootPath, $"{target.TargetFilePath.GetFileNameWithoutAnyExtensions()}.proj");

			try
			{
				if (projectGenerationDescriptionData != null)
				{
					if (!projectGenerationDescriptionData.TryGetValue(target.Name, out availableConfiguration))
					{
						availableConfiguration = new AvailableConfiguration();
					}
				}

				if (target.TargetRules != null)
				{
					if (target.TargetRules.Type == TargetType.Program)
					{
						return true;
					}

					if (target.TargetRules.Type == TargetType.Editor)
					{
						filteredPlatforms = [];
						IncludePlatform(availableConfiguration, BuildHostPlatform.Current.Platform, filteredPlatforms);

						filteredConfigurations = [];
						IncludeConfiguration(availableConfiguration, UnrealTargetConfiguration.Debug, filteredConfigurations);
						IncludeConfiguration(availableConfiguration, UnrealTargetConfiguration.DebugGame, filteredConfigurations);
						IncludeConfiguration(availableConfiguration, UnrealTargetConfiguration.Development, filteredConfigurations);
					}
				}

				if (availableConfiguration != null && filteredPlatforms == platforms && filteredConfigurations == configurations)
				{
					filteredPlatforms = [];
					filteredConfigurations = [];

					foreach (UnrealTargetPlatform platform in platforms)
					{
						IncludePlatform(availableConfiguration, platform, filteredPlatforms);
					}

					foreach (UnrealTargetConfiguration configuration in configurations)
					{
						IncludeConfiguration(availableConfiguration, configuration, filteredConfigurations);
					}
				}

				if (filteredPlatforms.Count == 0 || filteredConfigurations.Count == 0)
				{
					return true;
				}

				VCProjectFileSettings settings = new();
				settings.MaxSharedIncludePaths = 0;
				settings.ShareNMakeCommandLines = false;

				VCProjectFile vcProject = new(output, rootPath, format, false, true, null, settings, true);
				vcProject.ProjectTargets.Add(target);
				if (vcProject.WriteProjectFile(filteredPlatforms, filteredConfigurations, platformProjectGenerators, logger))
				{
					XmlDocument xmlDoc = new();
					xmlDoc.Load(output.FullName);

					List<XmlNode> removedChildNodes = [];

					Queue<XmlNode> nodes = new();
					nodes.Enqueue(xmlDoc);

					while (nodes.Count != 0)
					{
						XmlNode node = nodes.Dequeue();
						using (XmlNodeList nodeList = node.ChildNodes)
						{
							if (nodeList != null)
							{
								foreach (XmlNode childNode in nodeList)
								{
									if (childNode != null && childNode.NodeType != XmlNodeType.Text)
									{
										if (s_nodesAllowList.Contains(childNode.Name))
										{
											nodes.Enqueue(childNode);
											continue;
										}
										else if (s_nodesBlockedList.Contains(childNode.Name))
										{
											removedChildNodes.Add(childNode);
											continue;
										}
										else
										{
											if (IsBlockedByPattern(childNode.Name))
											{
												removedChildNodes.Add(childNode);
											}

											nodes.Enqueue(childNode);
											continue;
										}
									}
									else
									{
										if (s_nodesToUpdate.TryGetValue(node.Name, out string? newNodeValue) && !String.IsNullOrEmpty(newNodeValue))
										{
											node.InnerText = newNodeValue;
										}
									}
								}
							}
						}

						foreach (XmlNode childNode in removedChildNodes)
						{
							node.RemoveChild(childNode);
						}

						if (node.ChildNodes.Count == 0 && node.Attributes?.Count == 0)
						{
							node.ParentNode?.RemoveChild(node);
						}

						removedChildNodes.Clear();
					}

					xmlDoc.Save(output.FullName);
				}
				else
				{
					throw new BuildException("Failed to create workspace project file {0}", output.FullName);
				}
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Failed to create workspace project files. Disabling Visual Studio workspace MSBuild integration for target {TargetName}.", target.Name);
				if (File.Exists(output.FullName))
				{
					File.Delete(output.FullName);
				}

				return false;
			}

			return true;
		}

		private static bool WriteVsConfigFile(ILogger logger, DirectoryReference primaryProjectPath)
		{
			StringBuilder vsConfigFileContent = new();

			vsConfigFileContent.AppendLine("{");
			vsConfigFileContent.AppendLine("  \"version\": \"1.0\",");
			vsConfigFileContent.AppendLine("  \"components\": [");
			IEnumerable<string> components = MicrosoftPlatformSDK.GetVisualStudioSuggestedComponents(VCProjectFileFormat.VisualStudio2022);
			string componentsString = String.Join($",{Environment.NewLine}    ", components.Select(x => $"\"{x}\""));
			vsConfigFileContent.AppendLine($"    {componentsString}");
			vsConfigFileContent.AppendLine("  ]");
			vsConfigFileContent.AppendLine("}");

			FileReference vsConfigFileName = FileReference.Combine(primaryProjectPath, ".vsconfig");
			return WriteFileIfChanged(vsConfigFileName.FullName, vsConfigFileContent.ToString(), logger);
		}
	}
}
