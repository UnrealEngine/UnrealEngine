// Copyright Epic Games, Inc. All Rights Reserved.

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

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Platforms to generate project files for
		/// </summary>
		[CommandLine("-Platforms=", ListSeparator = '+')]
		HashSet<UnrealTargetPlatform> _platforms = [];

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
		/// Should format JSON files in human readable form, or use packed one without indents
		/// </summary>
		[CommandLine("-Minimize", Value = nameof(JsonWriterStyle.Compact))]
		private JsonWriterStyle _minimize = JsonWriterStyle.Readable;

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

		public override bool ShouldGenerateIntelliSenseData() => true;

		public override void CleanProjectFiles(DirectoryReference InPrimaryProjectDirectory, string InPrimaryProjectName,
			DirectoryReference InIntermediateProjectFilesDirectory, ILogger Logger)
		{
			DirectoryReference.Delete(InPrimaryProjectDirectory);
		}

		protected override void ConfigureProjectFileGeneration(string[] Arguments, ref bool IncludeAllPlatforms, ILogger Logger)
		{
			base.ConfigureProjectFileGeneration(Arguments, ref IncludeAllPlatforms, Logger);
		}

		protected override ProjectFile AllocateProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
		{
			VSWorkspaceProjectFile projectFile = new(InitFilePath, BaseDir, rootPath: InitFilePath.Directory,
				arguments: _arguments, targetTypes: _targetTypes);
			return projectFile;
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			Dictionary<string, AvailableConfiguration>? projectGenerationDescriptionData = ReadProjectGenerateDescriptionFilePath()?.Targets;
			using ProgressWriter progress = new("Writing project files...", true, Logger);
			List<ProjectFile> projectsToGenerate = [.. GeneratedProjectFiles];
			if (_projectNames.Any())
			{
				projectsToGenerate = [.. projectsToGenerate.Where(project =>
					_projectNames.Contains(project.ProjectFilePath.GetFileNameWithoutAnyExtensions()))];
			}

			int totalProjectFileCount = projectsToGenerate.Count;

			HashSet<UnrealTargetPlatform> platformsToGenerate = [.. SupportedPlatforms];
			if (_platforms.Any())
			{
				platformsToGenerate.IntersectWith(_platforms);
			}

			List<UnrealTargetPlatform> filteredPlatforms = [.. platformsToGenerate.Where(platform =>
			{
				// Skip deprecated unless explicitly specified in the command line.
				return (!_deprecatedPlatforms.Contains(platform) || _platforms.Contains(platform)) && UEBuildPlatform.IsPlatformAvailable(platform);
			})];

			HashSet<UnrealTargetConfiguration> configurationsToGenerate = [.. SupportedConfigurations];
			if (_targetConfigurations.Any())
			{
				configurationsToGenerate.IntersectWith(_targetConfigurations);
			}

			List<UnrealTargetConfiguration> configurations = [.. configurationsToGenerate];
			VCProjectFileFormat vcFormat = GetVCProjectFileFormat(Logger);
			bool wroteVCProjectFiles = false;

			for (int projectFileIndex = 0; projectFileIndex < projectsToGenerate.Count; ++projectFileIndex)
			{
				if (projectsToGenerate[projectFileIndex] is not VSWorkspaceProjectFile currentProject)
				{
					return false;
				}

				if (!currentProject.WriteProjectFile(filteredPlatforms, configurations, PlatformProjectGenerators, _minimize, Logger, projectGenerationDescriptionData, vcFormat))
				{
					return false;
				}

				foreach (ProjectTarget target in currentProject.ProjectTargets.OfType<ProjectTarget>())
				{
					if (!_targetTypes.Any() || (target.TargetRules != null && _targetTypes.Contains(target.TargetRules.Type)))
					{
						// Ignore errors.
						WriteVCProjectFileForTarget(currentProject.RootPath, target, vcFormat, filteredPlatforms, configurations, PlatformProjectGenerators, projectGenerationDescriptionData, Logger);
						wroteVCProjectFiles = true;
					}
				}

				progress.Write(projectFileIndex + 1, totalProjectFileCount);
			}

			if (wroteVCProjectFiles)
			{
				WriteVCProjectCommonPropsFile(DirectoryReference.Combine(IntermediateProjectFilesPath, ProjectFilesFolder), vcFormat, Logger);
			}

			progress.Write(totalProjectFileCount, totalProjectFileCount);

			return true;
		}

		private bool WriteAvailableConfigurations()
		{
			Dictionary<string, AvailableConfiguration> availableConfigurations = [];
			HashSet<UnrealTargetPlatform> platformsToGenerate = [.. SupportedPlatforms];
			List<UnrealTargetPlatform> filteredPlatforms = [.. platformsToGenerate.Where(platform =>
			{
				// Skip deprecated unless explicitly specified in the command line.
				return (!_deprecatedPlatforms.Contains(platform) || _platforms.Contains(platform)) && UEBuildPlatform.IsPlatformAvailable(platform);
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
			JsonSerializer.Serialize(stream, result, options: new JsonSerializerOptions()
			{
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
				WriteIndented = _minimize == JsonWriterStyle.Readable,
			});

			return true;
		}

		public override Task<bool> GenerateProjectFilesAsync(PlatformProjectGeneratorCollection PlatformProjectGenerators, string[] Arguments, ILogger Logger)
		{
			if (_showVersionInfo)
			{
				Logger.LogInformation("Workspace Generator Version: {WorkspaceGeneratorVersion}", WorkspaceGeneratorVersion);
				return Task.FromResult(true);
			}

			WriteVsConfigFile(Logger, OnlyGameProject!.Directory);
			if (_generateVsConfigOnly)
			{
				return Task.FromResult(true);
			}

			bool includeAllPlatforms = true;
			ConfigureProjectFileGeneration(Arguments, ref includeAllPlatforms, Logger);

			if (bGeneratingGameProjectFiles || Unreal.IsEngineInstalled())
			{
				PrimaryProjectPath = OnlyGameProject!.Directory;
				PrimaryProjectName = OnlyGameProject.GetFileNameWithoutExtension();

				IntermediateProjectFilesPath =
					DirectoryReference.Combine(PrimaryProjectPath, "Intermediate", "ProjectFiles");
			}

			SetupSupportedPlatformsAndConfigurations(IncludeAllPlatforms: true, Logger, out string supportedPlatformNames);
			Logger.LogDebug("Supported platforms: {Platforms}", supportedPlatformNames);

			List<FileReference> allGames = FindGameProjects(Logger);

			{
				// Find all of the target files.
				List<FileReference> allTargetFiles = DiscoverTargets(
					allGames,
					Logger,
					OnlyGameProject,
					SupportedPlatforms,
					bIncludeEngineSource: IncludeEngineSource,
					bIncludeTempTargets: IncludeTempTargets);

				// If there are multiple targets of a given type for a project, use the order to determine which one gets a suffix.
				allTargetFiles = [.. allTargetFiles.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)];

				List<ProjectFile> engineProjects = [];
				List<ProjectFile> gameProjects = [];
				List<ProjectFile> modProjects = [];
				Dictionary<FileReference, ProjectFile> programProjects = [];
				Dictionary<RulesAssembly, DirectoryReference> rulesAssemblies = [];
				Dictionary<ProjectFile, FileReference> projectFileToUProjectFile = [];

				AddProjectsForAllTargets(
					PlatformProjectGenerators,
					allGames,
					allTargetFiles,
					Arguments,
					engineProjects,
					gameProjects,
					projectFileToUProjectFile,
					programProjects,
					rulesAssemblies,
					Logger);

				AddAllGameProjects(gameProjects);
			}

			if (!String.IsNullOrEmpty(_query))
			{
				return Task.FromResult(WriteAvailableConfigurations());
			}

			WriteProjectFiles(PlatformProjectGenerators, Logger);
			WritePrimaryProjectFile(UBTProject, PlatformProjectGenerators, Logger);

			return Task.FromResult(true);
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? UBTProject,
			PlatformProjectGeneratorCollection PlatformProjectGenerators,
			ILogger Logger)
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
				JsonSerializer.Serialize(stream, result, new JsonSerializerOptions
				{
					PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
					WriteIndented = _minimize == JsonWriterStyle.Readable,
				});
			}
			catch (Exception ex)
			{
				Logger.LogWarning(ex, "Failed to write root project file");
				return false;
			}

			return true;
		}

		/// <inheritdoc />
		protected override FileReference GetProjectLocation(string BaseName)
		{
			return FileReference.Combine(IntermediateProjectFilesPath, ProjectFilesFolder, BaseName + ProjectFileExtension);
		}

		private AvailableTargetsConfigurations? ReadProjectGenerateDescriptionFilePath()
		{
			if (String.IsNullOrEmpty(_targetDescriptionFile))
			{
				return null;
			}

			using FileStream stream = new(_targetDescriptionFile, FileMode.Open, FileAccess.Read);
			return JsonSerializer.Deserialize<AvailableTargetsConfigurations>(stream, new JsonSerializerOptions
			{
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			});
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
			"SourcePath"
		];

		private static readonly List<Regex> s_blockedNodesListRegEx =
		[
			new Regex("ClCompile_AdditionalIncludeDirectories*"),
			new Regex("ClCompile_AdditionalOptions*"),
			new Regex("ClCompile_ForcedIncludeFiles*"),
			new Regex("ProjectAdditionalIncludeDirectories*"),
			new Regex("ProjectForcedIncludeFiles*")
		];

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
											foreach (Regex regEx in s_blockedNodesListRegEx)
											{
												if (regEx.Match(childNode.Name).Success)
												{
													removedChildNodes.Add(childNode);
													continue;
												}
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

		private void WriteVCProjectCommonPropsFile(DirectoryReference rootPath, VCProjectFileFormat format, ILogger logger)
		{
			FileReference output = FileReference.Combine(rootPath, "UECommon.props");

			try
			{
				StringBuilder vcCommonTargetFileContent = new();
				vcCommonTargetFileContent.AppendLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");
				vcCommonTargetFileContent.AppendLine("<Project xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">");

				// Project globals (project GUID, project type, SCC bindings, etc)
				{
					string toolVersionString = VCProjectFileGenerator.GetProjectFileToolVersionString(format);
					vcCommonTargetFileContent.AppendLine("  <PropertyGroup Label=\"Globals\">");
					vcCommonTargetFileContent.AppendLine("    <Keyword>MakeFileProj</Keyword>");
					VCProjectFileGenerator.AppendPlatformToolsetProperty(vcCommonTargetFileContent, format);
					vcCommonTargetFileContent.AppendLine("    <MinimumVisualStudioVersion>{0}</MinimumVisualStudioVersion>", toolVersionString);
					vcCommonTargetFileContent.AppendLine("    <VCProjectVersion>{0}</VCProjectVersion>", toolVersionString);
					vcCommonTargetFileContent.AppendLine("    <NMakeUseOemCodePage>true</NMakeUseOemCodePage>"); // Fixes mojibake with non-Latin character sets (UE-102825)
					vcCommonTargetFileContent.AppendLine("    <TargetRuntime>Native</TargetRuntime>");
					vcCommonTargetFileContent.AppendLine("  </PropertyGroup>");
				}

				// Write the default configuration info
				vcCommonTargetFileContent.AppendLine("  <PropertyGroup Label=\"Configuration\">");
				vcCommonTargetFileContent.AppendLine($"    <ConfigurationType>{PlatformProjectGenerator.DefaultPlatformConfigurationType}</ConfigurationType>");
				VCProjectFileGenerator.AppendPlatformToolsetProperty(vcCommonTargetFileContent, format);
				vcCommonTargetFileContent.AppendLine("  </PropertyGroup>");

				vcCommonTargetFileContent.AppendLine("  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.Default.props\" />");
				vcCommonTargetFileContent.AppendLine("  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.props\" />");

				// Write the common and invalid configuration values
				{
					const string InvalidMessage = "echo The selected platform/configuration is not valid for this target.";

					string projectRelativeUnusedDirectory = ProjectFile.NormalizeProjectPath(DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "Build", "Unused"));

					vcCommonTargetFileContent.AppendLine("  <PropertyGroup>");

					DirectoryReference batchFilesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles");
					vcCommonTargetFileContent.AppendLine("    <BuildBatchScript>{0}</BuildBatchScript>", ProjectFile.EscapePath(ProjectFile.NormalizeProjectPath(FileReference.Combine(batchFilesDirectory, "Build.bat"))));
					vcCommonTargetFileContent.AppendLine("    <RebuildBatchScript>{0}</RebuildBatchScript>", ProjectFile.EscapePath(ProjectFile.NormalizeProjectPath(FileReference.Combine(batchFilesDirectory, "Rebuild.bat"))));
					vcCommonTargetFileContent.AppendLine("    <CleanBatchScript>{0}</CleanBatchScript>", ProjectFile.EscapePath(ProjectFile.NormalizeProjectPath(FileReference.Combine(batchFilesDirectory, "Clean.bat"))));
					vcCommonTargetFileContent.AppendLine("    <NMakeBuildCommandLine>{0}</NMakeBuildCommandLine>", InvalidMessage);
					vcCommonTargetFileContent.AppendLine("    <NMakeReBuildCommandLine>{0}</NMakeReBuildCommandLine>", InvalidMessage);
					vcCommonTargetFileContent.AppendLine("    <NMakeCleanCommandLine>{0}</NMakeCleanCommandLine>", InvalidMessage);
					vcCommonTargetFileContent.AppendLine("    <NMakeOutput>Invalid Output</NMakeOutput>", InvalidMessage);
					vcCommonTargetFileContent.AppendLine("    <OutDir>{0}{1}</OutDir>", projectRelativeUnusedDirectory, Path.DirectorySeparatorChar);
					vcCommonTargetFileContent.AppendLine("    <IntDir>{0}{1}</IntDir>", projectRelativeUnusedDirectory, Path.DirectorySeparatorChar);
					// NOTE: We are intentionally overriding defaults for these paths with empty strings.  We never want Visual Studio's
					//       defaults for these fields to be propagated, since they are version-sensitive paths that may not reflect
					//       the environment that UBT is building in.  We'll set these environment variables ourselves!
					// NOTE: We don't touch 'ExecutablePath' because that would result in Visual Studio clobbering the system "Path"
					//       environment variable
					vcCommonTargetFileContent.AppendLine("    <IncludePath />");
					vcCommonTargetFileContent.AppendLine("    <ReferencePath />");
					vcCommonTargetFileContent.AppendLine("    <LibraryPath />");
					vcCommonTargetFileContent.AppendLine("    <LibraryWPath />");
					vcCommonTargetFileContent.AppendLine("    <SourcePath />");
					vcCommonTargetFileContent.AppendLine("    <ExcludePath />");

					// Add all the default system include paths
					if (OperatingSystem.IsWindows())
					{
						if (SupportedPlatforms.Contains(UnrealTargetPlatform.Win64))
						{
							vcCommonTargetFileContent.AppendLine("    <DefaultSystemIncludePaths>{0}</DefaultSystemIncludePaths>", VCToolChain.GetVCIncludePaths(UnrealTargetPlatform.Win64, VCProjectFileGenerator.GetCompilerForIntellisense(format), WindowsCompiler.Default, null, null, logger));
						}
					}
					else
					{
						vcCommonTargetFileContent.AppendLine("    <DefaultSystemIncludePaths />");
					}

					vcCommonTargetFileContent.AppendLine("  </PropertyGroup>");

				}

				// Write default import group
				vcCommonTargetFileContent.AppendLine("  <ImportGroup Label=\"PropertySheets\">");
				vcCommonTargetFileContent.AppendLine("    <Import Project=\"$(UserRootDir)\\Microsoft.Cpp.$(Platform).user.props\" Condition=\"exists('$(UserRootDir)\\Microsoft.Cpp.$(Platform).user.props')\" Label=\"LocalAppDataPlatform\" />");
				vcCommonTargetFileContent.AppendLine("  </ImportGroup>");

				vcCommonTargetFileContent.AppendLine("</Project>");

				Utils.WriteFileIfChanged(output, vcCommonTargetFileContent.ToString(), logger);
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Failed to create workspace project file {ProjectFilePath}.", output.FullName);
			}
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
