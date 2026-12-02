// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.ProjectFiles.VisualStudio;

namespace UnrealBuildTool
{
	class RiderProjectFileGenerator : ProjectFileGenerator
	{
		public override string ProjectFileExtension => ".json";

		private readonly CommandLineArguments _arguments;

		/// <summary>
		/// List of deprecated platforms.
		/// Don't generate project model for these platforms unless they are specified in "Platforms" console arguments. 
		/// </summary>
		/// <returns></returns>
		private readonly HashSet<UnrealTargetPlatform> _deprecatedPlatforms = [];

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// When specified only primary project file (root.json) will be generated.
		/// Normally project files for specific configurations are generated together with primary project file.
		/// </summary>
		[CommandLine("-OnlyPrimaryProjectFile")]
		bool _onlyPrimaryProjectFile = false;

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
#pragma warning restore IDE0044

		public RiderProjectFileGenerator(FileReference? inOnlyGameProject,
			CSharpProjectCache csharpProjCache,
			CommandLineArguments inArguments)
			: base(inOnlyGameProject, csharpProjCache)
		{
			_arguments = inArguments;
			_arguments.ApplyTo(this);
		}

		public override bool ShouldGenerateIntelliSenseData() => true;

		/// <inheritdoc/>
		internal override bool RunsSharedGenerationSteps => false;

		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName,
			DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
			DirectoryReference.Delete(inPrimaryProjectDirectory);
		}

		/// <summary>
		/// Sets the options of Rider project generation, and applies -Game
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		internal void ConfigureProjectFileGeneration(string[] arguments)
		{
			IncludeConfigFiles = true;
			IncludeEngineSource = true;
			IncludeDocumentation = false;
			IncludeShaderSource = true;
			GenerateProjectFiles = true;
			IncludeTemplateFiles = false;
			IncludeTestAndShippingConfigurations = true;
			IncludeEnginePrograms = true; // It's true by default, but I like to have things explicit

			if (arguments.Any(x => x.Equals("-Game", StringComparison.OrdinalIgnoreCase)))
			{
				if (OnlyGameProject == null)
				{
					throw new BuildException("A game project path was not specified, which is required when passing -game on the command line");
				}

				IncludeEnginePrograms = false;
				GeneratingGameProjectFiles = true;
			}
		}

		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			RiderProjectFile projectFile = new(initFilePath, baseDir, rootPath: initFilePath.Directory,
				arguments: _arguments, targetTypes: _targetTypes, generationContext: GenerationContext);
			return projectFile;
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			if (_onlyPrimaryProjectFile)
			{
				return true;
			}

			using (ProgressWriter progress = new("Writing project files...", true, logger))
			{
				List<ProjectFile> projectsToGenerate = [.. GeneratedProjectFiles];
				if (_projectNames.Count != 0)
				{
					projectsToGenerate = [.. projectsToGenerate.Where(it =>
						_projectNames.Contains(it.ProjectFilePath.GetFileNameWithoutAnyExtensions()))];
				}

				int totalProjectFileCount = projectsToGenerate.Count;

				HashSet<UnrealTargetPlatform> platformsToGenerate = [.. SupportedPlatforms];
				if (ProjectPlatforms.Count != 0)
				{
					platformsToGenerate.IntersectWith(ProjectPlatforms);
				}

				List<UnrealTargetPlatform> filteredPlatforms = [.. platformsToGenerate.Where(it =>
				{
					// Skip deprecated platforms if they are not listed in the Platforms setting or on the command line
					if (_deprecatedPlatforms.Contains(it) && !ProjectPlatforms.Contains(it))
					{
						return false;
					}

					if (UEBuildPlatform.IsPlatformAvailable(it))
					{
						return true;
					}

					logger.LogWarning(
						"Platform {Platform} is not a valid platform to build. Check that the SDK is installed properly",
						it);
					logger.LogWarning("Platform will be ignored in project file generation");
					return false;
				})];

				HashSet<UnrealTargetConfiguration> configurationsToGenerate = [.. SupportedConfigurations];
				if (_targetConfigurations.Count != 0)
				{
					configurationsToGenerate.IntersectWith(_targetConfigurations);
				}

				for (int projectFileIndex = 0; projectFileIndex < projectsToGenerate.Count; ++projectFileIndex)
				{
					RiderProjectFile? curProject = projectsToGenerate[projectFileIndex] as RiderProjectFile;
					if (curProject != null)
					{
						if (!curProject.WriteProjectFile(filteredPlatforms, [.. configurationsToGenerate],
							platformProjectGenerators, _minimize, logger))
						{
							return false;
						}
					}

					progress.Write(projectFileIndex + 1, totalProjectFileCount);
				}

				progress.Write(totalProjectFileCount, totalProjectFileCount);
			}

