// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		/// The file hash cache of the intermediate project files directory while the project files are written, or null
		/// </summary>
		private FileHashCache? _fileHashCache;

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

		/// <inheritdoc/>
		protected override ProjectTargetCatalogPolicy TargetCatalogPolicy => ProjectTargetCatalogPolicy.Rider;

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

				ProjectTargetPipeline pipeline = new(_arguments);
				int requestCount = 0;
				int finishedRequestCount = 0;
				List<ProjectTargetRequest<FileReference>> requests = [];
				foreach (RiderProjectFile curProject in projectsToGenerate.OfType<RiderProjectFile>())
				{
					requests.AddRange(curProject.CreateRequests(filteredPlatforms, [.. configurationsToGenerate], platformProjectGenerators, _minimize, () => progress.Write(Interlocked.Increment(ref finishedRequestCount), requestCount), logger));
				}
				requestCount = requests.Count;

				IReadOnlyList<ProjectTargetResult<FileReference>> results = pipeline.Run(requests, new NullActionGraphBuilder(logger, _fileHashCache), null, logger);
				RiderProjectFile.LogFailures(results, logger);
				progress.Write(requestCount, requestCount);
			}

			return true;
		}

		/// <inheritdoc/>
		protected override FileReference GetProjectLocation(string baseName)
		{
			if (OnlyGameProject != null && FileReference.Exists(OnlyGameProject))
			{
				return FileReference.Combine(OnlyGameProject.Directory, "Intermediate", "ProjectFiles", ".Rider", baseName);
			}
			else
			{
				return FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", ".Rider", baseName);
			}
		}

		private void SetupSupportedPlatformsAndConfigurations(ILogger logger)
		{
			SetupSupportedPlatformsAndConfigurations(true, logger, out _);
		}

		public override async Task<bool> GenerateProjectFilesAsync(PlatformProjectGeneratorCollection platformProjectGenerators, string[] arguments, ILogger logger)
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

			GatherProjects(platformProjectGenerators, allGameProjects, arguments, logger);

			WritePrimaryProjectFile(UBTProject, platformProjectGenerators, logger);
			if (!_onlyPrimaryProjectFile)
			{
				_fileHashCache = AcquireFileHashCache(IntermediateProjectFilesDirectory, logger);
				try
				{
					WriteProjectFiles(platformProjectGenerators, logger);
				}
				finally
				{
					await ReleaseFileHashCacheAsync(IntermediateProjectFilesDirectory, logger);
					_fileHashCache = null;
				}
			}

			// Generate all necessary .props files for C# projects
			PrimaryProjectFolder programsFolder = RootFolder.AddSubFolder("Programs");
			AddRulesModules(Rules.RulesFileType.AutomationModule, "Automation", AutomationProjectFiles, allGameProjects, RootFolder, programsFolder);
			AddRulesModules(Rules.RulesFileType.UbtPlugin, "UnrealBuildTool.Plugins", UbtPluginProjectFiles, allGameProjects, RootFolder, programsFolder);

			logger.LogDebug("Project generation complete ({NumGenerated} generated, {NumImported} imported)", GeneratedProjectFiles.Count,
				OtherProjectFiles.Count);

			return true;
		}

		private void GatherProjects(PlatformProjectGeneratorCollection platformProjectGenerators,
			List<FileReference> allGameProjects, string[] arguments, ILogger logger)
		{
			List<ProjectFile>? modProjects = [];

			// Find all of the target files.  This will filter out any modules or targets that don't
			// belong to platforms we're generating project files for.
			List<FileReference> allTargetFiles = DiscoverTargets(allGameProjects, logger, OnlyGameProject, SupportedPlatforms, includeEngineSource: IncludeEngineSource, includeTempTargets: IncludeTempTargets);

			// Sort the targets by name. When we have multiple targets of a given type for a project, we'll use the order to determine which goes in the primary project file (so that client names with a suffix will go into their own project).
			allTargetFiles = [.. allTargetFiles.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)];

			// Setup buildable projects for all targets
			List<ProjectFile> engineProjects = [];
			List<ProjectFile> gameProjects = [];
			AddProjectsForAllTargets(platformProjectGenerators, allGameProjects, allTargetFiles, arguments, engineProjects, gameProjects, projectFileToUProjectFile: [], programProjects: [], rulesAssemblies: [], logger);

			AddProjectsForMods(gameProjects, modProjects);
			AddAllGameProjects(gameProjects);

			// If we're still missing an engine project because we don't have any targets for it, make one up.
			if (engineProjects.Count == 0)
			{
				FileReference projectFilePath = FileReference.Combine(IntermediateProjectFilesPath,
					EngineProjectFileNameBase + ProjectFileExtension);

				ProjectFile engineProject = FindOrAddProject(projectFilePath, Unreal.EngineDirectory);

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
				FileReference outputFile = GetProjectLocation("root.json");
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