			return true;
		}

		private FileReference GetRiderProjectLocation(string generatedProjectName)
		{
			if (OnlyGameProject != null && FileReference.Exists(OnlyGameProject))
			{
				return FileReference.Combine(OnlyGameProject.Directory, "Intermediate", "ProjectFiles", ".Rider", generatedProjectName);
			}
			else
			{
				return FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", ".Rider", generatedProjectName);
			}
		}

		private void AddProjectsForAllTargets(
			PlatformProjectGeneratorCollection platformProjectGenerators,
			List<FileReference> allGames,
			ILogger logger,
			out ProjectFile? engineProject,
			out List<ProjectFile> gameProjects,
			out Dictionary<FileReference, ProjectFile> programProjects)
		{
			// As we're creating project files, we'll also keep track of whether we created an "engine" project and return that if we have one
			engineProject = null;
			gameProjects = [];
			programProjects = [];

			// Find all of the target files.  This will filter out any modules or targets that don't
			// belong to platforms we're generating project files for.
			List<FileReference> allTargetFiles = DiscoverTargets(allGames, logger, OnlyGameProject, SupportedPlatforms, includeEngineSource: IncludeEngineSource, includeTempTargets: IncludeTempTargets);

			// Sort the targets by name. When we have multiple targets of a given type for a project, we'll use the order to determine which goes in the primary project file (so that client names with a suffix will go into their own project).
			allTargetFiles = [.. allTargetFiles.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)];

			// Separate the .target.cs files that are platform extension specializations, per target name. These will be added alongside their base target.cs
			HashSet<FileReference> allSubTargetFiles;
			Dictionary<string, List<FileReference>> allSubTargetFilesPerTarget;
			GetPlatformSpecializationsSubTargetsForAllTargets(allTargetFiles, out allSubTargetFiles, out allSubTargetFilesPerTarget);

			foreach (FileReference targetFilePath in allTargetFiles.Except(allSubTargetFiles))
			{
				string targetName = targetFilePath.GetFileNameWithoutAnyExtensions();

				// Check to see if this is an Engine target.  That is, the target is located under the "Engine" folder
				bool isEngineTarget = false;
				bool wantProjectFileForTarget = true;
				bool forceProgramInProject = false;
				if (targetFilePath.IsUnderDirectory(Unreal.EngineDirectory))
				{
					// This is an engine target
					isEngineTarget = true;

					// A program passed with -project= is wanted whatever IncludeEnginePrograms says
					if (DoesProgramMatchOnlyGameProject(targetFilePath))
					{
						forceProgramInProject = true;
					}
					else if (Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source/Programs").Any(x => targetFilePath.IsUnderDirectory(x)))
					{
						wantProjectFileForTarget = IncludeEnginePrograms;
					}
					else if (targetFilePath.IsUnderDirectory(Unreal.EngineSourceDirectory))
					{
						wantProjectFileForTarget = IncludeEngineSource;
					}
				}

				if (wantProjectFileForTarget)
				{
					RulesAssembly rulesAssembly;

					FileReference? checkProjectFile =
						allGames.FirstOrDefault(x => targetFilePath.IsUnderDirectory(x.Directory));
					// A program's target file can be outside its .uproject directory, so use the -project= program's project, or look the project up by name
					if (checkProjectFile == null && forceProgramInProject)
					{
						checkProjectFile = OnlyGameProject;
					}
					if (checkProjectFile == null && targetFilePath.ContainsName("Programs", 0))
					{
						string baseName = targetFilePath.GetFileNameWithoutAnyExtensions();
						checkProjectFile = allGames.FirstOrDefault(x => x.GetFileNameWithoutAnyExtensions().Equals(baseName, StringComparison.OrdinalIgnoreCase));
					}
					if (checkProjectFile == null)
					{
						rulesAssembly = RulesCompiler.CreateEngineRulesAssembly(false, false, false, logger);
					}
					else
					{
						rulesAssembly = RulesCompiler.CreateProjectRulesAssembly(checkProjectFile, false, false, false, logger);
					}

					// Create target rules for all of the platforms and configuration combinations that we want to enable support for.
					// Just use the current platform as we only need to recover the target type and both should be supported for all targets...
					TargetRules targetRulesObject = rulesAssembly.CreateTargetRules(targetName,
						BuildHostPlatform.Current.Platform, UnrealTargetConfiguration.Development, null, checkProjectFile,
						null, logger, false, TargetRulesValidationOptions.ValidateTargetAndSDK, UnrealIntermediateEnvironment.Default, GenerationContext);

					bool isProgramTarget = false;

					DirectoryReference? gameFolder = null;
					string projectFileNameBase;
					if (targetRulesObject.Type == TargetType.Program)
					{
						if (!forceProgramInProject && !IncludeEnginePrograms && isEngineTarget)
						{
							continue;
						}
						isProgramTarget = true;
						projectFileNameBase = targetName;
					}
					else if (isEngineTarget)
					{
						projectFileNameBase = EngineProjectFileNameBase;
					}
					else
					{
						// Figure out which game project this target belongs to
						FileReference? projectInfo = FindGameContainingFile(allGames, targetFilePath);
						if (projectInfo == null)
						{
							throw new BuildException("Found a non-engine target file (" + targetFilePath +
													 ") that did not exist within any of the known game folders");
						}

						gameFolder = projectInfo.Directory;
						projectFileNameBase = projectInfo.GetFileNameWithoutExtension();
					}

					// Get the suffix to use for this project file. If we have multiple targets of the same type, we'll have to split them out into separate IDE project files.
					string? generatedProjectName = targetRulesObject.GeneratedProjectName;
					if (generatedProjectName == null)
					{
						Lazy<ProjectFile>? existingProjectFile;
						if (targetRulesObject.bExplicitTargetForType ||
							(ProjectFileMap.TryGetValue(GetRiderProjectLocation(projectFileNameBase), out existingProjectFile) &&
							existingProjectFile.Value.ProjectTargets.Any(x => x.TargetRules!.Type == targetRulesObject.Type)))
						{
							generatedProjectName = targetRulesObject.Name;
						}
						else
						{
							generatedProjectName = projectFileNameBase;
						}
					}

					FileReference projectFilePath = GetRiderProjectLocation(generatedProjectName);
					if (targetRulesObject.Type == TargetType.Game || targetRulesObject.Type == TargetType.Client ||
						targetRulesObject.Type == TargetType.Server)
					{
						// Allow platforms to generate stub projects here...
						platformProjectGenerators.GenerateGameProjectStubs(
							inGenerator: this,
							inTargetName: targetName,
							inTargetFilepath: targetFilePath.FullName,
							inTargetRules: targetRulesObject,
							inPlatforms: SupportedPlatforms,
							inConfigurations: SupportedConfigurations);
					}

					DirectoryReference baseFolder;
					if (isProgramTarget)
					{
						baseFolder = targetFilePath.Directory;
					}
					else if (isEngineTarget)
					{
						baseFolder = Unreal.EngineDirectory;
					}
					else
					{
						baseFolder = gameFolder!;
					}

					ProjectFile projectFile = FindOrAddProject(projectFilePath, baseFolder);
					projectFile.IsForeignProject =
						checkProjectFile != null && !NativeProjectsBase.IsNativeProject(checkProjectFile, logger);
					projectFile.IsGeneratedProject = true;
					projectFile.IsStubProject = Unreal.IsProjectInstalled();
					if (targetRulesObject.bBuildInSolutionByDefault.HasValue)
					{
						projectFile.ShouldBuildByDefaultForSolutionTargets =
							targetRulesObject.bBuildInSolutionByDefault.Value;
					}

					// Add the project to the right output list
					if (isProgramTarget)
					{
						programProjects[targetFilePath] = projectFile;
					}
					else if (isEngineTarget)
					{
						engineProject = projectFile;
						if (Unreal.IsEngineInstalled())
						{
							// Allow engine projects to be created but not built for Installed Engine builds
							engineProject.IsForeignProject = false;
							engineProject.IsGeneratedProject = true;
							engineProject.IsStubProject = true;
						}
					}
					else
					{
						if (!gameProjects.Contains(projectFile))
						{
							gameProjects.Add(projectFile);

							// Add the .uproject file for this game/template
							FileReference uprojectFilePath =
								FileReference.Combine(baseFolder, projectFileNameBase + ".uproject");
							if (FileReference.Exists(uprojectFilePath))
							{
								projectFile.AddFileToProject(uprojectFilePath, baseFolder);
							}
							else
							{
								throw new BuildException(
									"Not expecting to find a game with no .uproject file.  File '{0}' doesn't exist",
									uprojectFilePath);
							}
						}
					}

					foreach (Project existingProjectTarget in projectFile.ProjectTargets)
					{
						if (existingProjectTarget.TargetRules!.Type == targetRulesObject.Type)
						{
							throw new BuildException(
								"Not expecting project {0} to already have a target rules of with configuration name {1} ({2}) while trying to add: {3}",
								projectFilePath, targetRulesObject.Type.ToString(),
								existingProjectTarget.TargetRules.ToString(), targetRulesObject.ToString());
						}

						// Not expecting to have both a game and a program in the same project.  These would alias because we share the project and solution configuration names (just because it makes sense to)
						if ((existingProjectTarget.TargetRules.Type == TargetType.Game &&
							 targetRulesObject.Type == TargetType.Program) ||
							(existingProjectTarget.TargetRules.Type == TargetType.Program &&
							 targetRulesObject.Type == TargetType.Game))
						{
							throw new BuildException(
								"Not expecting project {0} to already have a Game/Program target ({1}) associated with it while trying to add: {2}",
								projectFilePath, existingProjectTarget.TargetRules.ToString(),
								targetRulesObject.ToString());
						}
					}

					ProjectTarget projectTarget = new(
						targetFilePath: targetFilePath,
						projectFilePath: projectFilePath,
						unrealProjectFilePath: checkProjectFile,
						targetRules: targetRulesObject,
						supportedPlatforms: [.. targetRulesObject.GetSupportedPlatforms()
							.Where(x => UEBuildPlatform.TryGetBuildPlatform(x, out _))],
						createRulesDelegate: (platform, configuration) =>
							rulesAssembly.CreateTargetRules(targetName, platform, configuration, null, checkProjectFile,
								null, logger, false, TargetRulesValidationOptions.ValidateTargetAndSDK, UnrealIntermediateEnvironment.Default, targetRulesObject.GenerationContext),
						createRulesDelegateWithArch: (platform, configuration, arch) =>
							rulesAssembly.CreateTargetRules(targetName, platform, configuration, new(arch), checkProjectFile,
								null, logger, false, TargetRulesValidationOptions.ValidateTargetAndSDK, UnrealIntermediateEnvironment.Default, targetRulesObject.GenerationContext)
					);

					projectFile.ProjectTargets.Add(projectTarget);

					// Make sure the *.Target.cs file is in the project.
					projectFile.AddFileToProject(targetFilePath, baseFolder);

					// Add all matching *_<platform>.Target.cs to the same folder
					if (allSubTargetFilesPerTarget.TryGetValue(targetName, out List<FileReference>? value))
					{
						projectFile.AddFilesToProject(value, baseFolder);
					}

					logger.LogDebug("Generating target {Target} for {Project}", targetRulesObject.Type.ToString(),
						projectFilePath);
				}
			}
		}

		private void SetupSupportedPlatformsAndConfigurations(ILogger logger)
		{
			SetupSupportedPlatformsAndConfigurations(true, logger, out _);
		}

		public override Task<bool> GenerateProjectFilesAsync(PlatformProjectGeneratorCollection platformProjectGenerators, string[] arguments, ILogger logger)
		{
			ConfigureProjectFileGeneration(arguments);

			if (GeneratingGameProjectFiles)
			{
				PrimaryProjectDirectory = OnlyGameProject!.Directory;
				PrimaryProjectName = OnlyGameProject.GetFileNameWithoutExtension();

				if (!DirectoryReference.Exists(DirectoryReference.Combine(PrimaryProjectDirectory, "Source")))
				{
					if (!DirectoryReference.Exists(DirectoryReference.Combine(PrimaryProjectDirectory, "Intermediate",
						"Source")))
					{
						if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
						{
							PrimaryProjectDirectory = Unreal.EngineDirectory;
							GameProjectName = "UnrealGame";
						}

						if (!DirectoryReference.Exists(DirectoryReference.Combine(PrimaryProjectDirectory, "Source")))
						{
							throw new BuildException("Directory '{0}' is missing 'Source' folder.", PrimaryProjectDirectory);
						}
					}
				}

				IntermediateProjectFilesDirectory =
					DirectoryReference.Combine(PrimaryProjectDirectory, "Intermediate", "ProjectFiles");
			}

			SetupSupportedPlatformsAndConfigurations(logger);

			// Read after SupportedPlatforms is set up, so the list narrows only the per-project files and not target discovery or root.json.
			ReadProjectPlatforms(arguments, logger);

			logger.LogDebug("Detected supported platforms: {Platforms}", SupportedPlatforms);

			List<FileReference> allGameProjects = FindGameProjects(logger);

			GatherProjects(platformProjectGenerators, allGameProjects, logger);

			WritePrimaryProjectFile(UBTProject, platformProjectGenerators, logger);
			if (!_onlyPrimaryProjectFile)
			{
				WriteProjectFiles(platformProjectGenerators, logger);
			}

			// Generate all necessary .props files for C# projects
			PrimaryProjectFolder programsFolder = RootFolder.AddSubFolder("Programs");
			AddRulesModules(Rules.RulesFileType.AutomationModule, "Automation", AutomationProjectFiles, allGameProjects, RootFolder, programsFolder);
			AddRulesModules(Rules.RulesFileType.UbtPlugin, "UnrealBuildTool.Plugins", UbtPluginProjectFiles, allGameProjects, RootFolder, programsFolder);

			logger.LogDebug("Project generation complete ({NumGenerated} generated, {NumImported} imported)", GeneratedProjectFiles.Count,
				OtherProjectFiles.Count);

			return Task.FromResult(true);
		}

		private void GatherProjects(PlatformProjectGeneratorCollection platformProjectGenerators,
			List<FileReference> allGameProjects, ILogger logger)
		{
			List<ProjectFile>? modProjects = [];

			// Setup buildable projects for all targets
			AddProjectsForAllTargets(platformProjectGenerators, allGameProjects, logger,
				out ProjectFile? engineProject, out List<ProjectFile>? gameProjects, out _);

			AddProjectsForMods(gameProjects, modProjects);
			AddAllGameProjects(gameProjects);

			// If we're still missing an engine project because we don't have any targets for it, make one up.
			if (engineProject == null)
			{
				FileReference projectFilePath = FileReference.Combine(IntermediateProjectFilesPath,
					EngineProjectFileNameBase + ProjectFileExtension);

				engineProject = FindOrAddProject(projectFilePath, Unreal.EngineDirectory);

				engineProject.IsForeignProject = false;
				engineProject.IsGeneratedProject = true;
				engineProject.IsStubProject = true;
			}
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? projectFile,
			PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			try
			{
				HashSet<UnrealTargetPlatform> validPlatforms;
				List<VisualStudioPrimarySolutionProjectParams> vcxSolutionProjectParamList;
				VCProjectFileGenerator.CollectSolutionConfigurations(SupportedConfigurations,
					SupportedPlatforms, AllProjectFiles, MakeProjectPerTarget, out validPlatforms, out vcxSolutionProjectParamList);
				FileReference outputFile = GetRiderProjectLocation("root.json");
				DirectoryReference.CreateDirectory(outputFile.Directory);
				using (JsonWriter writer = new(outputFile))
				{
					writer.WriteObjectStart();
					writer.WriteArrayStart("ConfigurationsAndPlatforms");
					foreach (VisualStudioPrimarySolutionProjectParams projectParams in vcxSolutionProjectParamList)
					{
						writer.WriteObjectStart();
						writer.WriteValue("Configuration", projectParams.ProjectConfiguration.ToString());
						writer.WriteValue("Platform", projectParams.ProjectPlatform.ToString());
						writer.WriteValue("Target", projectParams.ProjectTargetType.ToString());
						writer.WriteObjectEnd();
					}

					writer.WriteArrayEnd();
					writer.WriteObjectEnd();
				}
			}
			catch (Exception ex)
			{
				logger.LogWarning("Exception while writing Rider root project file: {Ex}", ex.ToString());
			}

			return true;
		}
	}
}
