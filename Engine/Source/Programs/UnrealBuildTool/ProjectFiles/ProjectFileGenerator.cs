// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Collections.Frozen;
using System.Diagnostics;
using System.Text;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	struct AdditionalPluginData
	{
		public AdditionalPluginData(List<FileReference> inPluginFiles)
		{
			PluginFiles = inPluginFiles;
			ReferencingProjects = [];
			ModuleToSourceFiles = [];
		}

		public List<FileReference> PluginFiles;
		public List<FileReference> ReferencingProjects;
		public Dictionary<FileReference, List<FileReference>> ModuleToSourceFiles;
	}

	/// <summary>
	/// Represents a folder within the primary project (e.g. Visual Studio solution)
	/// </summary>
	class PrimaryProjectFolder
	{
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="initOwnerProjectFileGenerator">Project file generator that owns this object</param>
		/// <param name="initFolderName">Name for this folder</param>
		public PrimaryProjectFolder(ProjectFileGenerator initOwnerProjectFileGenerator, string initFolderName)
		{
			_ownerProjectFileGenerator = initOwnerProjectFileGenerator;
			FolderName = initFolderName;
		}

		/// <summary>
		/// Deep clone a primary project folder.
		/// </summary>
		/// <param name="other">The folder to clone.</param>
		/// <remarks>
		/// Not all project files are necessarily immutable, so check your use-case carefully.
		/// </remarks>
		public PrimaryProjectFolder(PrimaryProjectFolder other)
		{
			_ownerProjectFileGenerator = other._ownerProjectFileGenerator;
			FolderName = other.FolderName;
			SubFolders.AddRange(other.SubFolders.Select(x => new PrimaryProjectFolder(x)));
			ChildProjects.AddRange(other.ChildProjects);
			Files.AddRange(other.Files);
		}

		/// <summary>
		/// Deep clones this folder, keeping only the projects that match a predicate. Sub-folders left without projects or files are dropped.
		/// </summary>
		/// <param name="includeProject">Returns true for projects to keep</param>
		/// <returns>The filtered clone</returns>
		public PrimaryProjectFolder CloneWhere(Func<ProjectFile, bool> includeProject)
		{
			PrimaryProjectFolder clone = new(_ownerProjectFileGenerator, FolderName);
			foreach (PrimaryProjectFolder subFolder in SubFolders)
			{
				PrimaryProjectFolder subFolderClone = subFolder.CloneWhere(includeProject);
				if (subFolderClone.SubFolders.Count > 0 || subFolderClone.ChildProjects.Count > 0 || subFolderClone.Files.Count > 0)
				{
					clone.SubFolders.Add(subFolderClone);
				}
			}
			clone.ChildProjects.AddRange(ChildProjects.Where(includeProject));
			clone.Files.AddRange(Files);
			return clone;
		}

		/// Name of this folder
		public string FolderName
		{
			get;
			private set;
		}

		/// <summary>
		/// Adds a new sub-folder to this folder
		/// </summary>
		/// <param name="subFolderName">Name of the new folder</param>
		/// <returns>The newly-added folder</returns>
		public PrimaryProjectFolder AddSubFolder(string subFolderName)
		{
			PrimaryProjectFolder? resultFolder = null;

			List<string> folderNames = [.. subFolderName.Split([Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar], 2, StringSplitOptions.RemoveEmptyEntries)];
			string firstFolderName = folderNames[0];

			bool alreadyExists = false;
			foreach (PrimaryProjectFolder existingFolder in SubFolders)
			{
				if (existingFolder.FolderName.Equals(firstFolderName, StringComparison.OrdinalIgnoreCase))
				{
					// Already exists!
					resultFolder = existingFolder;
					alreadyExists = true;
					break;
				}
			}

			if (!alreadyExists)
			{
				resultFolder = new PrimaryProjectFolder(_ownerProjectFileGenerator, firstFolderName);
				SubFolders.Add(resultFolder);
			}

			if (folderNames.Count > 1)
			{
				resultFolder = resultFolder!.AddSubFolder(folderNames[1]);
			}

			return resultFolder!;
		}

		/// <summary>
		/// Recursively searches for the specified project and returns the folder that it lives in, or null if not found
		/// </summary>
		/// <param name="project">The project file to look for</param>
		/// <returns>The found folder that the project is in, or null</returns>
		public PrimaryProjectFolder? FindFolderForProject(ProjectFile project)
		{
			foreach (PrimaryProjectFolder curFolder in SubFolders)
			{
				PrimaryProjectFolder? foundFolder = curFolder.FindFolderForProject(project);
				if (foundFolder != null)
				{
					return foundFolder;
				}
			}

			foreach (ProjectFile childProject in ChildProjects)
			{
				if (childProject == project)
				{
					return this;
				}
			}

			return null;
		}

		public IEnumerable<ProjectFile> EnumerateAllDescendantProjects()
		{
#pragma warning disable CA2002 // Class is internal, safe to suppress
			lock (this)
#pragma warning restore CA2002
			{
				foreach (ProjectFile project in ChildProjects)
				{
					yield return project;
				}

				foreach (PrimaryProjectFolder folder in SubFolders)
				{
					foreach (ProjectFile project in folder.EnumerateAllDescendantProjects())
					{
						yield return project;
					}
				}
			}
		}

		/// Owner project generator
		readonly ProjectFileGenerator _ownerProjectFileGenerator;

		/// Sub-folders
		public readonly List<PrimaryProjectFolder> SubFolders = [];

		/// Child projects
		public readonly List<ProjectFile> ChildProjects = [];

		/// Files in this folder.  These are files that aren't part of any project, but display in the IDE under the project folder
		/// and can be browsed/opened by the user easily in the user interface
		public readonly List<string> Files = [];
	}

	/// <summary>
	/// The type of project files to generate
	/// </summary>
	enum ProjectFileFormat
	{
		Make,
		CMake,
		QMake,
		KDevelop,
		CodeLite,
		VisualStudio,
		VisualStudio2022,
		VisualStudio2026,
		VisualStudioWorkspace,
		XCode,
		Eddie,
		VisualStudioCode,
		CLion,
		Rider,
		AndroidStudio,
		VProject,
		CodePeak
	}

	/// <summary>
	/// Static class containing 
	/// </summary>
	static class ProjectFileGeneratorSettings
	{
		/// <summary>
		/// Default list of project file formats to generate.
		/// </summary>
		[XmlConfigFile(Category = "ProjectFileGenerator", Name = "Format")]
		public static string? Format = null;

		/// <summary>
		/// Parses a list of project file formats from a string
		/// </summary>
		/// <param name="formats"></param>
		/// <param name="logger"></param>
		/// <returns>Sequence of project file formats</returns>
		public static IEnumerable<ProjectFileFormat> ParseFormatList(string formats, ILogger logger)
		{
			foreach (string formatName in formats.Split('+').Select(x => x.Trim()))
			{
				ProjectFileFormat format;
				if (Enum.TryParse(formatName, true, out format))
				{
					yield return format;
				}
				else
				{
					logger.LogError("Invalid project file format '{FormatName}'", formatName);
				}
			}
		}
	}

	/// <summary>
	/// Request of a project file generator for one target of the IntelliSense pass
	/// </summary>
	/// <param name="ProjectFile">The project file whose modules the request receives</param>
	/// <param name="Key">The target to create</param>
	/// <param name="Read">Receives the model and the module environments of the request while the target is alive</param>
	internal sealed record IntelliSenseCombinationRequest(ProjectFile ProjectFile, TargetKey Key, Action<TargetModel, IReadOnlyList<TargetModuleEnvironment>> Read);

	/// <summary>
	/// Base class for all project file generators
	/// </summary>
	abstract class ProjectFileGenerator
	{
		/// <summary>
		/// Global static that enables generation of project files.  Doesn't actually compile anything.
		/// This is enabled only via UnrealBuildTool command-line.
		/// </summary>
		public static bool GenerateProjectFiles = false;

		/// <summary>
		/// Current ProjectFileGenerator that is in the middle of generating project files. Set just before GenerateProjectFiles() is called.
		/// The value is local to the async flow, so generators that run at the same time each see themselves.
		/// </summary>
		public static ProjectFileGenerator? Current
		{
			get => s_current.Value;
			set => s_current.Value = value;
		}

		/// <summary>
		/// Generator of the current flow
		/// </summary>
		static readonly AsyncLocal<ProjectFileGenerator?> s_current = new();

		/// <summary>
		/// True if we're generating lightweight project files for a single game only, excluding most engine code, documentation, etc.
		/// </summary>
		public bool GeneratingGameProjectFiles = false;

		/// <summary>
		/// True if we're generating temporary solution/workspace that we want to put under Intermediate/ProjectFiles along with the projects to not dirty up the root dir
		/// </summary>
		public bool GeneratingTemporaryProjects = false;

		/// <summary>
		/// True will override any extra settings files like .vcxproj.user
		/// </summary>
		bool _forceUpdateAllFiles = false;

		/// <summary>
		/// True will override any extra settings files like .vcxproj.user. Read from <see cref="Current"/>.
		/// </summary>
		public static bool ForceUpdateAllFiles => Current?._forceUpdateAllFiles ?? false;

		/// <summary>
		/// Optional list of platforms to generate projects for
		/// </summary>
		protected readonly List<UnrealTargetPlatform> ProjectPlatforms = [];

		/// <summary>
		/// Whether to append the list of platform names after the solution
		/// </summary>
		public bool AppendPlatformSuffix;

		/// <summary>
		/// Whether the primary project name and the intermediate project files folder end in the platforms given with -Platforms
		/// </summary>
		protected bool IsPlatformSuffixApplied => ProjectPlatforms.Count > 0 && AppendPlatformSuffix;

		/// <summary>
		/// When bGeneratingGameProjectFiles=true, this is the game name we're generating projects for
		/// </summary>
		protected string? GameProjectName = null;

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by XML configuration.
		/// <summary>
		/// Whether we should include configurations for "Test" and "Shipping" in generated projects. Pass "-NoShippingConfigs" to disable this.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeTestAndShippingConfigs")]
		protected bool IncludeTestAndShippingConfigurations = true;

		/// <summary>
		/// Whether we should include configurations for "Debug" and "DebugGame" in generated projects. Pass "-NoDebugConfigs" to disable this.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeDebugConfigs")]
		bool _includeDebugConfigs = true;

		/// <summary>
		/// Whether we should include configurations for "Development" in generated projects. Pass "-NoDevelopmentConfigs" to disable this.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeDevelopmentConfigs")]
		bool _includeDevelopmentConfigs = true;

		/// <summary>
		/// True if intellisense data should be generated (takes a while longer).
		/// </summary>
		[XmlConfigFile(Name = "bGenerateIntelliSenseData")]
		bool _generateIntelliSenseData = true;

		/// <summary>
		/// True if visual studio project should be generated in linux mode.
		/// </summary>
		[XmlConfigFile(Name = "bVisualStudioLinux")]
		bool _visualStudioLinux = false;

		/// <summary>
		/// True if we should include documentation in the generated projects.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeDocumentation")]
		protected bool IncludeDocumentation = false;

		/// <summary>
		/// True if all documentation languages should be included in generated projects, otherwise only INT files will be included.
		/// </summary>
		[XmlConfigFile(Name = "bAllDocumentationLanguages")]
		bool _allDocumentationLanguages = false;

		/// <summary>
		/// True if build targets should pass the -useprecompiled argument.
		/// </summary>
		[XmlConfigFile(Name = "bUsePrecompiled")]
		public bool UsePrecompiled = false;

		/// <summary>
		/// True if we should include engine source in the generated solution.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeEngineSource")]
		protected bool IncludeEngineSource = true;

		/// <summary>
		/// True if shader source files should be included in generated projects.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeShaderSource")]
		protected bool IncludeShaderSource = true;

		/// <summary>
		/// True if build system files should be included.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeBuildSystemFiles")]
		bool _includeBuildSystemFiles = true;

		/// <summary>
		/// True if we should include config (.ini) files in the generated project.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeConfigFiles")]
		protected bool IncludeConfigFiles = true;

		/// <summary>
		/// True if we should include localization files in the generated project.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeLocalizationFiles")]
		bool _includeLocalizationFiles = false;

		/// <summary>
		/// True if we should include template files in the generated project.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeTemplateFiles")]
		protected bool IncludeTemplateFiles = true;

		/// <summary>
		/// True if we should include program projects in the generated solution.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeEnginePrograms")]
		protected bool IncludeEnginePrograms = true;

		/// <summary>
		/// Whether to include C++ targets
		/// </summary>
		[XmlConfigFile]
		protected bool IncludeCppSource = true;

		/// <summary>
		/// True if we should include csharp program projects in the generated solution. Pass "-DotNet" to enable this.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeDotNetPrograms")]
		protected bool IncludeDotNetPrograms = true;

		/// <summary>
		/// True if the primary solution should only contain C++ projects, with all C# projects written to a separate DotNet_ solution. Pass "-SplitDotNetSolution" to enable this.
		/// Currently only implemented for Visual Studio.
		/// </summary>
		[XmlConfigFile(Name = "bSplitDotNetSolution")]
		protected bool SplitDotNetSolution = false;

		/// <summary>
		/// Whether to include temporary targets generated by UAT to support content only projects with non-default settings.
		/// </summary>
		[XmlConfigFile(Name = "bIncludeTempTargets")]
		protected bool IncludeTempTargets = false;

		/// <summary>
		/// True if we should reflect "Source" sub-directories on disk in the primary project as project directories.
		/// This (arguably) adds some visual clutter to the primary project but it is truer to the on-disk file organization.
		/// </summary>
		[XmlConfigFile(Name = "bKeepSourceSubDirectories")]
		bool _keepSourceSubDirectories = true;

		/// <summary>
		/// Names of platforms to include in the generated project files
		/// </summary>
		[XmlConfigFile(Name = "Platforms")]
		string[]? _platformNames = null;

		/// <summary>
		/// Names of configurations to include in the generated project files.
		/// See UnrealTargetConfiguration for valid entries
		/// </summary>
		[XmlConfigFile(Name = "Configurations")]
		string[]? _configurationNames = null;
#pragma warning restore IDE0044

		/// <summary>
		/// Whether configurations for "Test" and "Shipping" are included in generated projects. Read from <see cref="Current"/>.
		/// </summary>
		public static bool IncludeTestAndShippingConfigs => Current?.IncludeTestAndShippingConfigurations ?? true;

		/// <summary>
		/// Whether configurations for "Debug" and "DebugGame" are included in generated projects. Read from <see cref="Current"/>.
		/// </summary>
		public static bool IncludeDebugConfigs => Current?._includeDebugConfigs ?? true;

		/// <summary>
		/// Whether configurations for "Development" are included in generated projects. Read from <see cref="Current"/>.
		/// </summary>
		public static bool IncludeDevelopmentConfigs => Current?._includeDevelopmentConfigs ?? true;

		/// <summary>
		/// True if visual studio project should be generated in linux mode. Read from <see cref="Current"/>.
		/// </summary>
		public static bool VisualStudioLinux => Current?._visualStudioLinux ?? false;

		/// <summary>
		/// If set, strip out other found Target.cs files
		/// </summary>
		public string? SingleTargetName = null;

		/// <summary>
		/// If true, this generator wants to have a project for each target type (UnrealGame, UnrealEditor, etc) and has only the straight configs (Debug, Development)
		/// </summary>
		protected virtual bool MakeProjectPerTarget => false;

		/// <summary>
		/// If true, this generator will add modules to multiple suitable projects (i.e. QAGame.Build.cs will be added to both QAGame and QAGameEditor), only makes sense when MakeProjectPerTarget is true
		/// </summary>
		protected virtual bool AllowMultiModuleReference => false;

		/// <summary>
		/// If true, the project generator will allow conetnt-only projects for games with no targets, when generating for a single game target with -game
		/// </summary>
		protected virtual bool AllowContentOnlyProjects => false;

		/// <summary>
		/// The choices of this generator for the catalog of targets that <see cref="AddProjectsForAllTargets"/> builds its projects from
		/// </summary>
		protected virtual ProjectTargetCatalogPolicy TargetCatalogPolicy => ProjectTargetCatalogPolicy.Default;

		/// <summary>
		/// Whether this generator creates temporary targets for hybrid content-only projects, which clears process-wide caches
		/// </summary>
		internal bool CreatesTempTargets => AllowContentOnlyProjects;

		/// <summary>
		/// Directory where the primary project file will be saved to
		/// </summary>
		protected DirectoryReference PrimaryProjectDirectory = Unreal.RootDirectory; // We'll save the primary project to our "root" folder

		/// <summary>
		/// Relative path to the directory where the primary project file will be saved to. Read from <see cref="Current"/>.
		/// </summary>
		public static DirectoryReference PrimaryProjectPath => Current?.PrimaryProjectDirectory ?? Unreal.RootDirectory;

		/// <summary>
		/// Name of the UE engine project that contains all of the engine code, config files and other files
		/// </summary>
		public const string EngineRulesAssemblyName = "UE";

		/// <summary>
		/// Name of the UE engine project that contains all of the engine code, config files and other files
		/// </summary>
		public string EngineProjectFileNameBase => MakeProjectPerTarget ? "UnrealGame" : EngineRulesAssemblyName;

		/// <summary>
		/// Name of the UE engine project that contains all of the engine code, config files and other files
		/// </summary>
		public string EngineEditorProjectFileNameBase => MakeProjectPerTarget ? "UnrealEditor" : EngineRulesAssemblyName;

		/// <summary>
		/// Default directory to store generated project files
		/// </summary>
		static readonly DirectoryReference s_defaultIntermediateProjectFilesPath = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles");

		/// <summary>
		/// When ProjectsAreIntermediate is true, this is the directory to store generated project files
		/// @todo projectfiles: Ideally, projects for game modules/targets would be created in the game's Intermediate folder!
		/// </summary>
		protected DirectoryReference IntermediateProjectFilesDirectory = s_defaultIntermediateProjectFilesPath;

		/// <summary>
		/// When ProjectsAreIntermediate is true, this is the directory to store generated project files. Read from <see cref="Current"/>.
		/// </summary>
		public static DirectoryReference IntermediateProjectFilesPath => Current?.IntermediateProjectFilesDirectory ?? s_defaultIntermediateProjectFilesPath;

		/// <summary>
		/// Whether this generator writes PrimaryProjectName.txt and PrimaryProjectPath.txt, which tell the editor where the primary project file is
		/// </summary>
		public bool WritePrimaryProjectLocation { get; set; } = true;

		/// <summary>
		/// Whether GenerateProjectFilesAsync of this generator runs the steps of the base class that -CleanProjects and the primary project location files depend on
		/// </summary>
		internal virtual bool RunsSharedGenerationSteps => true;

		/// <summary>
		/// Whether <see cref="ConfigurePrimaryProject"/> has run
		/// </summary>
		bool _primaryProjectConfigured = false;

		/// <summary>
		/// Whether to include all platforms, as chosen by ConfigureProjectFileGeneration
		/// </summary>
		bool _includeAllPlatforms = true;

		/// <summary>
		/// File hash caches in use by generators, keyed by the directory they are mounted on, with the number of generators using each
		/// </summary>
		static readonly Dictionary<DirectoryReference, (FileHashCache Cache, int Users)> s_fileHashCaches = [];

		/// <summary>
		/// Global static new line string used by ProjectFileGenerator to generate project files.
		/// </summary>
		public static readonly string NewLine = Environment.NewLine;

		/// <summary>
		/// If true, we'll parse subdirectories of third-party projects to locate source and header files to include in the
		/// generated projects.  This can make the generated projects quite a bit bigger, but makes it easier to open files
		/// directly from the IDE.
		/// </summary>
		[XmlConfigFile(Name = "bGatherThirdPartySource")]
		bool _gatherThirdPartySource = false;

		/// <summary>
		/// Name of the primary project file -- for example, the base file name for the Visual Studio solution file, or the Xcode project file on Mac.
		/// </summary>
		[XmlConfigFile]
		protected string PrimaryProjectName = "UE";

		/// <summary>
		/// If true, sets the primary project name according to the name of the folder it is in.
		/// </summary>
		[XmlConfigFile(Name = "bPrimaryProjectNameFromFolder")]
		protected bool PrimaryProjectNameFromFolder = false;

		/// <summary>
		/// If true, append the drive letter to the primary project name.
		/// </summary>
		[XmlConfigFile(Name = "bPrimaryProjectNameAppendDriveLetter")]
		protected bool PrimaryProjectNameAppendDriveLetter = false;

		/// <summary>
		/// Maps all module files that were included in generated project files, to actual project file objects.
		/// </summary>
		protected Dictionary<FileReference, ProjectFile> ModuleToEditorProjectFileMap = [];

		/// <summary>
		/// Maps all module files that were included in generated project files, to actual project file objects.
		/// </summary>
		protected Dictionary<FileReference, ProjectFile> ModuleToNonEditorProjectFileMap = [];

		protected CSharpProjectCache CSharpProjCache;

		/// <summary>
		/// If generating project files for a single project, the path to its .uproject file.
		/// </summary>
		public readonly FileReference? OnlyGameProject;

		readonly ProjectDescriptor? _onlyGameProjectDescriptor;

		private FileHashCache? _fileHashCache;

		/// <summary>
		/// The file hash cache of the project discovery and writing in progress, or null outside it. Targets that share an intermediate folder write the same files, and writing through this cache keeps them from colliding.
		/// </summary>
		protected FileHashCache? GenerationFileHashCache => _fileHashCache;

		/// <summary>
		/// File extension for project files we'll be generating (e.g. ".vcxproj")
		/// </summary>
		public abstract string ProjectFileExtension
		{
			get;
		}

		/// <summary>
		/// True if we should include IntelliSense data in the generated project files when possible
		/// </summary>
		public virtual bool ShouldGenerateIntelliSenseData()
		{
			return _generateIntelliSenseData;
		}

		/// <summary>
		/// True if this project generator requires a compile environment for Intellisense data.
		/// </summary>
		public virtual bool ShouldGenerateIntelliSenseCompileEnvironments()
		{
			return ShouldGenerateIntelliSenseData();
		}

		/// <summary>
		/// Platforms we should generate IntelliSense data for, default is only build host platform.
		/// </summary>
		protected virtual List<UnrealTargetPlatform> GetIntelliSensePlatforms()
		{
			return [BuildHostPlatform.Current.Platform];
		}

		/// <summary>
		/// Allows each project generator to indicate whether target rules should be used to explicitly enable or disable plugins.
		/// Default is false - since usually not needed for project generation unless project files indicate whether referenced plugins should be built or not.
		/// </summary>
		public virtual bool ShouldTargetRulesTogglePlugins()
		{
			return GenerateProjectFiles;
		}

		/// <summary>
		/// Context of the targets and target rules this generator creates
		/// </summary>
		internal ProjectGenerationContext GenerationContext => new(true, ShouldTargetRulesTogglePlugins());

		/// <summary>
		/// Whether this generator can run at the same time as the other requested generators, because it neither writes nor deletes the files they write
		/// </summary>
		public virtual bool CanRunConcurrently => false;

		/// <summary>
		/// Default constructor.
		/// </summary>
		/// <param name="inOnlyGameProject">The project file passed in on the command line</param>
		/// <param name="inCSharpProjCache">A cache for C# projects to prevent needing to parse projects multiple times</param>
		public ProjectFileGenerator(FileReference? inOnlyGameProject, CSharpProjectCache inCSharpProjCache)
		{
			OnlyGameProject = inOnlyGameProject;
			XmlConfig.ApplyTo(this);

			RootFolder = new PrimaryProjectFolder(this, "<Root>");
			_onlyGameProjectDescriptor = OnlyGameProject != null && FileReference.Exists(OnlyGameProject) ? ProjectDescriptor.FromFile(OnlyGameProject) : null;
			CSharpProjCache = inCSharpProjCache;
		}

		/// <summary>
		/// Adds all rules project files to the solution.
		/// </summary>
		protected void AddRulesModules(Rules.RulesFileType rulesFileType, string programSubDirectory, List<ProjectFile> addedProjectFiles,
			List<FileReference> unrealProjectFiles, PrimaryProjectFolder rootFolder, PrimaryProjectFolder programsFolder)
		{
			List<DirectoryReference> gameFolders = [];
			List<DirectoryReference> buildFolders = [];
			foreach (FileReference unrealProjectFile in unrealProjectFiles)
			{
				gameFolders.Add(unrealProjectFile.Directory);
				DirectoryReference gameBuildFolder = DirectoryReference.Combine(unrealProjectFile.Directory, "Build");
				if (DirectoryReference.Exists(gameBuildFolder))
				{
					buildFolders.Add(gameBuildFolder);
				}
			}

			PrimaryProjectFolder folder = programsFolder;
			if (!String.IsNullOrWhiteSpace(programSubDirectory))
			{
				lock (programsFolder)
				{
					folder = programsFolder.AddSubFolder(programSubDirectory);
				}
			}
			DirectoryReference samplesDirectory = DirectoryReference.Combine(Unreal.RootDirectory, "Samples");

			// Find all the modules .csproj files to add
			List<FileReference> moduleFiles = Rules.FindAllRulesSourceFiles(rulesFileType, gameFolders, foreignPlugins: null, additionalSearchPaths: buildFolders);

			Dictionary<FileReference, VCSharpProjectFile> projectFiles = [];
			Parallel.ForEach(moduleFiles, (projectFile) =>
			{
				if (FileReference.Exists(projectFile))
				{
					using TelemetrySpan _ = UbtTracer.StartActiveSpan(projectFile.GetFileName());
					VCSharpProjectFile project = CSharpProjCache[projectFile];
					lock (projectFiles)
					{
						projectFiles.Add(projectFile, project);
					}
				}
			});

			foreach (FileReference projectFile in moduleFiles)
			{
				if (projectFiles.TryGetValue(projectFile, out VCSharpProjectFile? project))
				{

					project.ShouldBuildForAllSolutionTargets = false;//true;
					AddExistingProjectFile(project, forceDevelopmentConfiguration: true);
					addedProjectFiles.Add(project);

					// Always create a props file for UBT plugins.  Makes packaging a plugin easier if
					// it happens to be in the engine
					bool createPropsFile = rulesFileType == Rules.RulesFileType.UbtPlugin;

					if (!projectFile.IsUnderDirectory(Unreal.EngineDirectory))
					{
						createPropsFile = true;

						if (projectFile.IsUnderDirectory(samplesDirectory))
						{
							lock (rootFolder)
							{
								rootFolder.AddSubFolder("Samples").AddSubFolder(projectFile.GetFileNameWithoutAnyExtensions()).ChildProjects.Add(project);
							}
						}
						else
						{
							// @todo: adding to a group that is the name of the game's automation - if the name is not the name of the game,
							// we'd have to search up looking for the .uproject. not sure if this happens
							lock (rootFolder)
							{
								rootFolder.AddSubFolder("Games").AddSubFolder(projectFile.GetFileNameWithoutAnyExtensions()).ChildProjects.Add(project);
							}
						}
					}
					else
					{
						lock (folder)
						{
							folder.ChildProjects.Add(project);
						}
					}

					if (createPropsFile)
					{
						FileReference propsFile = new(projectFile.FullName + ".props");
						CreateProjectPropsFile(propsFile);
					}
				}
			}
		}

		/// <summary>
		/// Adds all the DotNet folder to the solution.
		/// </summary>
		private Task AddSharedDotNetModulesAsync(List<DirectoryReference> allEngineDirectories, PrimaryProjectFolder programsFolder)
		{
			List<Task> projectTasks = [];
			foreach (DirectoryReference engineDir in allEngineDirectories)
			{
				DirectoryInfo dotNetDir = new(DirectoryReference.Combine(engineDir, "Shared").FullName);
				if (dotNetDir.Exists)
				{
					List<FileInfo> projectFiles = [];
					foreach (DirectoryInfo projectDir in dotNetDir.EnumerateDirectories())
					{
						projectFiles.AddRange(projectDir.EnumerateFiles("*.csproj"));
					}
					if (projectFiles.Count > 0)
					{
						PrimaryProjectFolder folder;
						lock (programsFolder)
						{
							folder = programsFolder.AddSubFolder("Shared");
						}
						foreach (FileInfo projectFile in projectFiles)
						{
							// Don't add Shared Test projects unless all engine programs are included
							if (!IncludeEnginePrograms && projectFile.Name.EndsWith(".Tests.csproj", StringComparison.OrdinalIgnoreCase))
							{
								continue;
							}

							projectTasks.Add(Task.Run(() =>
							{
								VCSharpProjectFile project = CSharpProjCache[new FileReference(projectFile)];
								project.ShouldBuildForAllSolutionTargets = false;
								AddExistingProjectFile(project, forceDevelopmentConfiguration: true);
								lock (folder)
								{
									folder.ChildProjects.Add(project);
								}
							}));
						}
					}
				}
			}

			return Task.WhenAll(projectTasks);
		}

		/// <summary>
		/// Creates a .props file next to each project which specifies the path to the engine directory
		/// </summary>
		/// <param name="propsFile">The properties file path</param>
		static void CreateProjectPropsFile(FileReference propsFile)
		{
			using StringWriter writer = new();
			writer.WriteLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");
			writer.WriteLine("<Project ToolsVersion=\"Current\" xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">");
			writer.WriteLine("\t<PropertyGroup>");
			writer.WriteLine("\t\t<EngineDir Condition=\"'$(EngineDir)' == ''\">{0}</EngineDir>", Unreal.EngineDirectory);
			writer.WriteLine("\t</PropertyGroup>");
			writer.WriteLine("</Project>");
			FileReference.WriteAllTextIfDifferent(propsFile, writer.ToString());
		}

		/// <summary>
		/// Finds all csproj within Engine/Source/Programs, and add them if their .uprogram file exists.
		/// </summary>
		private Task DiscoverCSharpProgramProjectsAsync(
			List<DirectoryReference> allEngineDirectories,
			List<FileReference> allGameProjects,
			PrimaryProjectFolder programsFolder,
			ILogger logger)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("DiscoverCSharpPrograms");

			List<FileReference> foundProjects = [];
			List<DirectoryReference> projectDirs = [];
			using ParallelQueue queue = new();
			if (IncludeEnginePrograms)
			{
				DirectoryReference engineExtras = DirectoryReference.Combine(Unreal.EngineDirectory, "Extras");
				projectDirs.Add(engineExtras);
				DiscoverCSharpProgramProjectsRecursivelyInternal(engineExtras, foundProjects, queue);

				projectDirs = [.. projectDirs.Union(allEngineDirectories)];
				foreach (DirectoryReference engineDir in allEngineDirectories)
				{
					DiscoverCSharpProgramProjectsRecursivelyInternal(engineDir, foundProjects, queue);
				}
			}

			foreach (FileReference gameProjectFile in allGameProjects)
			{
				DirectoryReference gameRootFolder = gameProjectFile.Directory;
				List<DirectoryReference> allGameDirectories = Unreal.GetExtensionDirs(gameRootFolder, "Source/Programs");
				projectDirs = [.. projectDirs.Union(allGameDirectories)];
				foreach (DirectoryReference gameDir in allGameDirectories)
				{
					DiscoverCSharpProgramProjectsRecursivelyInternal(gameDir, foundProjects, queue);
				}
			}
			queue.Drain();

			List<Task> projectParseTasks = [];

			string[] unsupportedPlatformNames = [.. Utils.MakeListOfUnsupportedPlatforms(SupportedPlatforms, includeUnbuildablePlatforms: true, logger)];
			foreach (FileReference foundProject in foundProjects)
			{
				foreach (DirectoryReference projectDir in projectDirs)
				{
					if (foundProject.IsUnderDirectory(projectDir))
					{
						if (!foundProject.ContainsAnyNames(unsupportedPlatformNames, projectDir))
						{
							projectParseTasks.Add(Task.Run(() =>
							{
								using TelemetrySpan _ = UbtTracer.StartActiveSpan(foundProject.GetFileName());
								VCSharpProjectFile project = CSharpProjCache[foundProject];

								project.ShouldBuildForAllSolutionTargets = true;
								project.ShouldBuildByDefaultForSolutionTargets = true;

								AddExistingProjectFile(project, forceDevelopmentConfiguration: false);

								PrimaryProjectFolder projectFolderToAddTo = programsFolder;
								if (foundProject.Directory != null && foundProject.Directory.ParentDirectory != null)
								{
									string projectRelativePath = foundProject.Directory.ParentDirectory.MakeRelativeTo(projectDir);
									if (projectRelativePath != ".")
									{
										string[] directories = projectRelativePath.Split(Path.DirectorySeparatorChar);
										foreach (string intermediateDir in directories)
										{
											// To be clear, we are intentionally locking on the original value.
											PrimaryProjectFolder projectFolderToLock = projectFolderToAddTo;
											lock (projectFolderToLock)
											{
												projectFolderToAddTo = projectFolderToLock.AddSubFolder(intermediateDir);
											}
										}
									}
								}

								lock (projectFolderToAddTo)
								{
									projectFolderToAddTo.ChildProjects.Add(project);
								}
							}));
						}
						else
						{
							logger.LogDebug("Skipping C# project \"{FoundProject}\" due to unsupported platform", foundProject);
						}
						break;
					}
				}
			}

			return Task.WhenAll(projectParseTasks);
		}

		private VCSharpProjectFile CreateRulesAssemblyProject(Dictionary<RulesAssembly, DirectoryReference> rulesAssemblies, RulesAssembly rulesAssembly, DirectoryReference pathBase, ILogger logger)
		{
			string projectFilename = rulesAssembly.GetSimpleAssemblyName() + ".csproj";
			using TelemetrySpan _ = UbtTracer.StartActiveSpan(projectFilename);
			DirectoryReference projectFilesDirectory = DirectoryReference.Combine(pathBase, "Intermediate/Build/BuildRulesProjects", rulesAssembly.GetSimpleAssemblyName()!);
			DirectoryReference.CreateDirectory(projectFilesDirectory);
			FileReference moduleFilesProjectLocation = FileReference.Combine(projectFilesDirectory, projectFilename);

			SortedSet<FileReference> referencedProjects =
			[
				FileReference.Combine(Unreal.EngineDirectory, "Source", "Programs", "Shared", "EpicGames.Build", "EpicGames.Build.csproj"),
				FileReference.Combine(Unreal.EngineDirectory, "Source", "Programs", "UnrealBuildTool", "UnrealBuildTool.csproj")
			];

			string targetFramework =
#if NET10_0_OR_GREATER
				"net10.0";
#elif NET8_0_OR_GREATER
				"net8.0";
#endif

			RulesAssembly? currentParent = rulesAssembly.Parent;
			while (currentParent != null)
			{
				if (rulesAssemblies.TryGetValue(currentParent, out DirectoryReference? parentPathBase))
				{
					string? assemblyName = currentParent.GetSimpleAssemblyName();
					if (assemblyName != null)
					{
						DirectoryReference projectFilesParentDirectory = DirectoryReference.Combine(parentPathBase, "Intermediate", "Build", "BuildRulesProjects", assemblyName);
						referencedProjects.Add(FileReference.Combine(projectFilesParentDirectory, currentParent.GetSimpleAssemblyName() + ".csproj"));
					}
				}
				currentParent = currentParent.Parent;
			}

			{
				using FileStream stream = FileReference.Open(moduleFilesProjectLocation, FileMode.Create, FileAccess.Write, FileShare.Read);
				using StreamWriter writer = new(stream, Encoding.UTF8);

				writer.WriteLine("<!-- This file was generated by UnrealBuildTool.ProjectFileGenerator.CreateRulesAssemblyProject() -->");
				writer.WriteLine("<Project Sdk=\"Microsoft.NET.Sdk\">");

				writer.WriteLine("  <Import Project=\"" +
					MSBuildEscaping.EscapeLiteralAttribute(FileReference.Combine(Unreal.EngineDirectory, "Source", "Programs", "Shared", "UnrealEngine.csproj.props").MakeRelativeTo(projectFilesDirectory)) +
					"\" />");

				writer.WriteLine("  <PropertyGroup>");
				writer.WriteLine($"    <TargetFramework>{targetFramework}</TargetFramework>");
				writer.WriteLine($"    <DefineConstants>$(DefineConstants);{MSBuildEscaping.EscapeText(String.Join(';', rulesAssembly.PreprocessorDefines!.Select(MSBuildEscaping.EscapeLiteral)))}</DefineConstants>");
				writer.WriteLine($"    <NoWarn>$(NoWarn);CS1587;CS1591</NoWarn>");
				writer.WriteLine("  </PropertyGroup>");

				writer.WriteLine("  <ItemGroup>");
				foreach (FileReference reference in referencedProjects)
				{
					// <Private>false</Private> suppress copying of dependencies into output directory
					writer.WriteLine($"    <ProjectReference Include=\"{MSBuildEscaping.EscapeLiteralAttribute(reference.MakeRelativeTo(projectFilesDirectory))}\"><Private>false</Private></ProjectReference>");
				}
				writer.WriteLine("  </ItemGroup>");

				writer.WriteLine("  <ItemGroup>");
				foreach (FileReference moduleFile in rulesAssembly.AssemblySourceFiles!.OrderBy(x => x.FullName))
				{
					string csprojRelativePath = moduleFile.MakeRelativeTo(projectFilesDirectory);
					string projectFolder = moduleFile.MakeRelativeTo(pathBase);
					writer.WriteLine($"  <Compile Include=\"{MSBuildEscaping.EscapeLiteralAttribute(csprojRelativePath)}\"><Link>{MSBuildEscaping.EscapeLiteralText(projectFolder)}</Link></Compile>");
				}
				writer.WriteLine("  </ItemGroup>");

				writer.WriteLine("</Project>");
			}

			VCSharpProjectFile moduleFilesProject = CSharpProjCache[moduleFilesProjectLocation];
			return moduleFilesProject;
		}

		private static void DiscoverCSharpProgramProjectsRecursivelyInternal(DirectoryReference searchFolder, List<FileReference> foundProjects, ParallelQueue queue)
		{
			// Scan all the files in this directory
			bool searchSubFolders = true;
			foreach (FileReference file in DirectoryLookupCache.EnumerateFiles(searchFolder))
			{
				if (file.GetFileName() == ".ubtignore") // Folder should be ignored, nothing to see here
				{
					searchSubFolders = false;
				}

				// If we find a csproj or sln, we should not recurse this directory.
				bool isCsProj = file.HasExtension(".csproj");
				bool isSln = file.HasExtension(".sln");
				searchSubFolders &= !(isCsProj || isSln);
				// If we found an sln, ignore completely.
				if (isSln)
				{
					break;
				}
				// For csproj files, add them to the sln if the .uprogram file also exists.
				if (isCsProj && FileReference.Exists(file.ChangeExtension(".uprogram")))
				{
					lock (foundProjects)
					{
						foundProjects.Add(file);
					}
				}
			}

			// If we didn't find anything to stop the search, search all the subdirectories too
			if (searchSubFolders)
			{
				foreach (DirectoryReference subDirectory in DirectoryLookupCache.EnumerateDirectories(searchFolder))
				{
					queue.Enqueue(() => DiscoverCSharpProgramProjectsRecursivelyInternal(subDirectory, foundProjects, queue));
				}
			}
		}

		/// <summary>
		/// Finds the game projects that we're generating project files for
		/// </summary>
		/// <param name="logger"></param>
		/// <returns>List of project files</returns>
		public List<FileReference> FindGameProjects(ILogger logger)
		{
			List<FileReference> projectFiles = [];
			if (OnlyGameProject != null)
			{
				projectFiles.Add(OnlyGameProject);
			}
			else
			{
				projectFiles.AddRange(NativeProjectsBase.EnumerateProjectFiles(logger));
			}
			return projectFiles;
		}

		/// <summary>
		/// Generate a mapping for source file directories when using VFS for debugger configuration 
		/// </summary>
		/// <param name="inTargetRules">Target the debugging settings are being generated for</param>
		/// <param name="uprojectFile">Path to uproject file for the target we're generating debugger config for</param>
		/// <returns>A mapping where keys are VFS paths and values are disk paths</returns>
		public static Dictionary<DirectoryReference, DirectoryReference> GenerateSourceMap(TargetRules inTargetRules, FileReference? uprojectFile)
		{
			return GenerateSourceMap(inTargetRules, uprojectFile, inTargetRules.Platform, null);
		}

		/// <summary>
		/// Generate a mapping for source file directories when using VFS for debugger configuration
		/// </summary>
		/// <param name="inTargetRules">Target the debugging settings are being generated for</param>
		/// <param name="uprojectFile">Path to uproject file for the target we're generating debugger config for</param>
		/// <param name="platform">Platform of the debugged binaries</param>
		/// <param name="architectures">Architectures of the debugged binaries, or null for the active architectures of the platform</param>
		/// <returns>A mapping where keys are VFS paths and values are disk paths</returns>
		public static Dictionary<DirectoryReference, DirectoryReference> GenerateSourceMap(TargetRules inTargetRules, FileReference? uprojectFile, UnrealTargetPlatform platform, UnrealArchitectures? architectures)
		{
			Dictionary<DirectoryReference, DirectoryReference> sourceFileMap = [];
			if (Unreal.OriginalCompilationRootDirectory != Unreal.RootDirectory)
			{
				sourceFileMap.Add(Unreal.OriginalCompilationRootDirectory, Unreal.RootDirectory);
			}
			if (inTargetRules.bUseVFS)
			{
				foreach ((uint id, DirectoryReference vfs, DirectoryReference local) entry in CreateDebuggerRootPaths(inTargetRules, uprojectFile, platform, architectures))
				{
					sourceFileMap.Add(entry.vfs, entry.local);
				}
			}
			return sourceFileMap;
		}

		/// <summary>
		/// Creates the root paths that the VFS compiles of a target use, for the debugger source maps
		/// </summary>
		/// <param name="targetRules">Target the debugging settings are being generated for</param>
		/// <param name="uprojectFile">Path to uproject file of the target, or null for none</param>
		/// <param name="platform">Platform of the debugged binaries</param>
		/// <param name="architectures">Architectures of the debugged binaries, or null for the active architectures of the platform</param>
		/// <returns>The root paths, in the order that they match paths</returns>
		internal static CppRootPaths CreateDebuggerRootPaths(TargetRules targetRules, FileReference? uprojectFile, UnrealTargetPlatform platform, UnrealArchitectures? architectures)
		{
			CppRootPaths rootPaths = new() { UseVfs = true };
			architectures ??= UnrealArchitectureConfig.ForPlatform(platform).ActiveArchitectures(targetRules.ProjectFile, targetRules.Name);
			// Debuggers load the binaries of a normal build, not those of the intermediate environment that project generation uses
			UEToolChain.SetRootFolders(new ReadOnlyTargetRules(targetRules), platform, architectures, UnrealIntermediateEnvironment.Default, uprojectFile?.Directory, [rootPaths], rootPaths);
			return rootPaths;
		}

		/// <summary>
		/// Gets the user's preferred IDE from their editor settings
		/// </summary>
		/// <param name="projectFile">Project file being built</param>
		/// <param name="format">Preferred format for the project being built</param>
		/// <returns>True if a preferred IDE was set, false otherwise</returns>
		public static bool GetPreferredSourceCodeAccessor(FileReference? projectFile, out ProjectFileFormat format)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.EditorSettings, DirectoryReference.FromFile(projectFile), BuildHostPlatform.Current.Platform);

			string preferredAccessor;
			if (ini.GetString("/Script/SourceCodeAccess.SourceCodeAccessSettings", "PreferredAccessor", out preferredAccessor))
			{
				if (preferredAccessor.Equals("clionsourcecodeaccessor", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.CLion;
					return true;
				}
				else if (preferredAccessor.Equals("codelitesourcecodeaccessor", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.CodeLite;
					return true;
				}
				else if (preferredAccessor.Equals("xcodesourcecodeaccessor", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.XCode;
					return true;
				}
				else if (preferredAccessor.Equals("visualstudiocode", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.VisualStudioCode;
					return true;
				}
				else if (preferredAccessor.Equals("kdevelopsourcecodeaccessor", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.KDevelop;
					return true;
				}
				else if (preferredAccessor.Equals("visualstudiosourcecodeaccessor", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.VisualStudio;
					return true;
				}
				else if (preferredAccessor.Equals("visualstudio2022", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.VisualStudio2022;
					return true;
				}
				else if (preferredAccessor.Equals("visualstudio2026", StringComparison.OrdinalIgnoreCase))
				{
					format = ProjectFileFormat.VisualStudio2026;
					return true;
				}
			}

			format = ProjectFileFormat.VisualStudio;
			return false;
		}

		/// <summary>
		/// Generates a Visual Studio solution file and Visual C++ project files for all known engine and game targets.
		/// Does not actually build anything.
		/// </summary>
		/// <param name="platformProjectGenerators">The registered platform project generators</param>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="logger">Logger for output</param>
		public virtual async Task<bool> GenerateProjectFilesAsync(PlatformProjectGeneratorCollection platformProjectGenerators, string[] arguments, ILogger logger)
		{
			bool success = true;

			if (!_primaryProjectConfigured)
			{
				ConfigurePrimaryProject(arguments, logger);
				if (arguments.Any(x => x.Equals("-CleanProjects", StringComparison.OrdinalIgnoreCase)))
				{
					CleanPrimaryProject(logger);
					ResetCachedFileInfoAfterClean();
				}
			}

			if (GeneratingGameProjectFiles || Unreal.IsEngineInstalled())
			{
				logger.LogInformation("Discovering modules, targets and source code for project...");
			}

			_fileHashCache = AcquireFileHashCache(IntermediateProjectFilesDirectory, logger);
			try
			{
				await DiscoverAndWriteProjectFilesAsync(platformProjectGenerators, arguments, _includeAllPlatforms, _fileHashCache, logger);
			}
			finally
			{
				// A generator that shares the cache saves it only when every user has released it
				await ReleaseFileHashCacheAsync(IntermediateProjectFilesDirectory, logger);
				_fileHashCache = null;
			}
			return success;
		}

		/// <summary>
		/// Configures the generator from the command line, and works out the name and folder of the primary project and the folder of the project files.
		/// GenerateProjectFilesAsync runs it unless it already ran, so that -CleanProjects can clean every generator before any of them writes.
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="logger">Logger for output</param>
		internal void ConfigurePrimaryProject(string[] arguments, ILogger logger)
		{
			// Parse project generator options
			bool includeAllPlatforms = true;
			ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);
			_includeAllPlatforms = includeAllPlatforms;

			if (GeneratingGameProjectFiles || Unreal.IsEngineInstalled())
			{
				PrimaryProjectDirectory = OnlyGameProject!.Directory;

				// Set the project file name
				PrimaryProjectName = OnlyGameProject.GetFileNameWithoutExtension();

				if (!AllowContentOnlyProjects && !DirectoryReference.Exists(DirectoryReference.Combine(PrimaryProjectDirectory, "Source")))
				{
					if (!DirectoryReference.Exists(DirectoryReference.Combine(PrimaryProjectDirectory, "Intermediate", "Source")))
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
				IntermediateProjectFilesDirectory = DirectoryReference.Combine(PrimaryProjectDirectory, "Intermediate", "ProjectFiles");

				// Modify the primary project name from the root folder name
				if (PrimaryProjectNameFromFolder)
				{
					PrimaryProjectName = $"{PrimaryProjectName}_{Unreal.RootDirectory.GetDirectoryName()}";
				}
			}
			else
			{
				// Set the primary project name from the folder name
				if (Environment.GetEnvironmentVariable("UE_NAME_PROJECT_AFTER_FOLDER") == "1")
				{
					string folderName = Path.GetFileName(PrimaryProjectDirectory.ToString());
					if (folderName.Length == 0 && OperatingSystem.IsWindows())
					{
						// The root of a drive has no folder name, the label of its volume stands in for it
						folderName = new DriveInfo(PrimaryProjectDirectory.FullName).VolumeLabel;
					}
					PrimaryProjectName += "_" + folderName;
				}
				else if (PrimaryProjectNameFromFolder)
				{
					string newPrimaryProjectName = PrimaryProjectDirectory.GetDirectoryName();
					if (!String.IsNullOrEmpty(newPrimaryProjectName))
					{
						PrimaryProjectName = newPrimaryProjectName;
					}
				}
			}

			if (PrimaryProjectNameAppendDriveLetter)
			{
				string primaryProjectPathString = PrimaryProjectDirectory.ToString();

				if (primaryProjectPathString.Length > 2 && primaryProjectPathString.Substring(1, 1) == ":")
				{
					string newPrimaryProjectDrive = primaryProjectPathString.Substring(0, 1);
					if (!String.IsNullOrEmpty(newPrimaryProjectDrive))
					{
						PrimaryProjectName += "-" + newPrimaryProjectDrive;
					}
				}
			}

			// if making a temp primary project, put it in with the rest of the project files
			if (GeneratingTemporaryProjects)
			{
				PrimaryProjectDirectory = IntermediateProjectFilesDirectory;
			}

			// Modify the name if specific platforms were given
			if (IsPlatformSuffixApplied)
			{
				// Sort the platforms names so we get consistent names
				List<string> sortedPlatformNames = [];
				foreach (UnrealTargetPlatform specificPlatform in ProjectPlatforms)
				{
					sortedPlatformNames.Add(specificPlatform.ToString());
				}
				sortedPlatformNames.Sort();

				PrimaryProjectName += "_";
				foreach (string sortedPlatform in sortedPlatformNames)
				{
					PrimaryProjectName += sortedPlatform;
					IntermediateProjectFilesDirectory = new DirectoryReference(IntermediateProjectFilesDirectory.FullName + sortedPlatform);
				}
			}

			_primaryProjectConfigured = true;
		}

		/// <summary>
		/// Deletes the project files of the primary project, for -CleanProjects. Runs after <see cref="ConfigurePrimaryProject"/>.
		/// </summary>
		/// <param name="logger">Logger for output</param>
		internal void CleanPrimaryProject(ILogger logger)
		{
			using TelemetrySpan cleanTimer = UbtTracer.StartActiveSpan("CleanProjectFiles");
			CleanProjectFiles(PrimaryProjectDirectory, PrimaryProjectName, IntermediateProjectFilesDirectory, logger);
		}

		/// <summary>
		/// Decides whether to write PrimaryProjectName.txt and PrimaryProjectPath.txt. A run with -Platforms writes them only when one is missing.
		/// </summary>
		/// <param name="isPlatformSuffixApplied">Whether the primary project name ends in the -Platforms platforms</param>
		/// <param name="primaryProjectNameLocation">Path of PrimaryProjectName.txt</param>
		/// <param name="primaryProjectPathLocation">Path of PrimaryProjectPath.txt</param>
		/// <returns>True if the files should be written</returns>
		internal static bool ShouldWritePrimaryProjectLocation(bool isPlatformSuffixApplied, FileReference primaryProjectNameLocation, FileReference primaryProjectPathLocation)
		{
			return !isPlatformSuffixApplied || !FileReference.Exists(primaryProjectNameLocation) || !FileReference.Exists(primaryProjectPathLocation);
		}

		/// <summary>
		/// Discovers the modules, targets and source code, and writes the project files, while the generator holds its file hash cache
		/// </summary>
		/// <param name="platformProjectGenerators">The registered platform project generators</param>
		/// <param name="arguments">Command-line arguments</param>
		/// <param name="includeAllPlatforms">Whether to include all platforms, as chosen by ConfigureProjectFileGeneration</param>
		/// <param name="fileHashCache">The file hash cache that the generator holds</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Task that completes when the project files are written</returns>
		private async Task DiscoverAndWriteProjectFilesAsync(PlatformProjectGeneratorCollection platformProjectGenerators, string[] arguments, bool includeAllPlatforms, FileHashCache fileHashCache, ILogger logger)
		{
			FileReference primaryProjectNameLocation = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", "PrimaryProjectName.txt");
			FileReference primaryProjectPathLocation = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", "PrimaryProjectPath.txt");
			if (WritePrimaryProjectLocation && ShouldWritePrimaryProjectLocation(IsPlatformSuffixApplied, primaryProjectNameLocation, primaryProjectPathLocation))
			{
				// Write out the name of the primary project file and its path, so the runtime knows to use it
				await fileHashCache.WriteFileIfChangedAsync(FileItem.GetItemByFileReference(primaryProjectNameLocation), PrimaryProjectName, logger, false);
				await fileHashCache.WriteFileIfChangedAsync(FileItem.GetItemByFileReference(primaryProjectPathLocation), DirectoryReference.Combine(PrimaryProjectDirectory, PrimaryProjectName).FullName.Replace("\\", "/", StringComparison.InvariantCultureIgnoreCase), logger, false);
			}

			// Figure out which platforms we should generate project files for.
			string supportedPlatformNames;
			SetupSupportedPlatformsAndConfigurations(includeAllPlatforms: includeAllPlatforms, logger: logger, supportedPlatformNames: out supportedPlatformNames);

			logger.LogDebug("Detected supported platforms: {Platforms}", supportedPlatformNames);

			// Build the list of games to generate projects for
			List<FileReference> allGameProjects = FindGameProjects(logger);

			// Run automation after setup but before we start adding C++ projects.
			if (!arguments.Any(arg => arg.Equals("-NOAUTOMATION", StringComparison.OrdinalIgnoreCase)))
			{
				GenerateAutomationProjectFiles(allGameProjects, platformProjectGenerators, logger);
			}

			// before we detect targets, if we allow hybrid content only projects, look for hybrid projects and create .Target.cs files as needed
			if (AllowContentOnlyProjects)
			{
				foreach (FileReference gameUProjectFile in allGameProjects)
				{
					NativeProjects.ConditionalMakeTempTargetForHybridProject(gameUProjectFile, logger);
				}

				// they are created in a temp location, which we need to scan
				IncludeTempTargets = true;
			}

			// Find all of the target files.  This will filter out any modules or targets that don't
			// belong to platforms we're generating project files for.
			List<FileReference> allTargetFiles = DiscoverTargets(allGameProjects, logger, OnlyGameProject, SupportedPlatforms, IncludeEngineSource, IncludeTempTargets);

			// if we only want one target, remove the others (keeping the UnrealGame targets, as some code expects it to exist0
			if (SingleTargetName != null)
			{
				allTargetFiles.RemoveAll(x => !x.GetFileNameWithoutAnyExtensions().Equals(SingleTargetName, StringComparison.OrdinalIgnoreCase) &&
					!x.GetFileNameWithoutAnyExtensions().Equals(EngineProjectFileNameBase, StringComparison.OrdinalIgnoreCase));

			}

			// Sort the targets by name. When we have multiple targets of a given type for a project, we'll use the order to determine which goes in the primary project file (so that client names with a suffix will go into their own project).
			allTargetFiles = [.. allTargetFiles.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)];

			// Remove any game projects that don't have a target (or are under a directory "Programs" since they don't have Targets under the .uproject)
			List<FileReference> codeBasedGameProjects = [.. allGameProjects];
			codeBasedGameProjects.RemoveAll(x =>
			{
				// anything with a target is valid
				bool hasTarget = allTargetFiles.Any(y => y.IsUnderDirectory(x.Directory));
				// anything under Programs directory, since they don't have Targets under the .uproject
				bool isUnderPrograms = x.ContainsName("Programs", 0);
				// so we allow projects with a target or are programs
				bool isValidProject = hasTarget || isUnderPrograms;
				return isValidProject == false;
			});

			Dictionary<FileReference, List<DirectoryReference>> additionalSearchPaths = [];

			foreach (FileReference gameProject in codeBasedGameProjects)
			{
				ProjectDescriptor project = ProjectDescriptor.FromFile(gameProject);
				if (project.AdditionalPluginDirectories.Count > 0)
				{
					additionalSearchPaths[gameProject] = project.AdditionalPluginDirectories;
				}
			}

			// Find all of the module files.  This will filter out any modules or targets that don't belong to platforms
			// we're generating project files for.
			List<FileReference> allModuleFiles = DiscoverModules(codeBasedGameProjects, [.. additionalSearchPaths.Values.SelectMany(x => x)]);

			List<ProjectFile> engineProjects = [];
			List<ProjectFile> gameProjects = [];
			List<ProjectFile> modProjects = [];
			Dictionary<FileReference, ProjectFile> programProjects = [];
			Dictionary<RulesAssembly, DirectoryReference> rulesAssemblies = [];
			Dictionary<ProjectFile, FileReference> projectFileToUProjectFile = [];
			if (IncludeCppSource)
			{
				// Setup buildable projects for all targets
				logger.LogInformation("Adding projects for all targets...");
				using (UbtTracer.StartActiveSpan("Adding projects for all targets"))
				{
					AddProjectsForAllTargets(platformProjectGenerators, allGameProjects, allTargetFiles, arguments, engineProjects, gameProjects, projectFileToUProjectFile, programProjects, rulesAssemblies, logger);
				}

				Task gameTask = Task.Run(() =>
				{

					// Add projects for mods
					AddProjectsForMods(gameProjects, modProjects);

					// Add all game projects and game config files
					using (UbtTracer.StartActiveSpan("Adding projects for all game projects"))
					{
						AddAllGameProjects(gameProjects);
					}

					// Set the game to be the default project
					if (modProjects.Count > 0)
					{
						DefaultProject = modProjects.First();
					}
					else if (GeneratingGameProjectFiles && gameProjects.Count > 0)
					{
						DefaultProject = gameProjects.First();
					}
				});

				//Related Debug Project Files - Tuple here has the related Debug Project, SolutionFolder
				List<Tuple<ProjectFile, string>> debugProjectFiles = [];

				Task engineTask = Task.Run(() =>
				{
					// Place projects into root level solution folders
					if (IncludeEngineSource)
					{
						using TelemetrySpan engineTimer = UbtTracer.StartActiveSpan("Adding Engine Source");
						// If we're still missing an engine project because we don't have any targets for it, make one up.
						if (engineProjects.Count == 0)
						{
							FileReference projectFilePath = FileReference.Combine(IntermediateProjectFilesDirectory, EngineProjectFileNameBase + ProjectFileExtension);

							ProjectFile engineProject = FindOrAddProject(projectFilePath, Unreal.EngineDirectory);

							engineProject.IsForeignProject = false;
							engineProject.IsGeneratedProject = true;
							engineProject.IsStubProject = true;

							engineProjects.Add(engineProject);
						}

						if (engineProjects.Count > 0)
						{
							// put all engine projects into solution
							PrimaryProjectFolder engineFolder = RootFolder.AddSubFolder("Engine");
							foreach (ProjectFile project in engineProjects)
							{
								engineFolder.ChildProjects.Add(project);
							}

							// put all this stuff into one of the engine projects
							ProjectFile engineProject = engineProjects.First(x => x.ProjectFilePath.GetFileNameWithoutAnyExtensions() == EngineProjectFileNameBase);

							// Engine config files
							if (IncludeConfigFiles)
							{
								AddEngineConfigFiles(engineProject);
								if (IncludeEnginePrograms)
								{
									AddUnrealHeaderToolConfigFiles(engineProject);
									AddUBTConfigFilesToEngineProject(engineProject);
								}
							}

							// Engine Extras files
							AddEngineExtrasFiles(engineProject);

							// Platform Extension files
							AddEngineExtensionFiles(engineProject);

							// Engine localization files
							if (_includeLocalizationFiles)
							{
								AddEngineLocalizationFiles(engineProject);
							}

							// Engine template files
							if (IncludeTemplateFiles)
							{
								AddEngineTemplateFiles(engineProject);
							}

							if (IncludeShaderSource)
							{
								logger.LogDebug("Adding shader source code...");

								// Find shader source files and generate stub project
								AddEngineShaderSource(engineProject);
							}

							if (_includeBuildSystemFiles)
							{
								logger.LogDebug("Adding build system files...");

								AddEngineBuildFiles(engineProject);
							}

							if (IncludeDocumentation)
							{
								AddEngineDocumentation(engineProject, logger);
							}

							List<Tuple<ProjectFile, string>>? newProjectFiles = engineProject.WriteDebugProjectFiles(SupportedPlatforms, SupportedConfigurations, platformProjectGenerators, logger);

							if (newProjectFiles != null)
							{
								debugProjectFiles.AddRange(newProjectFiles);
							}
						}
					}
				});

				await gameTask;
				await engineTask;

				foreach (ProjectFile curModProject in modProjects)
				{
					RootFolder.AddSubFolder("Mods").ChildProjects.Add(curModProject);
				}

				DirectoryReference templatesDirectory = DirectoryReference.Combine(Unreal.RootDirectory, "Templates");
				DirectoryReference samplesDirectory = DirectoryReference.Combine(Unreal.RootDirectory, "Samples");

				foreach (ProjectFile curGameProject in gameProjects)
				{
					// Templates go under a different solution folder than games
					FileReference? unrealProjectFile = curGameProject.ProjectTargets.First().UnrealProjectFilePath;
					if (unrealProjectFile == null) // content only projects, if allowed
					{
						RootFolder.AddSubFolder(curGameProject.BaseDir.GetDirectoryName()).ChildProjects.Add(curGameProject);
					}
					else if (unrealProjectFile.IsUnderDirectory(templatesDirectory))
					{
						DirectoryReference templateGameDirectory = curGameProject.BaseDir;
						RootFolder.AddSubFolder("Templates").ChildProjects.Add(curGameProject);
					}
					else if (unrealProjectFile.IsUnderDirectory(samplesDirectory))
					{
						DirectoryReference sampleGameDirectory = curGameProject.BaseDir;
						RootFolder.AddSubFolder("Samples").AddSubFolder(unrealProjectFile.GetFileNameWithoutExtension()).ChildProjects.Add(curGameProject);
					}
					else
					{
						RootFolder.AddSubFolder("Games").AddSubFolder(unrealProjectFile.GetFileNameWithoutExtension()).ChildProjects.Add(curGameProject);
					}

					List<Tuple<ProjectFile, string>>? newProjectFiles = curGameProject.WriteDebugProjectFiles(SupportedPlatforms, SupportedConfigurations, platformProjectGenerators, logger);

					if (newProjectFiles != null)
					{
						debugProjectFiles.AddRange(newProjectFiles);
					}
				}

				//Related Debug Project Files - Tuple has the related Debug Project, SolutionFolder
				foreach (Tuple<ProjectFile, string> debugProjectFile in debugProjectFiles)
				{
					AddExistingProjectFile(debugProjectFile.Item1, forceDevelopmentConfiguration: false);

					//add it to the Android Debug Projects folder in the solution
					RootFolder.AddSubFolder(debugProjectFile.Item2).ChildProjects.Add(debugProjectFile.Item1);
				}

				foreach (KeyValuePair<FileReference, ProjectFile> curProgramProject in programProjects)
				{
					FileReference? unrealProjectFile = curProgramProject.Value.ProjectTargets.First().UnrealProjectFilePath;
					if (!IncludeEnginePrograms && unrealProjectFile != null && unrealProjectFile.IsUnderDirectory(Unreal.EngineDirectory) &&
						// allow a program passed in with -project= to be added, even if IncludeEnginePrograms is false
						!DoesProgramMatchOnlyGameProject(unrealProjectFile))
					{
						continue;
					}

					Project? target = curProgramProject.Value.ProjectTargets.FirstOrDefault(t => !String.IsNullOrEmpty(t.TargetRules!.SolutionDirectory));
					if (target != null)
					{
						RootFolder.AddSubFolder(target.TargetRules!.SolutionDirectory).ChildProjects.Add(curProgramProject.Value);
					}
					else
					{
						RootFolder.AddSubFolder("Programs").ChildProjects.Add(curProgramProject.Value);
					}
				}

				// Add all of the config files for generated program targets
				AddEngineProgramConfigFiles(programProjects);
			}

			// Setup "stub" projects for all modules
			using (UbtTracer.StartActiveSpan("Adding projects for all modules"))
			{
				AddProjectsForAllModules(allGameProjects, projectFileToUProjectFile, programProjects, modProjects, allModuleFiles, additionalSearchPaths, _gatherThirdPartySource, logger);
			}

			{
				AddDotnetProjects(allGameProjects, rulesAssemblies, logger);

				// Eliminate all redundant project folders.  E.g., folders which contain only one project and that project
				// has the same name as the folder itself.  To the user, projects "feel like" folders already in the IDE, so we
				// want to collapse them down where possible.
				EliminateRedundantPrimaryProjectSubFolders(RootFolder, "");

				// Figure out which targets we need about IntelliSense for.  We only need to worry about targets for projects
				// that we're actually generating in this session.
				List<(ProjectFile, ProjectTarget)> intelliSenseTargetFiles = [];
				List<(ProjectFile, ProjectTarget)> allProjectTargetFiles = [];
				{
					// Engine targets
					foreach (ProjectFile engineProject in engineProjects)
					{
						//ProjectTarget ProjectTarget = (ProjectTarget)EngineProject.ProjectTarget!;
						foreach (ProjectTarget engineTarget in engineProject.ProjectTargets.Cast<ProjectTarget>())
						{
							// Only bother with the editor target.  We want to make sure that definitions are setup to be as inclusive as possible
							// for good quality IntelliSense.  For example, we want WITH_EDITORONLY_DATA=1, so using the editor targets works well.
							if (MakeProjectPerTarget || engineTarget.TargetRules!.Type == TargetType.Editor) // @todo <-- try removing first term
							{
								intelliSenseTargetFiles.Add((engineProject, engineTarget));
							}
							allProjectTargetFiles.Add((engineProject, engineTarget));
						}
					}

					// Program targets
					foreach (ProjectFile programProject in programProjects.Values)
					{
						foreach (ProjectTarget projectTarget in programProject.ProjectTargets.Cast<ProjectTarget>())
						{
							if (projectTarget.TargetFilePath != null)
							{
								intelliSenseTargetFiles.Add((programProject, projectTarget));
							}
							allProjectTargetFiles.Add((programProject, projectTarget));
						}
					}

					// Game/template targets
					foreach (ProjectFile gameProject in gameProjects)
					{
						foreach (ProjectTarget projectTarget in gameProject.ProjectTargets.Cast<ProjectTarget>())
						{
							// Only bother with the editor target.  We want to make sure that definitions are setup to be as inclusive as possible
							// for good quality IntelliSense.  For example, we want WITH_EDITORONLY_DATA=1, so using the editor targets works well.
							if (MakeProjectPerTarget || projectTarget.TargetRules!.Type == TargetType.Editor)
							{
								intelliSenseTargetFiles.Add((gameProject, projectTarget));
							}
							allProjectTargetFiles.Add((gameProject, projectTarget));
						}
					}
				}

				// write out any additional debug information for the solution (such as UnrealVS configuration)
				WriteDebugSolutionFiles(platformProjectGenerators, IntermediateProjectFilesDirectory, logger);

				// add any native project information for all Targets we are generating
				AddAdditionalNativeTargetInformation(platformProjectGenerators, allProjectTargetFiles, logger);

				// Generate IntelliSense data if we need to.  This involves having UBT simulate the action compilation of
				// the targets so that we can extra the compiler defines, include paths, etc.
				GenerateIntelliSenseData(arguments, intelliSenseTargetFiles, logger);

				// Write the project files
				using (UbtTracer.StartActiveSpan("Writing project files"))
				{
					WriteProjectFiles(platformProjectGenerators, logger);
				}

				logger.LogDebug("Project generation complete ({GeneratedProjectFilesCount} generated, {OtherProjectFilesCount} imported)", GeneratedProjectFiles.Count, OtherProjectFiles.Count);
			}
		}

		protected virtual void GenerateAutomationProjectFiles(
			List<FileReference> allGameProjects,
			PlatformProjectGeneratorCollection platformProjectGenerators,
			ILogger logger)
		{
			// Currently only implemented for Visual Studio.
		}

		protected void AddAutomationProjects(List<FileReference> allGameProjects, ILogger logger)
		{
			using TelemetrySpan automationProjectTimer = UbtTracer.StartActiveSpan("Adding Automation Projects");

			List<Task> dotnetProjectTasks = [];

			dotnetProjectTasks.Add(Task.Run(() => AddAutomationToolProject(RootFolder)));

			PrimaryProjectFolder ubtPluginsFolder;
			lock (RootFolder)
			{
				ubtPluginsFolder = RootFolder.AddSubFolder("UBTPlugins");
			}

			// Include UBT plugins as part of any automation solution.
			dotnetProjectTasks.Add(Task.Run(() =>
				AddRulesModules(Rules.RulesFileType.UbtPlugin, "UnrealBuildTool.Plugins", UbtPluginProjectFiles, allGameProjects, RootFolder, ubtPluginsFolder)));

			dotnetProjectTasks.Add(Task.Run(() =>
				AddRulesModules(Rules.RulesFileType.AutomationModule, "", AutomationProjectFiles, allGameProjects, RootFolder, RootFolder)));
			Task.WaitAll([.. dotnetProjectTasks]);

			PrimaryProjectFolder dependenciesFolder;
			PrimaryProjectFolder testsFolder;
			lock (RootFolder)
			{
				dependenciesFolder = RootFolder.AddSubFolder("Dependencies");
				testsFolder = RootFolder.AddSubFolder("Tests");
			}

			bool runLoop = true;
			// Tests may introduce extra dependencies, dependencies may introduce extra tests, so run both in a loop.
			while (runLoop)
			{
				runLoop = false;

				dotnetProjectTasks = GetDotnetDependencies(RootFolder, dependenciesFolder, logger);
				Task.WaitAll([.. dotnetProjectTasks]);
				runLoop |= dotnetProjectTasks.Count > 0;

				dotnetProjectTasks = GetDotnetTests(RootFolder, testsFolder);
				Task.WaitAll([.. dotnetProjectTasks]);
				runLoop |= dotnetProjectTasks.Count > 0;
			}
		}

		/// <summary>
		/// Get a single level of dotnet dependency projects. Should be called recursively until it yields no more results.
		/// </summary>
		protected List<Task> GetDotnetDependencies(PrimaryProjectFolder folderToScan, PrimaryProjectFolder folderToAddTo, ILogger logger)
		{
			HashSet<FileReference> projectFileReferences = [];
			HashSet<FileReference> newProjects = [];
			List<Task> projectTasks = [];

			foreach (VCSharpProjectFile project in folderToScan.EnumerateAllDescendantProjects().OfType<VCSharpProjectFile>())
			{
				projectFileReferences.Add(project.ProjectFilePath);
			}

			foreach (VCSharpProjectFile project in folderToScan.EnumerateAllDescendantProjects().OfType<VCSharpProjectFile>())
			{
				IDotnetProjectInfo projectInfo = project.GetProjectInfo(UnrealTargetConfiguration.Debug);
				foreach (FileReference projectReference in projectInfo.ProjectReferences.Keys)
				{
					if (!projectFileReferences.Contains(projectReference) && !newProjects.Contains(projectReference))
					{
						newProjects.Add(projectReference);

						if (!FileReference.Exists(projectReference))
						{
							logger.LogWarning(
								"Project file '{Dependency}' is depended on by '{Depender}' but does not exist on disk, skipping.",
								projectReference,
								project.ProjectFilePath);
							continue;
						}

						projectTasks.Add(Task.Run(() =>
						{
							using TelemetrySpan _ = UbtTracer.StartActiveSpan(projectReference.GetFileName());
							VCSharpProjectFile project = CSharpProjCache[projectReference];
							project.ShouldBuildForAllSolutionTargets = false;
							AddExistingProjectFile(project);
							lock (folderToAddTo)
							{
								folderToAddTo.ChildProjects.Add(project);
							}
						}));
					}
				}
			}

			return projectTasks;
		}

		protected List<Task> GetDotnetTests(PrimaryProjectFolder folderToScan, PrimaryProjectFolder folderToAddTo)
		{
			HashSet<FileReference> projectFileReferences = [];
			List<Task> projectTasks = [];

			foreach (VCSharpProjectFile project in folderToScan.EnumerateAllDescendantProjects().OfType<VCSharpProjectFile>())
			{
				projectFileReferences.Add(project.ProjectFilePath);
			}

			foreach (VCSharpProjectFile project in folderToScan.EnumerateAllDescendantProjects().OfType<VCSharpProjectFile>())
			{
				FileReference projectReference = project.ProjectFilePath;
				string projectName = projectReference.GetFileNameWithoutExtension();
				string testProjectName = $"{projectName}.Tests";

				// Project `Engine\Source\Programs\Foo\Foo.csproj` should have test project `Engine\Source\Programs\Foo.Tests\Foo.Tests.csproj`
				DirectoryReference? parentDirectory = projectReference.Directory.ParentDirectory;
				if (parentDirectory is null)
				{
					continue;
				}
				FileReference maybeTestProject = FileReference.Combine(parentDirectory, testProjectName, $"{testProjectName}.csproj");
				if (FileReference.Exists(maybeTestProject) && !projectFileReferences.Contains(maybeTestProject))
				{
					projectTasks.Add(Task.Run(() =>
					{
						using TelemetrySpan _ = UbtTracer.StartActiveSpan(maybeTestProject.GetFileName());
						VCSharpProjectFile project = CSharpProjCache[maybeTestProject];
						project.ShouldBuildForAllSolutionTargets = false;
						AddExistingProjectFile(project);
						lock (folderToAddTo)
						{
							folderToAddTo.ChildProjects.Add(project);
						}
					}));
				}
			}

			return projectTasks;
		}

		private void AddDotnetProjects(List<FileReference> allGameProjects, Dictionary<RulesAssembly, DirectoryReference> rulesAssemblies, ILogger logger)
		{
			PrimaryProjectFolder programsFolder = RootFolder.AddSubFolder("Programs");
			ConcurrentBag<Task> dotnetProjectTasks = [];

			if (IncludeDotNetPrograms)
			{
				using TelemetrySpan dotNetTimer = UbtTracer.StartActiveSpan("Adding DotNet Programs");

				// gather engine directories across extension dirs
				string[] unsupportedPlatformNames = [.. Utils.MakeListOfUnsupportedPlatforms(SupportedPlatforms, includeUnbuildablePlatforms: true, logger)];
				List<DirectoryReference> allEngineDirectories =
					[.. Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source/Programs").Where(x =>
					{
						if (x.ContainsAnyNames(unsupportedPlatformNames, Unreal.EngineDirectory))
						{
							logger.LogDebug("Skipping any C# project files in \"{Directory}\" due to unsupported platform", x);
							return false;
						}
						return true;
					})];

				// Add UnrealBuildTool to the primary project
				dotnetProjectTasks.Add(Task.Run(() => AddUnrealBuildToolProject(programsFolder)));

				// Add AutomationTool to the primary project
				dotnetProjectTasks.Add(Task.Run(() => AddAutomationToolProject(programsFolder)));

				// Add automation.csproj files to the primary project
				dotnetProjectTasks.Add(Task.Run(() =>
					AddRulesModules(Rules.RulesFileType.AutomationModule, "Automation", AutomationProjectFiles, allGameProjects, RootFolder, programsFolder)));

				// Add ubtplugin.csproj files to the primary project
				dotnetProjectTasks.Add(Task.Run(() =>
					AddRulesModules(Rules.RulesFileType.UbtPlugin, "UnrealBuildTool.Plugins", UbtPluginProjectFiles, allGameProjects, RootFolder, programsFolder)));

				// Add shared projects
				dotnetProjectTasks.Add(Task.Run(() => AddSharedDotNetModulesAsync(allEngineDirectories, programsFolder)));

				if (IncludeEnginePrograms)
				{
					// Discover C# programs which should additionally be included in the solution.
					dotnetProjectTasks.Add(Task.Run(() => DiscoverCSharpProgramProjectsAsync(allEngineDirectories, allGameProjects, programsFolder, logger)));
				}

				PrimaryProjectFolder rulesFolder;
				lock (RootFolder)
				{
					rulesFolder = RootFolder.AddSubFolder("Rules");
				}

				// Without engine source no engine target records the engine rules assemblies. Record the missing parents of the recorded assemblies so that their projects keep referencing them, and write those projects outside the Rules folder. The dependency scan below adds them to Programs\Dependencies.
				HashSet<RulesAssembly> referenceOnlyRulesAssemblies = [];
				if (!IncludeEngineSource && !Unreal.IsEngineInstalled())
				{
					foreach (RulesAssembly rulesAssembly in rulesAssemblies.Keys)
					{
						for (RulesAssembly? parent = rulesAssembly.Parent; parent != null; parent = parent.Parent)
						{
							if (!rulesAssemblies.ContainsKey(parent))
							{
								referenceOnlyRulesAssemblies.Add(parent);
							}
						}
					}
					foreach (RulesAssembly rulesAssembly in referenceOnlyRulesAssemblies)
					{
						rulesAssemblies.Add(rulesAssembly, Unreal.EngineDirectory);
					}
				}

				foreach (KeyValuePair<RulesAssembly, DirectoryReference> rulesAssemblyEntry in rulesAssemblies)
				{
					if (rulesAssemblyEntry.Key.GetSimpleAssemblyName() != null)
					{
						dotnetProjectTasks.Add(Task.Run(() =>
						{
							VCSharpProjectFile rulesProject = CreateRulesAssemblyProject(rulesAssemblies, rulesAssemblyEntry.Key, rulesAssemblyEntry.Value, logger);
							if (referenceOnlyRulesAssemblies.Contains(rulesAssemblyEntry.Key))
							{
								return;
							}
							AddExistingProjectFile(rulesProject, forceDevelopmentConfiguration: false);
							lock (rulesFolder)
							{
								rulesFolder.ChildProjects.Add(rulesProject);
							}
						}));
					}
				}

				Task.WaitAll([.. dotnetProjectTasks]);

				// Visual Studio cannot restore a project that references a project outside the solution (NU1105)
				PrimaryProjectFolder dependenciesFolder;
				lock (programsFolder)
				{
					dependenciesFolder = programsFolder.AddSubFolder("Dependencies");
				}
				List<Task> dependencyTasks;
				do
				{
					dependencyTasks = GetDotnetDependencies(RootFolder, dependenciesFolder, logger);
					Task.WaitAll([.. dependencyTasks]);
				}
				while (dependencyTasks.Count > 0);
			}
		}

		public void GenerateQueryTargetsDataForEditor(string[] arguments, ILogger logger)
		{
			using TelemetrySpan generateTimer = UbtTracer.StartActiveSpan("Generating QueryTargets data for editor");
			logger.LogInformation("");
			logger.LogInformation("Generating QueryTargets data for editor...");

			// Build the list of games to generate projects for
			List<FileReference> allGameProjects = FindGameProjects(logger);

			ConcurrentBag<KeyValuePair<FileReference?, RulesAssembly>> projectFileToRules = [];
			using TelemetrySpan compileTimer = UbtTracer.StartActiveSpan("Compiling Rules Assemblies");
			using (ProgressWriter progress = new("Compiling Rules Assemblies", true, logger))
			{
				int tasksFinished = 0;

				// Engine targets
				projectFileToRules.Add(new(null, RulesCompiler.CreateEngineRulesAssembly(false, false, false, logger)));
				progress.Write(++tasksFinished, allGameProjects.Count + 1);

				// Project targets
				foreach (FileReference projectFile in allGameProjects)
				{
					RulesAssembly rulesAssembly = RulesCompiler.CreateProjectRulesAssembly(projectFile, false, false, false, logger);
					projectFileToRules.Add(new(projectFile, rulesAssembly));
					progress.Write(++tasksFinished, allGameProjects.Count + 1);
				}
			}
			compileTimer.End();

			// Generate all the target info files for the editor
			using TelemetrySpan writeTimer = UbtTracer.StartActiveSpan("Writing Query Target Info");
			using (ProgressWriter progress = new("Writing Query Target Info", true, logger))
			{
				int tasksFinished = 0;
				Parallel2.ForEach(projectFileToRules, item =>
				{
					using TelemetrySpan t = UbtTracer.StartActiveSpan(item.Key?.GetFileName() ?? "Unknown");
					QueryTargetsMode.WriteTargetInfo(item.Key, item.Value, QueryTargetsMode.GetDefaultOutputFile(item.Key), new CommandLineArguments(GetTargetArguments(arguments)), logger,
							/*bIncludeAllTargets*/ true, /*bIncludeParentAssembly*/ false, /*bIncludeProgramTargets*/ false);
					progress.Write(Interlocked.Increment(ref tasksFinished), projectFileToRules.Count);
				});
			}
		}

		/// <summary>
		/// Checks whether a program target belongs to the program project given with -project=
		/// </summary>
		/// <param name="targetFile">Target file of the program</param>
		/// <returns>True if the target is under the program project's directory or its additional root directories, or has the program project's name</returns>
		protected bool DoesProgramMatchOnlyGameProject(FileReference targetFile)
		{
			// this function is for programs, and when running with -project=
			if (OnlyGameProject == null || !OnlyGameProject.ContainsName("Programs", 0))
			{
				return false;
			}

			if (targetFile.IsUnderDirectory(OnlyGameProject.Directory))
			{
				return true;
			}
			if (_onlyGameProjectDescriptor != null && _onlyGameProjectDescriptor.AdditionalRootDirectories.Any(x => targetFile.IsUnderDirectory(x)))
			{
				return true;
			}

			// programs have the Target.cs name match the .uprojet name (for the rare program with a .uproject)
			string targetName = targetFile.GetFileNameWithoutAnyExtensions();
			string uprojectName = OnlyGameProject.GetFileNameWithoutAnyExtensions();
			return targetName.Equals(uprojectName, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Adds detected UBT configuration files (BuildConfiguration.xml) to engine project.
		/// </summary>
		/// <param name="engineProject">Engine project to add files to.</param>
		private static void AddUBTConfigFilesToEngineProject(ProjectFile engineProject)
		{
			// UHT in UBT has a configuration file that needs to be included.
			DirectoryReference ubtConfigDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Programs", "UnrealBuildTool", "Config");
			if (DirectoryReference.Exists(ubtConfigDirectory))
			{
				engineProject.AddFilesToProject(SourceFileSearch.FindFiles(ubtConfigDirectory), Unreal.EngineDirectory);
			}

			engineProject.AddAliasedFileToProject(new AliasedFile(
					XmlConfig.GetSchemaLocation(),
					XmlConfig.GetSchemaLocation().FullName,
					Path.Combine("Programs", "UnrealBuildTool")
				));

			foreach (XmlConfig.InputFile inputFile in XmlConfig.InputFiles)
			{
				engineProject.AddAliasedFileToProject(
						new AliasedFile(
							inputFile.Location,
							inputFile.Location.FullName,
							Path.Combine("Config", "UnrealBuildTool", inputFile.FolderName)
						)
					);
			}
		}

		/// <summary>
		/// Clean project files
		/// </summary>
		/// <param name="inPrimaryProjectDirectory">The primary project directory</param>
		/// <param name="inPrimaryProjectName">The name of the primary project</param>
		/// <param name="inIntermediateProjectFilesDirectory">The intermediate path of project files</param>
		/// <param name="logger">Logger for output</param>
		public abstract void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger);

		/// <summary>
		/// Adds the platforms from the Platforms config setting and the -Platforms= arguments to ProjectPlatforms
		/// </summary>
		/// <param name="arguments">Arguments passed into the program</param>
		/// <param name="logger">Logger for output</param>
		protected void ReadProjectPlatforms(string[] arguments, ILogger logger)
		{
			List<UnrealTargetPlatform> platforms = ParseProjectPlatforms(_platformNames, arguments, out List<string> invalidPlatformNames, out bool hasPlatformsArgument);
			foreach (UnrealTargetPlatform platform in platforms)
			{
				if (!ProjectPlatforms.Contains(platform))
				{
					ProjectPlatforms.Add(platform);
				}
			}

			foreach (string invalidPlatformName in invalidPlatformNames)
			{
				logger.LogWarning("ProjectFiles invalid platform specified: {PlatformString}", invalidPlatformName);
			}

			// Append the platform suffix to the solution name
			if (hasPlatformsArgument)
			{
				AppendPlatformSuffix = true;
			}
		}

		/// <summary>
		/// Parses the platforms to generate project files for
		/// </summary>
		/// <param name="configPlatformNames">Platform names from the Platforms config setting, or null</param>
		/// <param name="arguments">Arguments passed into the program</param>
		/// <param name="invalidPlatformNames">Receives the names in -Platforms= arguments that are not platforms</param>
		/// <param name="hasPlatformsArgument">Receives whether any -Platforms= argument has a value</param>
		/// <returns>The platforms in the order given, without duplicates</returns>
		internal static List<UnrealTargetPlatform> ParseProjectPlatforms(IEnumerable<string>? configPlatformNames, IEnumerable<string> arguments, out List<string> invalidPlatformNames, out bool hasPlatformsArgument)
		{
			List<UnrealTargetPlatform> platforms = [];
			invalidPlatformNames = [];
			hasPlatformsArgument = false;

			foreach (string platformName in configPlatformNames ?? [])
			{
				if (UnrealTargetPlatform.TryParse(platformName, out UnrealTargetPlatform platform) && !platforms.Contains(platform))
				{
					platforms.Add(platform);
				}
			}

			foreach (string argument in arguments)
			{
				if (argument.StartsWith("-Platforms=", StringComparison.OrdinalIgnoreCase))
				{
					// Parse the list... will be in Foo+Bar+New format
					string platformList = argument.Substring(11);
					while (platformList.Length > 0)
					{
						string platformString = platformList;
						int plusIdx = platformList.IndexOf('+', StringComparison.Ordinal);
						if (plusIdx != -1)
						{
							platformString = platformList.Substring(0, plusIdx);
							platformList = platformList.Substring(plusIdx + 1);
						}
						else
						{
							// We are on the last platform... clear the list to exit the loop
							platformList = "";
						}

						if (UnrealTargetPlatform.TryParse(platformString, out UnrealTargetPlatform specifiedPlatform))
						{
							if (!platforms.Contains(specifiedPlatform))
							{
								platforms.Add(specifiedPlatform);
							}
						}
						else
						{
							invalidPlatformNames.Add(platformString);
						}

						hasPlatformsArgument = true;
					}
				}
			}

			return platforms;
		}

		/// <summary>
		/// Configures project generator based on command-line options
		/// </summary>
		/// <param name="arguments">Arguments passed into the program</param>
		/// <param name="includeAllPlatforms">True if all platforms should be included</param>
		/// <param name="logger">Logger for output</param>
		protected virtual void ConfigureProjectFileGeneration(string[] arguments, ref bool includeAllPlatforms, ILogger logger)
		{
			ReadProjectPlatforms(arguments, logger);

			foreach (string curArgument in arguments)
			{
				if (curArgument.StartsWith('-'))
				{
					switch (curArgument.ToUpperInvariant())
					{
						case "-ALLPLATFORMS":
							includeAllPlatforms = true;
							break;

						case "-CURRENTPLATFORM":
							includeAllPlatforms = false;
							break;

						case "-THIRDPARTY":
							_gatherThirdPartySource = true;
							break;

						case "-NOPROGRAMS":
							IncludeEnginePrograms = false;
							IncludeDotNetPrograms = false;
							break;

						case "-GAME":
							// Generates project files for a single game
							IncludeEnginePrograms = false;
							GeneratingGameProjectFiles = true;
							break;

						case "-ENGINE":
							// -Engine is no longer needed as the engine module is always included now
							break;

						case "-NOCPP":
							IncludeCppSource = false;
							break;

						case "-NOINTELLISENSE":
							_generateIntelliSenseData = false;
							break;

						case "-INTELLISENSE":
							_generateIntelliSenseData = true;
							break;

						case "-SHIPPINGCONFIGS":
							IncludeTestAndShippingConfigurations = true;
							break;

						case "-NOSHIPPINGCONFIGS":
							IncludeTestAndShippingConfigurations = false;
							break;

						case "-DEBUGCONFIGS":
							_includeDebugConfigs = true;
							break;

						case "-NODEBUGCONFIGS":
							_includeDebugConfigs = false;
							break;

						case "-DEVELOPMENTCONFIGS":
							_includeDevelopmentConfigs = true;
							break;

						case "-NODEVELOPMENTCONFIGS":
							_includeDevelopmentConfigs = false;
							break;

						case "-DOTNET":
							IncludeDotNetPrograms = true;
							break;

						case "-NODOTNET":
							IncludeDotNetPrograms = false;
							break;

						case "-SPLITDOTNETSOLUTION":
							SplitDotNetSolution = true;
							break;

						case "-NOSPLITDOTNETSOLUTION":
							SplitDotNetSolution = false;
							break;

						case "-ALLLANGUAGES":
							_allDocumentationLanguages = true;
							break;

						case "-USEPRECOMPILED":
							UsePrecompiled = true;
							break;

						case "-INCLUDETEMPTARGETS":
							IncludeTempTargets = true;
							break;

						case "-FORCEUPDATEALL":
							_forceUpdateAllFiles = true;
							break;

						case "-VISUALSTUDIOLINUX":
							_visualStudioLinux = true;
							break;
					}
				}
			}

			if (GeneratingGameProjectFiles || Unreal.IsEngineInstalled())
			{
				if (OnlyGameProject == null)
				{
					throw new BuildException("A game project path was not specified, which is required when generating project files using an installed build or passing -game on the command line");
				}

				GameProjectName = OnlyGameProject.GetFileNameWithoutExtension();
				if (String.IsNullOrEmpty(GameProjectName))
				{
					throw new BuildException("A valid game project was not found in the specified location (" + OnlyGameProject.Directory.FullName + ")");
				}

				bool installedEngineWithSource = Unreal.IsEngineInstalled() && DirectoryReference.Exists(Unreal.EngineSourceDirectory);

				IncludeEngineSource = !Unreal.IsEngineInstalled() || installedEngineWithSource;
				IncludeDocumentation = false;
				_includeBuildSystemFiles = false;
				IncludeShaderSource = true;
				IncludeTemplateFiles = false;
				IncludeConfigFiles = true;
			}
			else
			{
				// At least one extra argument was specified, but we weren't expected it.  Ignored.
			}
		}

		/// <summary>
		/// Adds all game project files, including target projects and config files
		/// </summary>
		protected void AddAllGameProjects(List<ProjectFile> gameProjects)
		{
			Dictionary<DirectoryReference, ProjectFile> uniqueGameProjectDirectories = new(gameProjects.Count);
			foreach (ProjectFile gameProject in gameProjects)
			{
				uniqueGameProjectDirectories.TryAdd(gameProject.BaseDir, gameProject);
			}

			Parallel2.ForEach(gameProjects, (gameProject) =>
			{
				DirectoryReference gameProjectDirectory = gameProject.BaseDir;

				// add the uproject to all projects using this game project - some project generators requires at least one source file to exist, but if
				//this is a codeonly project, then there is not the usual Target.cs file to be that one file
				foreach (DirectoryReference extensionDir in Unreal.GetExtensionDirs(gameProjectDirectory))
				{
					List<FileReference> files = SourceFileSearch.FindFiles(extensionDir, searchSubdirectories: false);
					if (extensionDir == gameProjectDirectory)
					{
						files = SourceFileSearch.ExcludeGeneratedPrimaryProjectFiles(files, gameProjectDirectory, PrimaryProjectDirectory == gameProjectDirectory ? PrimaryProjectName : null);
					}
					gameProject.AddFilesToProject(files, gameProjectDirectory);
				}

				if (uniqueGameProjectDirectories[gameProjectDirectory] != gameProject)
				{
					return;
				}

				// @todo projectfiles: We have engine localization files, but should we also add GAME localization files?

				// Game restricted source files, since they won't be added via a module FileReference
				foreach (DirectoryReference gameRestrictedSourceDirectory in Unreal.GetExtensionDirs(gameProjectDirectory, "Source", includePlatformDirectories: false, includeBaseDirectory: false))
				{
					gameProject.AddFilesToProject(SourceFileSearch.FindFiles(gameRestrictedSourceDirectory), gameRestrictedSourceDirectory);
				}

				// Game config files
				if (IncludeConfigFiles)
				{
					foreach (DirectoryReference gameConfigDirectory in Unreal.GetExtensionDirs(gameProjectDirectory, "Config"))
					{
						gameProject.AddFilesToProject(SourceFileSearch.FindFiles(gameConfigDirectory), gameProjectDirectory);
					}
				}

				// Game build files
				if (_includeBuildSystemFiles)
				{
					foreach (DirectoryReference gameBuildDirectory in Unreal.GetExtensionDirs(gameProjectDirectory, "Build"))
					{
						List<string> subdirectoryNamesToExclude = [
							"Receipts",
							"Scripts",
							"FileOpenOrder",
							"PipelineCaches",
							"symbols",
						];

						gameProject.AddFilesToProject(SourceFileSearch.FindFiles(gameBuildDirectory, subdirectoryNamesToExclude), gameProjectDirectory);
					}
				}

				foreach (DirectoryReference gameShaderDirectory in Unreal.GetExtensionDirs(gameProjectDirectory, "Shaders"))
				{
					gameProject.AddFilesToProject(SourceFileSearch.FindFiles(gameShaderDirectory), gameProjectDirectory);
				}

				foreach (DirectoryReference gameVerseDirectory in Unreal.GetExtensionDirs(gameProjectDirectory, "Verse"))
				{
					gameProject.AddFilesToProject(SourceFileSearch.FindFiles(gameVerseDirectory), gameProjectDirectory);
				}
			});
		}

		/// Adds all engine localization text files to the specified project
		private static void AddEngineLocalizationFiles(ProjectFile engineProject)
		{
			DirectoryReference engineLocalizationDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Content", "Localization");
			if (DirectoryReference.Exists(engineLocalizationDirectory))
			{
				engineProject.AddFilesToProject(SourceFileSearch.FindFiles(engineLocalizationDirectory), Unreal.EngineDirectory);
			}
		}

		/// Adds all engine template text files to the specified project
		private static void AddEngineTemplateFiles(ProjectFile engineProject)
		{
			DirectoryReference engineTemplateDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Content", "Editor", "Templates");
			if (DirectoryReference.Exists(engineTemplateDirectory))
			{
				engineProject.AddFilesToProject(SourceFileSearch.FindFiles(engineTemplateDirectory), Unreal.EngineDirectory);
			}
		}

		/// Adds all engine config files to the specified project
		private static void AddEngineConfigFiles(ProjectFile engineProject)
		{
			DirectoryReference engineConfigDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Config");
			if (DirectoryReference.Exists(engineConfigDirectory))
			{
				engineProject.AddFilesToProject(SourceFileSearch.FindFiles(engineConfigDirectory), Unreal.EngineDirectory);
			}
		}

		/// Adds all engine extras files to the specified project
		protected virtual void AddEngineExtrasFiles(ProjectFile engineProject)
		{
		}

		/// Adds additional files from the platform extensions folder
		protected virtual void AddEngineExtensionFiles(ProjectFile engineProject)
		{
			List<string> subdirectoryNamesToExclude = [
				"AutomationTool", //automation files are added separately to the AutomationTool project
				"Binaries",
				"Content",
			];

			// @todo: this will add the same files to the solution (like the UBT source files that also get added to UnrealBuildTool project).
			// not sure of a good filtering method here
			Parallel2.ForEach(Unreal.GetExtensionDirs(Unreal.EngineDirectory), (extensionDir) =>
			{
				if (extensionDir != Unreal.EngineDirectory)
				{
					List<FileReference> files = SourceFileSearch.FindFiles(extensionDir, subdirectoryNamesToExclude);
					lock (engineProject)
					{
						engineProject.AddFilesToProject(files, Unreal.EngineDirectory);
					}
				}
			});
		}

		/// Adds UnrealHeaderTool config files to the specified project
		private static void AddUnrealHeaderToolConfigFiles(ProjectFile engineProject)
		{
			DirectoryReference uhtConfigDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Programs", "UnrealHeaderTool", "Config");
			if (DirectoryReference.Exists(uhtConfigDirectory))
			{
				engineProject.AddFilesToProject(SourceFileSearch.FindFiles(uhtConfigDirectory), Unreal.EngineDirectory);
			}
		}

		/// <summary>
		/// Finds all module files (filtering by platform)
		/// </summary>
		/// <returns>Filtered list of module files</returns>
		protected static List<FileReference> DiscoverModules(List<FileReference> allGameProjects, List<DirectoryReference>? additionalSearchPaths)
		{
			// Locate all modules (*.Build.cs files)
			return Rules.FindAllRulesSourceFiles(Rules.RulesFileType.Module, gameFolders: [.. allGameProjects.Select(x => x.Directory)], foreignPlugins: null, additionalSearchPaths: additionalSearchPaths);
		}

		/// <summary>
		/// Finds all target files (filtering by platform)
		/// </summary>
		/// <returns>Filtered list of target files</returns>
		public static List<FileReference> DiscoverTargets(List<FileReference> allGameProjects, ILogger logger, FileReference? onlyGameProject, List<UnrealTargetPlatform> supportedPlatforms, bool includeEngineSource, bool includeTempTargets)
		{
			using TelemetrySpan timer = UbtTracer.StartActiveSpan("DiscoverTargets");
			List<FileReference> allTargetFiles = [];

			// Make a list of all platform name strings that we're *not* including in the project files
			List<string> unsupportedPlatformNameStrings = Utils.MakeListOfUnsupportedPlatforms(supportedPlatforms, includeUnbuildablePlatforms: true, logger);

			// Locate all targets (*.Target.cs files)
			List<FileReference> foundTargetFiles = Rules.FindAllRulesSourceFiles(Rules.RulesFileType.Target, [.. allGameProjects.Select(x => x.Directory)], foreignPlugins: null, additionalSearchPaths: null, includeEngine: includeEngineSource, includeTempTargets: includeTempTargets);
			foreach (FileReference curTargetFile in foundTargetFiles)
			{
				string cleanTargetFileName = Utils.CleanDirectorySeparators(curTargetFile.FullName);

				// remove the local root
				string localRoot = Unreal.RootDirectory.FullName;
				string search = cleanTargetFileName;
				if (search.StartsWith(localRoot, StringComparison.InvariantCultureIgnoreCase))
				{
					if (localRoot.EndsWith('\\') || localRoot.EndsWith('/'))
					{
						search = search.Substring(localRoot.Length - 1);
					}
					else
					{
						search = search.Substring(localRoot.Length);
					}
				}

				if (onlyGameProject != null)
				{
					string projectRoot = onlyGameProject.Directory.FullName;
					if (search.StartsWith(projectRoot, StringComparison.InvariantCultureIgnoreCase))
					{
						if (projectRoot.EndsWith('\\') || projectRoot.EndsWith('/'))
						{
							search = search.Substring(projectRoot.Length - 1);
						}
						else
						{
							search = search.Substring(projectRoot.Length);
						}
					}
				}

				// Skip targets in unsupported platform directories
				bool includeThisTarget = true;
				foreach (string curPlatformName in unsupportedPlatformNameStrings)
				{
					if (search.Contains(Path.DirectorySeparatorChar + curPlatformName + Path.DirectorySeparatorChar, StringComparison.InvariantCultureIgnoreCase))
					{
						includeThisTarget = false;
						break;
					}
				}

				if (includeThisTarget)
				{
					allTargetFiles.Add(curTargetFile);
				}
			}

			return allTargetFiles;
		}

		/// <summary>
		/// Returns a list of all sub-targets that are specialized for a given platform. 
		/// </summary>
		/// <param name="allTargetFiles">List of target files to find sub-targets for</param>
		/// <param name="allSubTargetFiles">List of sub-targets in a flat list</param>
		/// <param name="allSubTargetFilesPerTarget">List of sub-targets bucketed by their parent target</param>
		protected static void GetPlatformSpecializationsSubTargetsForAllTargets(
			List<FileReference> allTargetFiles,
			out HashSet<FileReference> allSubTargetFiles,
			out Dictionary<string, List<FileReference>> allSubTargetFilesPerTarget)
		{
			allSubTargetFilesPerTarget = [];
			allSubTargetFiles = [];
			foreach (FileReference targetFilePath in allTargetFiles)
			{
				string[] targetPathSplit = targetFilePath.GetFileNameWithoutAnyExtensions().Split(['_'], StringSplitOptions.RemoveEmptyEntries);
				if (targetPathSplit.Length > 1 && (UnrealTargetPlatform.IsValidName(targetPathSplit.Last()) || UnrealPlatformGroup.IsValidName(targetPathSplit.Last())))
				{
					string targetName = targetPathSplit.First();
					if (!allSubTargetFilesPerTarget.TryGetValue(targetName, out List<FileReference>? value))
					{
						value = [];
						allSubTargetFilesPerTarget.Add(targetName, value);
					}

					value.Add(targetFilePath);
					allSubTargetFiles.Add(targetFilePath);
				}
			}
		}

		/// <summary>
		/// Recursively collapses all sub-folders that are redundant.  Should only be called after we're done adding
		/// files and projects to the primary project.
		/// </summary>
		/// <param name="folder">The folder whose sub-folders we should potentially collapse into</param>
		/// <param name="parentPrimaryProjectFolderPath"></param>
		void EliminateRedundantPrimaryProjectSubFolders(PrimaryProjectFolder folder, string parentPrimaryProjectFolderPath)
		{
			// NOTE: This is for diagnostics output only
			string primaryProjectFolderPath = String.IsNullOrEmpty(parentPrimaryProjectFolderPath) ? folder.FolderName : (parentPrimaryProjectFolderPath + "/" + folder.FolderName);

			// We can eliminate folders that meet all of these requirements:
			//		1) Have only a single project file in them
			//		2) Have no files in the folder except project files, and no sub-folders
			//		3) The project file matches the folder name
			//
			// Additionally, if KeepSourceSubDirectories==false, we can eliminate directories called "Source".
			//
			// Also, we can kill folders that are completely empty.

			foreach (PrimaryProjectFolder subFolder in folder.SubFolders)
			{
				// Recurse
				EliminateRedundantPrimaryProjectSubFolders(subFolder, primaryProjectFolderPath);
			}

			List<PrimaryProjectFolder> subFoldersToAdd = [];
			List<PrimaryProjectFolder> subFoldersToRemove = [];
			foreach (PrimaryProjectFolder subFolder in folder.SubFolders)
			{
				bool canCollapseFolder = false;

				// 1)
				if (subFolder.ChildProjects.Count == 1)
				{
					// 2)
					if (subFolder.Files.Count == 0 &&
						subFolder.SubFolders.Count == 0)
					{
						// 3)
						if (subFolder.FolderName.Equals(subFolder.ChildProjects[0].ProjectFilePath.GetFileNameWithoutExtension(), StringComparison.OrdinalIgnoreCase))
						{
							canCollapseFolder = true;
						}
					}
				}

				if (!_keepSourceSubDirectories)
				{
					if (subFolder.FolderName.Equals("Source", StringComparison.OrdinalIgnoreCase))
					{
						// Avoid collapsing the Engine's Source directory, since there are so many other solution folders in
						// the parent directory.
						if (!folder.FolderName.Equals("Engine", StringComparison.OrdinalIgnoreCase))
						{
							canCollapseFolder = true;
						}
					}
				}

				if (subFolder.ChildProjects.Count == 0 && subFolder.Files.Count == 0 && subFolder.SubFolders.Count == 0)
				{
					// Folder is totally empty
					canCollapseFolder = true;
				}

				if (canCollapseFolder)
				{
					// OK, this folder is redundant and can be collapsed away.

					subFoldersToAdd.AddRange(subFolder.SubFolders);
					subFolder.SubFolders.Clear();

					folder.ChildProjects.AddRange(subFolder.ChildProjects);
					subFolder.ChildProjects.Clear();

					folder.Files.AddRange(subFolder.Files);
					subFolder.Files.Clear();

					subFoldersToRemove.Add(subFolder);
				}
			}

			foreach (PrimaryProjectFolder subFolderToRemove in subFoldersToRemove)
			{
				folder.SubFolders.Remove(subFolderToRemove);
			}
			folder.SubFolders.AddRange(subFoldersToAdd);

			// Sort subfolders to be deterministic
			folder.SubFolders.Sort(static (a, b) => String.Compare(a.FolderName, b.FolderName, StringComparison.Ordinal));

			// Sort child projects as well while we're at it... to make .sln deterministic
			folder.ChildProjects.Sort(static (a, b) => a.ProjectFilePath.CompareTo(b.ProjectFilePath));

			// After everything has been collapsed, do a bit of data validation
			Validate(folder, parentPrimaryProjectFolderPath);
		}

		/// <summary>
		/// Validate the specified Folder. Default implementation requires
		/// for project file names to be unique!
		/// </summary>
		/// <param name="folder">Folder.</param>
		/// <param name="primaryProjectFolderPath">Parent primary project folder path.</param>
		protected virtual void Validate(PrimaryProjectFolder folder, string primaryProjectFolderPath)
		{
			foreach (ProjectFile curChildProject in folder.ChildProjects)
			{
				foreach (ProjectFile otherChildProject in folder.ChildProjects)
				{
					if (curChildProject != otherChildProject)
					{
						if (curChildProject.ProjectFilePath.GetFileName().Equals(otherChildProject.ProjectFilePath.GetFileNameWithoutExtension(), StringComparison.OrdinalIgnoreCase))
						{
							throw new BuildException("Detected collision between two project files with the same path in the same primary project folder, " + otherChildProject.ProjectFilePath.FullName + " and " + curChildProject.ProjectFilePath.FullName + " (primary project folder: " + primaryProjectFolderPath + ")");
						}
					}
				}
			}

			foreach (PrimaryProjectFolder subFolder in folder.SubFolders)
			{
				// If the parent folder already has a child project or file item with the same name as this sub-folder, then
				// that's considered an error (it should never have been allowed to have a folder name that collided
				// with project file names or file items, as that's not supported in Visual Studio.)
				foreach (ProjectFile curChildProject in folder.ChildProjects)
				{
					if (curChildProject.ProjectFilePath.GetFileNameWithoutExtension().Equals(subFolder.FolderName, StringComparison.OrdinalIgnoreCase))
					{
						throw new BuildException("Detected collision between a primary project sub-folder " + subFolder.FolderName + " and a project within the outer folder " + curChildProject.ProjectFilePath + " (primary project folder: " + primaryProjectFolderPath + ")");
					}
				}
				foreach (string curFile in folder.Files)
				{
					if (Path.GetFileName(curFile).Equals(subFolder.FolderName, StringComparison.OrdinalIgnoreCase))
					{
						throw new BuildException("Detected collision between a primary project sub-folder " + subFolder.FolderName + " and a file within the outer folder " + curFile + " (primary project folder: " + primaryProjectFolderPath + ")");
					}
				}
				foreach (PrimaryProjectFolder curFolder in folder.SubFolders)
				{
					if (curFolder != subFolder)
					{
						if (curFolder.FolderName.Equals(subFolder.FolderName, StringComparison.OrdinalIgnoreCase))
						{
							throw new BuildException("Detected collision between a primary project sub-folder " + subFolder.FolderName + " and a sibling folder " + curFolder.FolderName + " (primary project folder: " + primaryProjectFolderPath + ")");
						}
					}
				}
			}
		}

		/// <summary>
		/// Adds UnrealBuildTool to the primary project
		/// </summary>
		private void AddUnrealBuildToolProject(PrimaryProjectFolder programsFolder)
		{
			const string UnrealBuildToolFilename = "UnrealBuildTool.csproj";
			using TelemetrySpan _ = UbtTracer.StartActiveSpan(UnrealBuildToolFilename);
			DirectoryReference programsDirectory = DirectoryReference.Combine(Unreal.EngineSourceDirectory, "Programs");

			FileReference projectFileName = FileReference.Combine(programsDirectory, "UnrealBuildTool", UnrealBuildToolFilename);
			if (FileReference.Exists(projectFileName))
			{
				VCSharpProjectFile unrealBuildToolProject = CSharpProjCache[projectFileName];
				unrealBuildToolProject.ShouldBuildForAllSolutionTargets = true;

				// Store it off as we need it when generating target projects.
				UBTProject = unrealBuildToolProject;

				// Add the project
				AddExistingProjectFile(unrealBuildToolProject, needsAllPlatformAndConfigurations: true, forceDevelopmentConfiguration: true);

				// Put this in a solution folder
				lock (programsFolder)
				{
					programsFolder.ChildProjects.Add(unrealBuildToolProject);
				}
			}

			if (IncludeEnginePrograms)
			{
				FileReference uatTestsProjectFileName = FileReference.Combine(programsDirectory, "AutomationTool.Tests", "AutomationTool.Tests.csproj");
				if (FileReference.Exists(uatTestsProjectFileName))
				{
					VCSharpProjectFile uatTestsProject = CSharpProjCache[uatTestsProjectFileName];
					AddExistingProjectFile(uatTestsProject, needsAllPlatformAndConfigurations: true, forceDevelopmentConfiguration: true);
					lock (programsFolder)
					{
						programsFolder.ChildProjects.Add(uatTestsProject);
					}
				}

				FileReference ubtTestsProjectFileName = FileReference.Combine(programsDirectory, "UnrealBuildTool.Tests", "UnrealBuildTool.Tests.csproj");
				if (FileReference.Exists(ubtTestsProjectFileName))
				{
					VCSharpProjectFile ubtTestsProject = CSharpProjCache[ubtTestsProjectFileName];
					AddExistingProjectFile(ubtTestsProject, needsAllPlatformAndConfigurations: true, forceDevelopmentConfiguration: true);
					lock (programsFolder)
					{
						programsFolder.ChildProjects.Add(ubtTestsProject);
					}
				}
			}
		}

		private void AddAutomationToolProject(PrimaryProjectFolder programsFolder)
		{
			FileReference automationToolCsproj = FileReference.Combine(
				Unreal.EngineSourceDirectory,
				"Programs",
				"AutomationTool",
				"AutomationTool",
				"AutomationTool.csproj");
			VCSharpProjectFile automationToolProject = AddSimpleCSharpProject(automationToolCsproj, shouldBuildForAllSolutionTargets: true, forceDevelopmentConfiguration: true);
			if (automationToolProject != null)
			{
				lock (programsFolder)
				{
					programsFolder.ChildProjects.Add(automationToolProject);
				}
			}
		}

		/// <summary>
		/// Adds a C# project to the primary project
		/// </summary>
		/// <param name="projectPath">The path to the project to add</param>
		/// <param name="shouldBuildForAllSolutionTargets"></param>
		/// <param name="forceDevelopmentConfiguration"></param>
		/// <param name="shouldBuildByDefaultForSolutionTargets"></param>
		/// <returns>ProjectFile if the operation was successful, otherwise null.</returns>
		private VCSharpProjectFile AddSimpleCSharpProject(
			FileReference projectPath,
			bool shouldBuildForAllSolutionTargets,
			bool forceDevelopmentConfiguration,
			bool shouldBuildByDefaultForSolutionTargets = true)
		{
			VCSharpProjectFile project;

			FileInfo info = new(projectPath.FullName);
			if (info.Exists)
			{
				project = CSharpProjCache[projectPath];

				project.ShouldBuildForAllSolutionTargets = shouldBuildForAllSolutionTargets;
				project.ShouldBuildByDefaultForSolutionTargets = shouldBuildByDefaultForSolutionTargets;
				AddExistingProjectFile(project, forceDevelopmentConfiguration: forceDevelopmentConfiguration);
			}
			else
			{
				throw new BuildException(projectPath.FullName + " doesn't exist!");
			}

			return project;
		}

		/// <summary>
		/// Adds all of the config files for program targets to their project files
		/// </summary>
		private void AddEngineProgramConfigFiles(Dictionary<FileReference, ProjectFile> programProjects)
		{
			if (IncludeConfigFiles)
			{
				foreach (KeyValuePair<FileReference, ProjectFile> fileAndProject in programProjects)
				{
					string programName = fileAndProject.Key.GetFileNameWithoutAnyExtensions();
					ProjectFile programProjectFile = fileAndProject.Value;

					// @todo projectfiles: The config folder for programs is kind of weird -- you end up going UP a few directories to get to it.  This stuff is not great.
					// @todo projectfiles: Fragile assumption here about Programs always being under /Engine/Programs

					DirectoryReference programDirectory;
					programDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Programs", programName);

					DirectoryReference programConfigDirectory = DirectoryReference.Combine(programDirectory, "Config");
					if (DirectoryReference.Exists(programConfigDirectory))
					{
						programProjectFile.AddFilesToProject(SourceFileSearch.FindFiles(programConfigDirectory), programDirectory);
					}
				}
			}
		}

		/// <summary>
		/// Gets the targets that the IntelliSense pass creates: those that support an IntelliSense platform, and only the SingleTargetName target when the pass creates no module compile environments
		/// </summary>
		/// <param name="targets">Targets to build for intellisense</param>
		/// <returns>The targets to create, in the order of the input</returns>
		internal List<(ProjectFile, ProjectTarget)> GetIntelliSenseTargets(List<(ProjectFile, ProjectTarget)> targets)
		{
			// Ignore projects for platforms we can't build for
			List<(ProjectFile, ProjectTarget)> supportedTargets = [.. targets.Where(x => x.Item2.SupportedPlatforms.Any(x => GetIntelliSensePlatforms().Contains(x)))];

			// Without module compile environments the targets only feed the TargetModel hooks, so the other targets that discovery keeps for SingleTargetName are not needed
			if (SingleTargetName != null && !ShouldGenerateIntelliSenseCompileEnvironments())
			{
				supportedTargets.RemoveAll(x => !x.Item2.Name.Equals(SingleTargetName, StringComparison.OrdinalIgnoreCase));
			}
			return supportedTargets;
		}

		/// <summary>
		/// Generates data for IntelliSense (compile definitions, include paths)
		/// </summary>
		/// <param name="arguments">Incoming command-line arguments to UBT</param>
		/// <param name="targets">Targets to build for intellisense</param>
		/// <param name="logger">Logger for output</param>
		/// <return>Whether the process was successful or not</return>
		private void GenerateIntelliSenseData(string[] arguments, List<(ProjectFile, ProjectTarget)> targets, ILogger logger)
		{
			if (ShouldGenerateIntelliSenseData() && targets.Count != 0)
			{
				List<(ProjectFile, ProjectTarget)> supportedTargets = GetIntelliSenseTargets(targets);

				using TelemetrySpan compileTimer = UbtTracer.StartActiveSpan("Compiling Rules Assemblies");
				using (ProgressWriter progress = new("Compiling Rules Assemblies", true, logger))
				{
					int tasksFinished = 0;
					foreach ((ProjectFile, ProjectTarget) item in supportedTargets)
					{
						ProjectTarget curTarget = item.Item2;

						logger.LogDebug("Found target: {Target}", curTarget.Name);

						List<string> newArguments = new(arguments.Length + 4);
						if (curTarget.TargetRules!.Type != TargetType.Program)
						{
							newArguments.Add("-precompile");
						}
						newArguments.AddRange(arguments);

						// Get the architecture from the target platform
						UnrealArchitectures defaultArchitecture = UnrealArchitectureConfig.ForPlatform(BuildHostPlatform.Current.Platform).ActiveArchitectures(curTarget.UnrealProjectFilePath, curTarget.Name);

						// Create the target descriptor
						TargetDescriptor targetDesc = new(curTarget.UnrealProjectFilePath, curTarget.Name, BuildHostPlatform.Current.Platform, UnrealTargetConfiguration.Development, defaultArchitecture, new CommandLineArguments([.. newArguments]));
						targetDesc.IntermediateEnvironment = UnrealIntermediateEnvironment.GenerateProjectFiles;

						// Create the target rules assembly 
						RulesCompiler.CreateTargetRulesAssembly(curTarget.UnrealProjectFilePath, curTarget.Name, false, false, UsePrecompiled, targetDesc.ForeignPlugin, targetDesc.BuildPluginAsLocal, logger);

						progress.Write(Interlocked.Increment(ref tasksFinished), supportedTargets.Count);
					}
				}
				compileTimer.End();

				string progressInfoText = OperatingSystem.IsWindows() ? "Binding IntelliSense data" : "Generating data for project indexing";
				using TelemetrySpan intellisenseTimer = UbtTracer.StartActiveSpan(progressInfoText);
				using (ProgressWriter progress = new(progressInfoText + "...", true, logger))
				{
					List<ProjectTargetRequest<IntelliSenseTargetModules>> requests = [];
					int requestsFinished = 0;

					void AddTarget(TargetModel model, IReadOnlyList<TargetModuleEnvironment> modules)
					{
						AddTargetForIntellisense(model, modules, logger);
						progress.Write(Interlocked.Increment(ref requestsFinished), requests.Count);
					}

					ProjectGenerationContext generationContext = GenerationContext;
					IReadOnlyDictionary<FileReference, ProjectFile>? moduleToProjectFile = ShouldGenerateIntelliSenseCompileEnvironments() ? ModuleToEditorProjectFileMap : null;
					foreach ((ProjectFile projectFile, ProjectTarget target) in supportedTargets)
					{
						try
						{
							foreach (UnrealTargetPlatform intellisensePlatform in GetIntelliSensePlatforms().Where(x => target.SupportedPlatforms.Contains(x)))
							{
								requests.Add(IntelliSenseMergeConsumer.CreateRequest(projectFile, IntelliSenseMergeConsumer.CreateKey(target, intellisensePlatform, arguments, UsePrecompiled, generationContext), moduleToProjectFile, AddTarget));
							}
						}
						catch (Exception ex)
						{
							logger.LogWarning("Exception while creating build target for {Target}: {Ex}", target.Name, ex.ToString());
						}
					}

					int baseRequestCount = requests.Count;
					foreach (IntelliSenseCombinationRequest combination in GetIntelliSenseCombinationRequests(supportedTargets, arguments, generationContext, logger))
					{
						requests.Add(IntelliSenseMergeConsumer.CreateCombinationRequest(combination, moduleToProjectFile, () => progress.Write(Interlocked.Increment(ref requestsFinished), requests.Count)));
					}

					ProjectTargetPipeline pipeline = new(new CommandLineArguments(arguments), Environment.ProcessorCount);
					IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = RunIntelliSenseRequests(pipeline, requests, baseRequestCount, GeneratingGameProjectFiles && moduleToProjectFile != null ? OnlyGameProject : null, new NullActionGraphBuilder(logger, _fileHashCache), logger);
					progress.Write(requests.Count, requests.Count);

					using TelemetrySpan _ = UbtTracer.StartActiveSpan("AddModules");
					IntelliSenseMergeConsumer.Merge(results, logger);
				}
			}
		}

		/// <summary>
		/// Runs IntelliSense requests. When base requests of a game project are present, runs the requests of the game project first, then the other requests with module filters restricted to the C++ modules of the targets of the game base requests. When a game base request fails or its targets have no C++ modules, runs the other requests without the restriction
		/// </summary>
		/// <param name="pipeline">The pipeline that runs the requests</param>
		/// <param name="requests">The requests, base requests first</param>
		/// <param name="baseRequestCount">The number of base requests at the start of the list</param>
		/// <param name="gameProjectFile">The game project whose base requests give the module closure, or null to run all requests at once</param>
		/// <param name="builder">The builder of every run</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>One result per request, in request order, each holding the request of the list</returns>
		internal static IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> RunIntelliSenseRequests(ProjectTargetPipeline pipeline, IReadOnlyList<ProjectTargetRequest<IntelliSenseTargetModules>> requests, int baseRequestCount, FileReference? gameProjectFile, NullActionGraphBuilder builder, ILogger logger)
		{
			if (gameProjectFile == null || !requests.Take(baseRequestCount).Any(x => x.Key.ProjectFile == gameProjectFile))
			{
				return pipeline.Run(requests, builder, null, logger);
			}

			List<int> gameIndices = [];
			List<int> otherIndices = [];
			for (int index = 0; index < requests.Count; index++)
			{
				(requests[index].Key.ProjectFile == gameProjectFile ? gameIndices : otherIndices).Add(index);
			}

			HashSet<FileReference> closure = [];
			List<ProjectTargetRequest<IntelliSenseTargetModules>> gameRequests = [.. gameIndices.Select(index => index < baseRequestCount ? WithModuleClosureCollection(requests[index], closure) : requests[index])];
			IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> gameResults = pipeline.Run(gameRequests, builder, null, logger);

			bool applyClosure = closure.Count > 0 && Enumerable.Range(0, gameIndices.Count).All(index => gameIndices[index] >= baseRequestCount || gameResults[index].Succeeded);
			List<ProjectTargetRequest<IntelliSenseTargetModules>> otherRequests = [.. otherIndices.Select(index => applyClosure ? IntelliSenseMergeConsumer.WithModuleClosure(requests[index], closure) : requests[index])];
			IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> otherResults = pipeline.Run(otherRequests, builder, null, logger);

			ProjectTargetResult<IntelliSenseTargetModules>[] results = new ProjectTargetResult<IntelliSenseTargetModules>[requests.Count];
			for (int index = 0; index < gameIndices.Count; index++)
			{
				results[gameIndices[index]] = gameResults[index] with { Request = requests[gameIndices[index]] };
			}
			for (int index = 0; index < otherIndices.Count; index++)
			{
				results[otherIndices[index]] = otherResults[index] with { Request = requests[otherIndices[index]] };
			}
			return results;
		}

		/// <summary>
		/// Wraps the module filter factory of a request so that it first adds the rules file of every C++ module of every binary of the created target to a set
		/// </summary>
		/// <param name="request">The request</param>
		/// <param name="rulesFiles">Receives the rules files, under a lock on the set</param>
		/// <returns>The request itself when it has no module filter, otherwise a copy with the wrapped factory</returns>
		private static ProjectTargetRequest<IntelliSenseTargetModules> WithModuleClosureCollection(ProjectTargetRequest<IntelliSenseTargetModules> request, HashSet<FileReference> rulesFiles)
		{
			if (request.ModuleFilter == null)
			{
				return request;
			}
			Func<TargetModel, Func<UEBuildBinary, UEBuildModuleCPP, bool>> createFilter = request.ModuleFilter;
			return request with
			{
				ModuleFilter = model =>
				{
					lock (rulesFiles)
					{
						rulesFiles.UnionWith(model.Binaries.SelectMany(binary => binary.Modules.OfType<UEBuildModuleCPP>()).Select(module => module.RulesFile));
					}
					return createFilter(model);
				}
			};
		}

		[Obsolete("Deprecated in UE5.8. Replace with 3 paramater version of AddTargetForIntellisense")]
		protected virtual void AddTargetForIntellisense(UEBuildTarget target, ILogger logger)
		{
			AddTargetForIntellisense(target, [], logger);
		}

		protected virtual void AddTargetForIntellisense(UEBuildTarget target, IEnumerable<(UEBuildModuleCPP, CppCompileEnvironment)> modules, ILogger logger)
		{

		}

		/// <summary>
		/// Adds a target that the IntelliSense pass created, with the module environments of its project file
		/// </summary>
		/// <param name="model">The model of the created target</param>
		/// <param name="modules">The module environments that map to the project file of the target, in binary then module order</param>
		/// <param name="logger">Logger for output</param>
		protected virtual void AddTargetForIntellisense(TargetModel model, IReadOnlyList<TargetModuleEnvironment> modules, ILogger logger)
		{
			AddTargetForIntellisense(model.Target, [.. modules.Select(x => (x.Module, x.CompileEnvironment))], logger);
		}

		/// <summary>
		/// Gets the requests of the IntelliSense pass for targets that the generator reads in addition to the targets of the base requests
		/// </summary>
		/// <param name="targets">The targets of the pass that support an IntelliSense platform, with their project files</param>
		/// <param name="arguments">Incoming command-line arguments to UBT</param>
		/// <param name="generationContext">The project generation context of the keys</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>The requests, which the pass runs after the base requests in list order</returns>
		protected virtual IReadOnlyList<IntelliSenseCombinationRequest> GetIntelliSenseCombinationRequests(IReadOnlyList<(ProjectFile ProjectFile, ProjectTarget Target)> targets, IReadOnlyList<string> arguments, ProjectGenerationContext generationContext, ILogger logger)
		{
			return [];
		}

		/// <summary>
		/// Selects which platforms and build configurations we want in the project file
		/// </summary>
		/// <param name="includeAllPlatforms">True if we should include ALL platforms that are supported on this machine.  Otherwise, only desktop platforms will be included.</param>
		/// <param name="logger"></param>
		/// <param name="supportedPlatformNames">Output string for supported platforms, returned as comma-separated values.</param>
		protected virtual void SetupSupportedPlatformsAndConfigurations(bool includeAllPlatforms, ILogger logger, out string supportedPlatformNames)
		{
			StringBuilder supportedPlatformsString = new();

			foreach (UnrealTargetPlatform platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				// project is in the explicit platform list or we include them all, we add the valid desktop platforms as they are required
				bool inProjectPlatformsList = ProjectPlatforms.Count <= 0 || (IsValidDesktopPlatform(platform) || ProjectPlatforms.Contains(platform));

				// project is a desktop platform or we have specified some platforms explicitly
				bool isRequiredPlatform = (IsValidDesktopPlatform(platform) || ProjectPlatforms.Count > 0);

				// Only include desktop platforms unless we were explicitly asked to include all platforms or restricted to a single platform.
				if (inProjectPlatformsList && (includeAllPlatforms || isRequiredPlatform))
				{
					// If there is a build platform present, add it to the SupportedPlatforms list
					if (UEBuildPlatform.TryGetBuildPlatform(platform, out _))
					{
						if (InstalledPlatformInfo.IsValidPlatform(platform, EProjectType.Code))
						{
							SupportedPlatforms.Add(platform);

							if (supportedPlatformsString.Length > 0)
							{
								supportedPlatformsString.Append(", ");
							}
							supportedPlatformsString.Append(platform.ToString());
						}
					}
				}
			}

			List<UnrealTargetConfiguration> allowedTargetConfigurations = [];

			if (_configurationNames == null)
			{
				allowedTargetConfigurations = [.. Enum.GetValues(typeof(UnrealTargetConfiguration)).Cast<UnrealTargetConfiguration>()];
			}
			else
			{
				foreach (string configName in _configurationNames)
				{
					try
					{
						UnrealTargetConfiguration allowedConfiguration = (UnrealTargetConfiguration)Enum.Parse(typeof(UnrealTargetConfiguration), configName);
						allowedTargetConfigurations.Add(allowedConfiguration);
					}
					catch (Exception)
					{
						logger.LogWarning("Invalid entry found in Configurations: {ConfigName}. Must be a member of UnrealTargetConfiguration", configName);
						continue;
					}
				}
			}

			// Add all configurations
			foreach (UnrealTargetConfiguration curConfiguration in allowedTargetConfigurations)
			{
				if (curConfiguration != UnrealTargetConfiguration.Unknown)
				{
					if (InstalledPlatformInfo.IsValidConfiguration(curConfiguration, EProjectType.Code))
					{
						SupportedConfigurations.Add(curConfiguration);
					}
				}
			}

			supportedPlatformNames = supportedPlatformsString.ToString();
		}

		/// <summary>
		/// Is this a valid platform. Used primarily for Installed vs non-Installed builds.
		/// </summary>
		/// <param name="inPlatform"></param>
		/// <returns>true if valid, false if not</returns>
		public static bool IsValidDesktopPlatform(UnrealTargetPlatform inPlatform)
		{
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
			{
				return inPlatform == UnrealTargetPlatform.Linux;
			}
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				return inPlatform == UnrealTargetPlatform.Mac;
			}
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				return inPlatform == UnrealTargetPlatform.Win64;
			}

			throw new BuildException("Invalid RuntimePlatform:" + BuildHostPlatform.Current.Platform);
		}

		/// <summary>
		/// Find the game which contains a given input file.
		/// </summary>
		/// <param name="allGames">All game folders</param>
		/// <param name="file">Full path of the file to search for</param>
		protected static FileReference? FindGameContainingFile(List<FileReference> allGames, FileReference file)
		{
			foreach (FileReference game in allGames)
			{
				if (file.IsUnderDirectory(game.Directory))
				{
					return game;
				}
			}
			return null;
		}

		/// <summary>
		/// Finds all modules and code files, given a list of games to process
		/// </summary>
		/// <param name="allGames">All game folders</param>
		/// <param name="projectFileToUProjectFile">Map of generated Project File to the .uproject file for a given game.</param>
		/// <param name="programProjects">All program projects</param>
		/// <param name="modProjects">All mod projects</param>
		/// <param name="allModuleFiles">List of *.Build.cs files for all engine programs and games</param>
		/// <param name="additionalSearchPaths"></param>
		/// <param name="gatherThirdPartySource">True to gather source code from third party projects too</param>
		/// <param name="logger">Logger for output</param>
		protected void AddProjectsForAllModules(List<FileReference> allGames, Dictionary<ProjectFile, FileReference> projectFileToUProjectFile, Dictionary<FileReference, ProjectFile> programProjects, List<ProjectFile> modProjects, List<FileReference> allModuleFiles, Dictionary<FileReference, List<DirectoryReference>> additionalSearchPaths, bool gatherThirdPartySource, ILogger logger)
		{
			Dictionary<DirectoryReference, AdditionalPluginData> additionalPluginsByDirectory = [];
			Dictionary<FileReference, AdditionalPluginData> moduleToAdditionalPlugin = [];

			if (IncludeCppSource)
			{
				foreach ((FileReference projectPath, List<DirectoryReference> additionalPluginDirectories) in additionalSearchPaths)
				{
					foreach (DirectoryReference additionalPluginDirectory in additionalPluginDirectories)
					{
						AdditionalPluginData pluginData;
						if (!additionalPluginsByDirectory.TryGetValue(additionalPluginDirectory, out pluginData))
						{
							pluginData = new AdditionalPluginData([.. PluginsBase.EnumeratePlugins(additionalPluginDirectory)]);
							additionalPluginsByDirectory.Add(additionalPluginDirectory, pluginData);
						}

						pluginData.ReferencingProjects.Add(projectPath);
					}
				}

				foreach (FileReference moduleFile in allModuleFiles)
				{
					if (moduleToAdditionalPlugin.ContainsKey(moduleFile))
					{
						continue;
					}

					foreach ((DirectoryReference additionalPluginDirectory, AdditionalPluginData pluginData) in additionalPluginsByDirectory)
					{
						if (moduleFile.IsUnderDirectory(additionalPluginDirectory))
						{
							moduleToAdditionalPlugin.Add(moduleFile, pluginData);
							pluginData.ModuleToSourceFiles[moduleFile] = [];
						}
					}
				}
			}

			List<ProjectDescriptor> allGameDescriptors = allGames.ConvertAll(ProjectDescriptor.FromFile);
			HashSet<ProjectFile> projectsWithPlugins = [];
			ConcurrentBag<(FileReference, DirectoryReference, ProjectFile)> pluginsToAdd = [];

			// Store Source directory reference because DirectoryReference.Combine is (surprisingly) expensive
			List<(FileReference, DirectoryReference, ProjectDescriptor, DirectoryReference)> allGamesZipped = new(allGames.Count);
			foreach ((FileReference game, ProjectDescriptor gameDescriptor) in allGames.Zip(allGameDescriptors))
			{
				DirectoryReference gameDir = game.Directory; // Game.Directory is quite expensive so cache it here for FindProjectsForModule loop
				allGamesZipped.Add((game, gameDir, gameDescriptor, DirectoryReference.Combine(gameDir, "Source")));
			}

			Parallel2.ForEach(allModuleFiles, (curModuleFile) =>
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan(curModuleFile.GetFileName());

				// The module's "base directory" is simply the directory where its xxx.Build.cs file is stored.  We'll always
				// harvest source files for this module in this base directory directory and all of its sub-directories.
				string moduleName = curModuleFile.GetFileNameWithoutAnyExtensions();        // Remove both ".cs" and ".Build"

				bool wantProjectFileForModule = true;

				// We'll keep track of whether this is an "engine" or "external" module.  This is determined below while loading module rules.
				bool isThirdPartyModule = curModuleFile.ContainsName("ThirdParty", Unreal.RootDirectory);

				// check for engine, or platform extension engine folders
				if (!IncludeEngineSource)
				{
					if (curModuleFile.IsUnderDirectory(Unreal.EngineDirectory))
					{
						// We were asked to exclude engine modules from the generated projects
						wantProjectFileForModule = false;
						return;
					}
				}

				if (!IncludeCppSource)
				{
					return;
				}

				if (wantProjectFileForModule)
				{
					DirectoryReference baseFolder;
					List<ProjectFile> projectFiles = FindProjectsForModule(curModuleFile, allGamesZipped, programProjects, modProjects, moduleToAdditionalPlugin, out baseFolder)!;

					// Update our module map
					if (projectFiles.Count == 1)
					{
						lock (ModuleToEditorProjectFileMap)
						{
							ModuleToEditorProjectFileMap[curModuleFile] = projectFiles[0];
						}
					}
					else
					{
						Debug.Assert(AllowMultiModuleReference, "ProjectFileGenerator assert", $"Unexpected multi projects for module {curModuleFile.GetFileName()}");
						// e.g. QAGame module would be add to both QAGame.xcodeproj and QAGameEditor.xcodeproj, use the game project for module map, this way IOS workspace can have indexing
						ProjectFile? editorProjectFile = projectFiles.FirstOrDefault(x => x.ProjectTargets.Any(x => x.TargetRules!.Type == TargetType.Game));
						// if no game, then try client
						editorProjectFile ??= projectFiles.FirstOrDefault(x => x.ProjectTargets.Any(x => x.TargetRules!.Type == TargetType.Client));
						if (editorProjectFile != null)
						{
							lock (ModuleToEditorProjectFileMap)
							{
								ModuleToEditorProjectFileMap[curModuleFile] = editorProjectFile;
							}
						}
						else
						{
							logger.LogWarning("No suitable project found for {Module}", curModuleFile.GetFileName());
						}
					}
					projectFiles.ForEach(x => x.IsGeneratedProject = true);

					// Only search subdirectories for non-external modules.  We don't want to add all of the source and header files
					// for every third-party module, unless we were configured to do so.
					bool searchSubdirectories = !isThirdPartyModule || gatherThirdPartySource;

					// Find all of the source files (and other files) and add them to the project
					List<FileReference> foundFiles = SourceFileSearch.FindModuleSourceFiles(curModuleFile, searchSubdirectories: searchSubdirectories);
					// remove any target files, they are technically not part of the module and are explicitly added when the project is created
					foundFiles.RemoveAll(f => f.FullName.EndsWith(".Target.cs", StringComparison.Ordinal));

					lock (moduleToAdditionalPlugin)
					{
						if (moduleToAdditionalPlugin.TryGetValue(curModuleFile, out AdditionalPluginData value))
						{
							value.ModuleToSourceFiles[curModuleFile] = foundFiles;
							return;
						}
					}

					foreach (ProjectFile projectFile in projectFiles)
					{
						lock (projectFile)
						{
							if (!projectFile.Contains(curModuleFile))
							{
								// Skip if already added
								projectFile.AddFilesToProject(foundFiles, baseFolder);
							}
						}

						bool added;
						// Check if there's a plugin directory here
						lock (projectsWithPlugins)
						{
							added = projectsWithPlugins.Add(projectFile);
						}
						if (added)
						{
							List<DirectoryReference> plugins = Unreal.GetExtensionDirs(baseFolder, "Plugins");
							if (plugins.Count > 0)
							{
								foreach (DirectoryReference pluginFolder in plugins)
								{
									// Add all the plugin files for this project
									foreach (FileReference pluginFileName in PluginsBase.EnumeratePlugins(pluginFolder))
									{
										if (!modProjects.Any(x => x.BaseDir == pluginFileName.Directory))
										{
											pluginsToAdd.Add((pluginFileName, baseFolder, projectFile));
										}
									}
								}
							}
						}
					}
				}
			});

			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan("AddPlugins");
				Parallel2.ForEach(pluginsToAdd, (rec) =>
				{
					AddPluginFilesToProject(rec.Item1, rec.Item2, rec.Item3);
				});
			}

			if (IncludeCppSource)
			{
				foreach ((DirectoryReference pluginDirectory, AdditionalPluginData pluginData) in additionalPluginsByDirectory)
				{
					foreach (FileReference referencingProject in pluginData.ReferencingProjects)
					{
						string projectToAddTo = referencingProject.GetFileNameWithoutExtension();
						// if we are making a project for each target, there won't be a project named for the game, so add it to the Editor project
						if (MakeProjectPerTarget)
						{
							string? defaultEditorTarget = GetProjectDefaultTargetNameForType(referencingProject.Directory, TargetType.Editor);
							projectToAddTo = defaultEditorTarget ?? projectToAddTo + "Editor";
						}
						ProjectFile projectFile = FindOrAddProjectHelper(projectToAddTo, referencingProject.Directory);
						FileReference? gameUProject = projectFileToUProjectFile.GetValueOrDefault(projectFile);
						if (gameUProject != null)
						{
							pluginData.PluginFiles.ForEach(pluginFile => AddPluginFilesToProject(pluginFile, projectFile.BaseDir, projectFile));
							foreach ((FileReference _, List<FileReference> moduleSourceFiles) in pluginData.ModuleToSourceFiles)
							{
								if (moduleSourceFiles != null && moduleSourceFiles.Count > 0)
								{
									projectFile.AddFilesToProject(moduleSourceFiles, projectFile.BaseDir);
								}
							}
						}
					}
				}
			}
		}

		private void AddPluginFilesToProject(FileReference pluginFileName, DirectoryReference baseFolder, ProjectFile projectFile)
		{
			// Add the .uplugin file
			lock (projectFile)
			{
				projectFile.AddFileToProject(pluginFileName, baseFolder);
			}

			DirectoryItem pluginDir = DirectoryItem.GetItemByDirectoryReference(pluginFileName.Directory);

			// Add plugin config files if we have any
			if (IncludeConfigFiles)
			{
				if (pluginDir.TryGetDirectory("Config", out DirectoryItem? pluginConfigDirectory))
				{
					List<FileReference> files = SourceFileSearch.FindFiles(pluginConfigDirectory);
					lock (projectFile)
					{
						projectFile.AddFilesToProject(files, baseFolder);
					}
				}
			}

			// Add plugin "resource" files if we have any
			if (pluginDir.TryGetDirectory("Resources", out DirectoryItem? pluginResourcesFolder))
			{
				List<FileReference> files = SourceFileSearch.FindFiles(pluginResourcesFolder);
				lock (projectFile)
				{
					projectFile.AddFilesToProject(files, baseFolder);
				}
			}

			// Add plugin shader files if we have any
			if (pluginDir.TryGetDirectory("Shaders", out DirectoryItem? pluginShadersFolder))
			{
				List<FileReference> files = SourceFileSearch.FindFiles(pluginShadersFolder);
				lock (projectFile)
				{
					projectFile.AddFilesToProject(files, baseFolder);
				}
			}

			// Add plugin Verse files from the Content directory if we have any.
			// We filter by extension here rather than using FindFiles because Content
			// directories can contain large binary assets that should not be added.
			if (pluginDir.TryGetDirectory("Content", out DirectoryItem? pluginContentFolder))
			{
				List<FileReference> files = FindVerseFilesInDirectory(pluginContentFolder);
				if (files.Count > 0)
				{
					lock (projectFile)
					{
						projectFile.AddFilesToProject(files, baseFolder);
					}
				}
			}
		}

		private static readonly string[] s_verseFileExtensions = [".verse", ".versetest", ".vmodule", ".vproject"];

		private static List<FileReference> FindVerseFilesInDirectory(DirectoryItem directory, bool fullRecurse = false)
		{
			List<FileReference> result = [];
			foreach (FileItem file in directory.EnumerateFiles())
			{
				foreach (string ext in s_verseFileExtensions)
				{
					if (file.Name.EndsWith(ext, StringComparison.OrdinalIgnoreCase))
					{
						result.Add(file.Location);
						break;
					}
				}
			}
			foreach (DirectoryItem subDir in directory.EnumerateDirectories())
			{
				// When scanning from a Content root, only descend into subdirectories
				// named "Verse" to avoid traversing large asset trees (Textures, Materials,
				// etc.). Once inside a Verse subtree, recurse fully.
				if (fullRecurse || subDir.Name.Equals("Verse", StringComparison.OrdinalIgnoreCase))
				{
					result.AddRange(FindVerseFilesInDirectory(subDir, fullRecurse: true));
				}
			}
			return result;
		}

		private ProjectFile FindOrAddProjectHelper(string inProjectFileNameBase, DirectoryReference inBaseFolder)
		{
			// Setup a project file entry for this module's project.  Remember, some projects may host multiple modules!
			FileReference projectFileName = FileReference.Combine(IntermediateProjectFilesDirectory, inProjectFileNameBase + ProjectFileExtension);
			return FindOrAddProject(projectFileName, inBaseFolder);
		}

		private List<ProjectFile> FindProjectsForModule(FileReference curModuleFile, List<(FileReference, DirectoryReference, ProjectDescriptor, DirectoryReference)> allGames, Dictionary<FileReference, ProjectFile> programProjects, List<ProjectFile> modProjects, Dictionary<FileReference, AdditionalPluginData> moduleToAdditionalPlugin, out DirectoryReference baseFolder)
		{
			// Starting at the base directory of the module find a project which has the same directory as base, walking up the directory hierarchy until a match is found

			List<ProjectFile> foundProjects = [];
			DirectoryReference path = curModuleFile.Directory;
			bool isTemporaryModule = path.ContainsName("Intermediate", 0);
			string moduleName = curModuleFile.GetFileNameWithoutAnyExtensions();

			while (!path.IsRootDirectory())
			{
				// Check if this module is under any program project base folder. This comes before the game check so a program
				// target in <game>/Source gets its same-named module (in <game>/Source/<Module>), instead of the game project.
				if (programProjects != null)
				{
					foreach (ProjectFile programProject in programProjects.Values)
					{
						// program name needs to matche module name, e.g. to prevent FortniteGame being added to FortniteContentSentry
						if (path == programProject.BaseDir && programProject.ProjectFilePath.GetFileNameWithoutAnyExtensions() == moduleName)
						{
							baseFolder = programProject.BaseDir;
							foundProjects.Add(programProject);
							return foundProjects;
						}
					}
				}

				// Figure out which game project this target belongs to
				foreach ((FileReference game, DirectoryReference gameDir, ProjectDescriptor gameDescriptor, DirectoryReference sourceDir) in allGames)
				{
					// the source and the actual game directory are conceptually the same
					if (path == gameDir || path == sourceDir)
					{
						FileReference projectInfo = game;
						baseFolder = projectInfo.Directory;

						// if we are in SingleTargetMode, then skip this and just put it into the project's projet
						if (MakeProjectPerTarget && !isTemporaryModule)
						{
							if (SingleTargetName != null)
							{
								foundProjects.Add(FindOrAddProjectHelper(SingleTargetName, baseFolder));
								return foundProjects;
							}

							ModuleDescriptor? curModuleDescriptor = gameDescriptor.Modules?.FirstOrDefault(x => x.Name == moduleName);

							// find the project that the module is under, and has a TargetType target (useful with MakeProjectPerTarget)
							foreach (Lazy<ProjectFile> pair in ProjectFileMap.Values)
							{
								FileReference targetFile = ((ProjectTarget)pair.Value.ProjectTargets[0]).TargetFilePath;
								bool isTemporaryTarget = targetFile.ContainsName("Intermediate", 0);

								// check if the TargetFile is under <project>/Source, or under <project>/Intermediate/Source
								if ((!isTemporaryTarget && targetFile.Directory.ParentDirectory == path) ||
									(isTemporaryTarget && targetFile.Directory.ParentDirectory!.ParentDirectory == path))
								{
									if (curModuleDescriptor != null
										&& new[] { ModuleHostType.Editor, ModuleHostType.EditorNoCommandlet, ModuleHostType.EditorAndProgram }.Contains(curModuleDescriptor.Type))
									{
										// if this module is for editor, then only add it to the editor project
										if (pair.Value.ProjectTargets.Any(x => x.TargetRules!.Type == TargetType.Editor))
										{
											foundProjects.Add(pair.Value);
										}
									}
									else
									{
										// plugins and game/client modules add into both editor and game/client projects
										if (pair.Value.ProjectTargets.Any(x => (x.TargetRules!.Type == TargetType.Editor) || (x.TargetRules!.Type == TargetType.Client) || (x.TargetRules!.Type == TargetType.Game)))
										{
											foundProjects.Add(pair.Value);
										}
									}
								}
							}
							if (foundProjects.Count > 0)
							{
								if (AllowMultiModuleReference)
								{
									return foundProjects;
								}
								else
								{
									return [foundProjects[0]];
								}
							}
						}
						else
						{
							foundProjects.Add(FindOrAddProjectHelper(projectInfo.GetFileNameWithoutExtension(), baseFolder));
							return foundProjects;
						}
					}
				}
				// Check if it's a mod
				foreach (ProjectFile modProject in modProjects)
				{
					if (path == modProject.BaseDir)
					{
						baseFolder = modProject.BaseDir;
						foundProjects.Add(modProject);
						return foundProjects;
					}
				}

				// check for engine, or platform extension engine folders
				foreach (DirectoryReference extensionDir in Unreal.GetExtensionDirs(Unreal.EngineDirectory))
				{
					if (path == extensionDir)
					{
						baseFolder = Unreal.EngineDirectory;
						foundProjects.Add(FindOrAddProjectHelper(EngineEditorProjectFileNameBase, baseFolder));
						return foundProjects;
					}
				}

				// no match found, lets search the parent directory
				path = path.ParentDirectory!;
			}

			if (moduleToAdditionalPlugin.TryGetValue(curModuleFile, out AdditionalPluginData pluginData))
			{
				FileReference projectFileRef = pluginData.ReferencingProjects[0];
				baseFolder = projectFileRef.Directory;

				string projectToAddTo = projectFileRef.GetFileNameWithoutExtension();
				// if we are making a project for each target, there won't be a project named for the game, so add it to the Editor project
				if (MakeProjectPerTarget)
				{
					string? defaultEditorTarget = GetProjectDefaultTargetNameForType(baseFolder, TargetType.Editor);
					projectToAddTo = defaultEditorTarget ?? projectToAddTo + "Editor";
				}
				foundProjects.Add(FindOrAddProjectHelper(projectToAddTo, baseFolder));
				return foundProjects;
			}

			throw new BuildException("Found a module file (" + curModuleFile + ") that did not exist within any of the known game folders or other source locations");
		}

		/// <summary>
		/// Creates project entries for all known targets (*.Target.cs files)
		/// </summary>
		/// <param name="platformProjectGenerators">The registered platform project generators</param>
		/// <param name="allGames">All game folders</param>
		/// <param name="allTargetFiles">All the target files to add</param>
		/// <param name="arguments">The commandline arguments used</param>
		/// <param name="engineProjects">The engine projects we created</param>
		/// <param name="gameProjects">Map of game folder name to all of the game projects we created</param>
		/// <param name="projectFileToUProjectFile">Map of generated Project File to the .uproject file for a given game.</param>
		/// <param name="programProjects">Map of program names to all of the program projects we created</param>
		/// <param name="rulesAssemblies">Map of RuleAssemblies to their base folders</param>
		/// <param name="logger">Logger for output</param>
		protected void AddProjectsForAllTargets(
			PlatformProjectGeneratorCollection platformProjectGenerators,
			List<FileReference> allGames,
			List<FileReference> allTargetFiles,
			string[] arguments,
			List<ProjectFile> engineProjects,
			List<ProjectFile> gameProjects,
			Dictionary<ProjectFile, FileReference> projectFileToUProjectFile,
			Dictionary<FileReference, ProjectFile> programProjects,
			Dictionary<RulesAssembly, DirectoryReference> rulesAssemblies,
			ILogger logger)
		{
			// Separate the .target.cs files that are platform extension specializations, per target name. These will be added alongside their base target.cs
			HashSet<FileReference> allSubTargetFiles;
			Dictionary<string, List<FileReference>> allSubTargetFilesPerTarget;
			GetPlatformSpecializationsSubTargetsForAllTargets(allTargetFiles, out allSubTargetFiles, out allSubTargetFilesPerTarget);

			// Get some standard directories
			//DirectoryReference EngineSourceProgramsDirectory = DirectoryReference.Combine(Unreal.EngineSourceDirectory, "Programs");

			// Keep a cache of the default editor target for each project so that we don't have to interrogate the configs for each target
			Dictionary<string, string?> defaultProjectEditorTargetCache = [];

			ProjectTargetCatalogPolicy policy = TargetCatalogPolicy;
			CommandLineArguments? CreateTargetArguments() => policy.PassTargetArguments ? new CommandLineArguments(GetTargetArguments(arguments)) : null;

			RulesAssembly engineRulesAssembly = RulesCompiler.CreateEngineRulesAssembly(false, false, false, logger);

			List<FileReference> allTargetsExceptSubTargets = [.. allTargetFiles.Except(allSubTargetFiles)];

			Dictionary<FileReference, (
				TargetRules TargetRulesObject,
				string ProjectFileNameBase,
				DirectoryReference? GameFolder,
				string TargetName,
				bool IsProgramTarget,
				bool IsEngineTarget,
				RulesAssembly RulesAssembly,
				FileReference? CheckProjectFile,
				bool IsHybridContentOnlyProject)> targetInfos = [];

			List<FileReference> unprocessedGameProjects = [.. allGames];

			// We will create the projects in two steps because CreateProjectRulesAssemly is very expensive and trigger c# compiler etc.
			// .. so first part need to run in parallel. Second part must be in order so TargetInfos dictionary will store info created in first step and used in second step

			// First step
			Parallel2.ForEach(allTargetsExceptSubTargets, (targetFilePath) =>
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan(targetFilePath.GetFileNameWithoutAnyExtensions());

				TargetRules targetRulesObject;
				string projectFileNameBase;
				DirectoryReference? gameFolder = null;
				string targetName;
				bool isProgramTarget = false;
				bool isEngineTarget = false;
				FileReference? checkProjectFile;

				{
					targetName = targetFilePath.GetFileNameWithoutAnyExtensions();       // Remove both ".cs" and ".Target"

					// Check to see if this is an Engine target.  That is, the target is located under the "Engine" folder
					bool wantProjectFileForTarget = true;
					bool forceProgramInProject = false;

					if (targetFilePath.IsUnderDirectory(Unreal.EngineDirectory))
					{
						// This is an engine target
						isEngineTarget = true;

						// if we are generating projects for a single game project, then we want the target, independent of bIncludeEngine flags
						if (DoesProgramMatchOnlyGameProject(targetFilePath))
						{
							wantProjectFileForTarget = true;
							forceProgramInProject = true;
						}
						else if (Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source/Programs").Any(x => targetFilePath.IsUnderDirectory(x)))
						{
							wantProjectFileForTarget = IncludeEnginePrograms;
						}
						else if (Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source").Any(x => targetFilePath.IsUnderDirectory(x)))
						{
							wantProjectFileForTarget = IncludeEngineSource;
						}
					}

					if (!wantProjectFileForTarget)
					{
						return;
					}

					RulesAssembly rulesAssembly = engineRulesAssembly;

					checkProjectFile = FindRulesProjectFile(targetFilePath, allGames, OnlyGameProject, forceProgramInProject, policy.UseOnlyGameProjectForMatchingPrograms);

					if (checkProjectFile == null)
					{
						// Record the Engine assembly, and any parent assemblies (varies e.g. Rules, ProgramRules, MarketplaceRules)
						lock (rulesAssemblies)
						{
							if (!rulesAssemblies.ContainsKey(rulesAssembly))
							{
								RulesAssembly? nextAssembly = rulesAssembly;
								do
								{
									rulesAssemblies.Add(nextAssembly, Unreal.EngineDirectory);
								} while ((nextAssembly = nextAssembly.Parent) != null);
							}
						}
					}
					else
					{
						rulesAssembly = RulesCompiler.CreateProjectRulesAssembly(checkProjectFile, false, false, false, logger);
						// Recording of game rule assemblies happens after BaseFolder has been computed

						lock (unprocessedGameProjects)
						{
							unprocessedGameProjects.Remove(checkProjectFile);
						}
					}

					// Create target rules for all of the platforms and configuration combinations that we want to enable support for.
					// Just use the current platform as we only need to recover the target type and both should be supported for all targets...
					targetRulesObject = rulesAssembly.CreateTargetRules(targetName, BuildHostPlatform.Current.Platform, UnrealTargetConfiguration.Development, null, checkProjectFile, CreateTargetArguments(), logger, false, TargetRulesValidationOptions.ValidateTargetAndSDK, policy.IntermediateEnvironment, GenerationContext);

					if (targetRulesObject.Type == TargetType.Program || (policy.HonorGenerateProgramProject && targetRulesObject.bGenerateProgramProject))
					{
						if (!forceProgramInProject && !IncludeEnginePrograms && isEngineTarget)
						{
							return;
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
							throw new BuildException("Found a non-engine target file (" + targetFilePath + ") that did not exist within any of the known game folders");
						}
						gameFolder = projectInfo.Directory;
						projectFileNameBase = projectInfo.GetFileNameWithoutExtension();
					}

					bool isHybridContentOnlyProject = checkProjectFile != null && NativeProjects.IsHybridContentOnlyProject(checkProjectFile, out string? _, logger);

					lock (targetInfos)
					{
						targetInfos.Add(targetFilePath, (targetRulesObject, projectFileNameBase, gameFolder, targetName, isProgramTarget, isEngineTarget, rulesAssembly, checkProjectFile, isHybridContentOnlyProject));
					}
				}
			});

			// when using MakeProjectPerTarget, the name of the on-disk project file will be named after the target's Name
			// property. This can conflict if, say, a game has a target that uses the same name as an Engine project, since both
			// will generate projects with the same name. This looks for conflicts, and lower down in this function, will
			// use the .Target.cs filename instead of the target's Name property, for the project name (as seen on disk and in the
			// solution).
			Dictionary<FileReference, string> perTargetProjectNames = [];
			if (MakeProjectPerTarget)
			{
				// for each project, remember the name to use below (either TargetRules.Name or TargetInfo.TargetName), after grouping by Name
				foreach (IGrouping<string, FileReference> group in targetInfos.ToLookup(x => x.Value.TargetRulesObject.Name, x => x.Key, StringComparer.OrdinalIgnoreCase))
				{
					bool nameIsUnique = group.Count() == 1;
					foreach (FileReference targetFile in group)
					{
						perTargetProjectNames[targetFile] = nameIsUnique ? group.Key : targetInfos[targetFile].TargetName;
					}
				}

				// an edge case can happen that we will error out on, where using the filename can also conflict, but we don't support that, so throw)
				//   Engine/A.Target.cs / Name = A
				//   Engine/B.Target.cs / Name = A
				//   Lyra/B.Target.cs / Name = B
				foreach (IGrouping<string, FileReference> collision in perTargetProjectNames.ToLookup(x => x.Value, x => x.Key, StringComparer.OrdinalIgnoreCase).Where(x => x.Count() > 1))
				{
					throw new BuildException("Multiple targets would generate the project file {0}: {1}. Target files must have distinct base names, and a TargetRules.Name override must not collide with another target's file base name.", GetProjectLocation(collision.Key), String.Join(", ", collision));
				}
			}

			// Second step
			foreach (FileReference targetFilePath in allTargetsExceptSubTargets)
			{
				if (!targetInfos.ContainsKey(targetFilePath))
				{
					continue;
				}

				(
				TargetRules targetRulesObject,
				string projectFileNameBase,
				DirectoryReference? gameFolder,
				string targetName,
				bool isProgramTarget,
				bool isEngineTarget,
				RulesAssembly rulesAssembly,
				FileReference? checkProjectFile,
				bool isHybridContentOnlyProject
				) = targetInfos[targetFilePath];

				FileReference projectFilePath;
				DirectoryReference baseFolder;

				if (MakeProjectPerTarget)
				{
					projectFilePath = GetProjectLocation(perTargetProjectNames[targetFilePath]);
				}
				else
				{
					// Look at the project engine config to see if it has specified a default editor target
					FileReference projectLocation = GetProjectLocation(projectFileNameBase);
					string? defaultEditorTarget = null;

					lock (defaultProjectEditorTargetCache)
					{
						if (!defaultProjectEditorTargetCache.TryGetValue(projectFileNameBase, out defaultEditorTarget))
						{
							if (gameFolder != null && policy.UseDefaultEditorTarget)
							{
								defaultEditorTarget = GetProjectDefaultTargetNameForType(gameFolder, TargetType.Editor);
							}

							defaultProjectEditorTargetCache.Add(projectFileNameBase, defaultEditorTarget);
						}
					}

					// Get the suffix to use for this project file. If we have multiple targets of the same type, we'll have to split them out into separate IDE project files.
					string? generatedProjectName = targetRulesObject.GeneratedProjectName;
					if (generatedProjectName == null)
					{
						Lazy<ProjectFile>? existingProjectFile;
						// We should create a separate project for targets which aren't the default for this target type.
						// Note that we currently only support changing the default editor target and not any other types, so
						// if we aren't an editor, we'll just fall back to previous behavior and assume the first one we encounter
						// should be added to the main project
						bool isDefaultTargetForType = (defaultEditorTarget == null) || (targetRulesObject.Type != TargetType.Editor) || (targetRulesObject.Name == defaultEditorTarget);
						isDefaultTargetForType &= !targetRulesObject.bExplicitTargetForType;
						if (!isDefaultTargetForType || (ProjectFileMap.TryGetValue(projectLocation, out existingProjectFile) && existingProjectFile.Value.ProjectTargets.Any(x => x.TargetRules!.Type == targetRulesObject.Type)))
						{
							generatedProjectName = targetRulesObject.Name;
						}
						else
						{
							generatedProjectName = projectFileNameBase;
						}
					}

					// @todo projectfiles: We should move all of the Target.cs files out of sub-folders to clean up the project directories a bit (e.g. GameUncooked folder)
					projectFilePath = GetProjectLocation(generatedProjectName);
					if (targetRulesObject.Type == TargetType.Game || targetRulesObject.Type == TargetType.Client || targetRulesObject.Type == TargetType.Server)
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
				}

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

					lock (rulesAssemblies)
					{
						rulesAssemblies.TryAdd(rulesAssembly, baseFolder);
					}
				}

				ProjectFile projectFile = FindOrAddProject(projectFilePath, baseFolder);
				projectFile.IsForeignProject = checkProjectFile != null && !NativeProjectsBase.IsNativeProject(checkProjectFile, logger);
				projectFile.IsGeneratedProject = true;
				projectFile.IsStubProject = Unreal.IsProjectInstalled();
				projectFile.IsHybridContentOnlyProject = isHybridContentOnlyProject;
				if (targetRulesObject.bBuildInSolutionByDefault.HasValue)
				{
					projectFile.ShouldBuildByDefaultForSolutionTargets = targetRulesObject.bBuildInSolutionByDefault.Value;
				}

				// Add the project to the right output list
				if (isProgramTarget)
				{
					programProjects[targetFilePath] = projectFile;
				}
				else if (isEngineTarget)
				{
					// if we want only one project for all types, then remove any previous ones
					if (MakeProjectPerTarget == false)
					{
						engineProjects.Clear();
					}
					engineProjects.Add(projectFile);

					if (Unreal.IsEngineInstalled())
					{
						// Allow engine projects to be created but not built for Installed Engine builds
						projectFile.IsForeignProject = false;
						projectFile.IsGeneratedProject = true;
						projectFile.IsStubProject = true;
					}
				}
				else
				{
					if (!gameProjects.Contains(projectFile))
					{
						gameProjects.Add(projectFile);

						// Add the .uproject file for this game/template
						FileReference uprojectFilePath = FileReference.Combine(baseFolder, projectFileNameBase + ".uproject");
						if (FileReference.Exists(uprojectFilePath))
						{
							projectFile.AddFileToProject(uprojectFilePath, baseFolder);
							projectFileToUProjectFile.Add(projectFile, uprojectFilePath);
						}
						else
						{
							throw new BuildException("Not expecting to find a game with no .uproject file.  File '{0}' doesn't exist", uprojectFilePath);
						}
					}
				}

				foreach (Project existingProjectTarget in projectFile.ProjectTargets)
				{
					if (existingProjectTarget.TargetRules!.Type == targetRulesObject.Type)
					{
						// Include both target files: the rules type names alone do not identify which .Target.cs files collided.
						throw new BuildException("Not expecting project {0} to already have a target rules of with configuration name {1} ({2}, from {3}) while trying to add: {4} (from {5})", projectFilePath, targetRulesObject.Type.ToString(), existingProjectTarget.TargetRules.ToString(), (existingProjectTarget as ProjectTarget)?.TargetFilePath?.ToString() ?? "unknown target file", targetRulesObject.ToString(), targetFilePath);
					}

					// Not expecting to have both a game and a program in the same project.  These would alias because we share the project and solution configuration names (just because it makes sense to)
					if ((existingProjectTarget.TargetRules.Type == TargetType.Game && targetRulesObject.Type == TargetType.Program) ||
						(existingProjectTarget.TargetRules.Type == TargetType.Program && targetRulesObject.Type == TargetType.Game))
					{
						throw new BuildException("Not expecting project {0} to already have a Game/Program target ({1}) associated with it while trying to add: {2}", projectFilePath, existingProjectTarget.TargetRules.ToString(), targetRulesObject.ToString());
					}
				}

				ProjectTarget projectTarget = new(
						targetFilePath: targetFilePath,
						projectFilePath: projectFilePath,
						unrealProjectFilePath: checkProjectFile,
						targetRules: targetRulesObject,
						supportedPlatforms: [.. targetRulesObject.GetSupportedPlatforms().Where(
												x => UEBuildPlatform.TryGetBuildPlatform(x, out UEBuildPlatform? _) &&
												(!policy.ExcludeMonolithicPlatformsOfModularTargets || targetRulesObject.LinkType != TargetLinkType.Modular || !UEBuildPlatform.PlatformRequiresMonolithicBuilds(x))
												)],
						createRulesDelegate: (platform, configuration) => rulesAssembly.CreateTargetRules(targetName, platform, configuration, null, checkProjectFile, CreateTargetArguments(), logger, false, TargetRulesValidationOptions.ValidateNothing, policy.IntermediateEnvironment, targetRulesObject.GenerationContext),
						createRulesDelegateWithArch: (platform, configuration, arch) => rulesAssembly.CreateTargetRules(targetName, platform, configuration, new(arch), checkProjectFile, CreateTargetArguments(), logger, false, TargetRulesValidationOptions.ValidateNothing, policy.IntermediateEnvironment, targetRulesObject.GenerationContext)
					);

				projectFile.ProjectTargets.Add(projectTarget);

				// Make sure the *.Target.cs file is in the project.
				projectFile.AddFileToProject(targetFilePath, baseFolder);

				// Add all matching *_<platform>.Target.cs to the same folder
				if (allSubTargetFilesPerTarget.TryGetValue(targetName, out List<FileReference>? value))
				{
					projectFile.AddFilesToProject(value, baseFolder);
				}
				logger.LogDebug("Generating target {Target} for {Project}", targetRulesObject.Type.ToString(), projectFilePath);
			}

			// if we allow content only projects, we assume anything that wasn't processed above is content-only, because it would have had a target 
			if (AllowContentOnlyProjects)
			{
				foreach (FileReference contentOnlyGameProject in unprocessedGameProjects)
				{
					string projectName = contentOnlyGameProject.GetFileNameWithoutAnyExtensions();
					// only allow ContentOnly projects when using -project= - for now
					if (OnlyGameProject == null || OnlyGameProject != contentOnlyGameProject)
					{
						continue;
					}

					// hook up to the engine target(s)
					foreach (ProjectFile engineProject in engineProjects)
					{
						ProjectFile? projectFile = null;
						foreach (Project engineTarget in engineProject.ProjectTargets)
						{
							if (MakeProjectPerTarget)
							{
								// don't append Game suffix to the ContentOnly game target names, so the default case has the target/product named after the BP project name
								// @note if this changes, see ApplePlatform.MakeContentOnlyTargetName
								string targetTypeSuffix = /*EngineTarget.TargetRules!.Type == TargetType.Game ? "" :*/ engineTarget.TargetRules!.Type.ToString();
								projectFile = FindOrAddProject(GetProjectLocation($"{projectName}{targetTypeSuffix}"), contentOnlyGameProject.Directory);
							}
							else
							{
								projectFile ??= FindOrAddProject(GetProjectLocation(projectName), contentOnlyGameProject.Directory);
							}

							projectFile.IsForeignProject = true;
							projectFile.IsGeneratedProject = true;
							projectFile.IsStubProject = false;
							projectFile.IsContentOnlyProject = true;

							// reuse the engine target directly, anything else needed specially will be handled by the projet generator
							projectFile.ProjectTargets.Add(engineTarget);
							gameProjects.Add(projectFile);
						}
					}
				}
			}
		}

		/// <summary>
		/// Finds the project whose rules assembly creates the rules of a target
		/// </summary>
		/// <param name="targetFile">The target file</param>
		/// <param name="allGames">All game projects</param>
		/// <param name="onlyGameProject">The project given with -project=, or null</param>
		/// <param name="forceProgramInProject">Whether the target is a program that matches the -project= program project</param>
		/// <param name="useOnlyGameProjectForMatchingPrograms">Whether a matching program under no game folder takes the -project= project</param>
		/// <returns>The project, or null for the engine rules assembly</returns>
		internal static FileReference? FindRulesProjectFile(FileReference targetFile, List<FileReference> allGames, FileReference? onlyGameProject, bool forceProgramInProject, bool useOnlyGameProjectForMatchingPrograms)
		{
			FileReference? checkProjectFile = allGames.FirstOrDefault(x => targetFile.IsUnderDirectory(x.Directory));
			// A program's target file can be outside its .uproject directory, so use the -project= program's project, or look the project up by name
			if (checkProjectFile == null && forceProgramInProject && useOnlyGameProjectForMatchingPrograms)
			{
				checkProjectFile = onlyGameProject;
			}
			if (checkProjectFile == null && targetFile.ContainsName("Programs", 0))
			{
				string baseName = targetFile.GetFileNameWithoutAnyExtensions();
				checkProjectFile = allGames.FirstOrDefault(x => x.GetFileNameWithoutAnyExtensions().Equals(baseName, StringComparison.OrdinalIgnoreCase));
			}
			return checkProjectFile;
		}

		/// <summary>
		/// Adds separate project files for all mods
		/// </summary>
		/// <param name="gameProjects">List of game project files</param>
		/// <param name="modProjects">Receives the list of mod projects on success</param>
		protected void AddProjectsForMods(List<ProjectFile> gameProjects, List<ProjectFile> modProjects)
		{
			// Find all the mods for game projects
			if (gameProjects.Count == 1)
			{
				ProjectFile gameProject = gameProjects.First();
				foreach (PluginInfo pluginInfo in Plugins.ReadProjectPlugins(gameProject.BaseDir))
				{
					if (pluginInfo.Descriptor.Modules != null && pluginInfo.Descriptor.Modules.Count > 0 && pluginInfo.Type == PluginType.Mod)
					{
						FileReference modProjectFilePath = FileReference.Combine(pluginInfo.Directory, "Mods", pluginInfo.Name + ProjectFileExtension);

						ProjectFile modProjectFile = FindOrAddProject(modProjectFilePath, pluginInfo.Directory);
						modProjectFile.IsForeignProject = gameProject.IsForeignProject;
						modProjectFile.IsGeneratedProject = true;
						modProjectFile.IsStubProject = false;
						modProjectFile.ProjectTargets.AddRange(gameProject.ProjectTargets);

						AddPluginFilesToProject(pluginInfo.File, pluginInfo.Directory, modProjectFile);

						modProjects.Add(modProjectFile);
					}
				}
			}
		}

		/// <summary>
		/// Gets the location for a project file
		/// </summary>
		/// <param name="baseName">The base name for the project file</param>
		/// <returns>Full path to the project file</returns>
		protected virtual FileReference GetProjectLocation(string baseName)
		{
			return FileReference.Combine(IntermediateProjectFilesDirectory, baseName + ProjectFileExtension);
		}

		/// Adds shader source code to the specified project
		protected static void AddEngineShaderSource(ProjectFile engineProject)
		{
			// Setup a project file entry for this module's project.  Remember, some projects may host multiple modules!
			DirectoryReference shadersDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Shaders");
			if (DirectoryReference.Exists(shadersDirectory))
			{
				List<string> subdirectoryNamesToExclude = [];
				{
					// Don't include binary shaders in the project file.
					subdirectoryNamesToExclude.Add("Binaries");
					// We never want shader intermediate files in our project file
					subdirectoryNamesToExclude.Add("PDBDump");
					subdirectoryNamesToExclude.Add("WorkingDirectory");
				}

				engineProject.AddFilesToProject(SourceFileSearch.FindFiles(shadersDirectory, subdirectoryNamesToExclude), Unreal.EngineDirectory);
			}
		}

		/// Adds engine build infrastructure files to the specified project
		protected static void AddEngineBuildFiles(ProjectFile engineProject)
		{
			DirectoryReference buildDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Build");

			List<string> subdirectoryNamesToExclude = ["Receipts"];

			engineProject.AddFilesToProject(SourceFileSearch.FindFiles(buildDirectory, subdirectoryNamesToExclude), Unreal.EngineDirectory);
		}

		/// Adds engine documentation to the specified project
		protected void AddEngineDocumentation(ProjectFile engineProject, ILogger logger)
		{
			// NOTE: The project folder added here will actually be collapsed away later if not needed
			DirectoryReference documentationProjectDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Documentation");
			DirectoryReference documentationSourceDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Documentation", "Source");
			DirectoryInfo dirInfo = new(documentationProjectDirectory.FullName);
			if (dirInfo.Exists && DirectoryReference.Exists(documentationSourceDirectory))
			{
				logger.LogDebug("Adding documentation files...");

				List<string> subdirectoryNamesToExclude = [];
				{
					// We never want any of the images or attachment files included in our generated project
					subdirectoryNamesToExclude.Add("Images");
					subdirectoryNamesToExclude.Add("Attachments");

					// The API directory is huge, so don't include any of it
					subdirectoryNamesToExclude.Add("API");

					// Omit Javascript source because it just confuses the Visual Studio IDE
					subdirectoryNamesToExclude.Add("Javascript");
				}

				List<FileReference> documentationFiles = SourceFileSearch.FindFiles(documentationSourceDirectory, subdirectoryNamesToExclude);

				// Filter out non-English documentation files if we were configured to do so
				if (!_allDocumentationLanguages)
				{
					List<FileReference> filteredDocumentationFiles = [];
					foreach (FileReference documentationFile in documentationFiles)
					{
						bool passesFilter = true;
						if (documentationFile.FullName.EndsWith(".udn", StringComparison.InvariantCultureIgnoreCase))
						{
							string languageSuffix = Path.GetExtension(Path.GetFileNameWithoutExtension(documentationFile.FullName));
							if (!String.IsNullOrEmpty(languageSuffix) &&
								!languageSuffix.Equals(".int", StringComparison.OrdinalIgnoreCase))
							{
								passesFilter = false;
							}
						}

						if (passesFilter)
						{
							filteredDocumentationFiles.Add(documentationFile);
						}
					}
					documentationFiles = filteredDocumentationFiles;
				}

				engineProject.AddFilesToProject(documentationFiles, Unreal.EngineDirectory);
			}
			else
			{
				logger.LogDebug("Skipping documentation project... directory not found");
			}
		}

		/// <summary>
		/// Adds a new project file and returns an object that represents that project file (or if the project file is already known, returns that instead.)
		/// </summary>
		/// <param name="filePath">Full path to the project file</param>
		/// <param name="baseDir">Base directory for files in this project</param>
		/// <returns>Object that represents this project file in Unreal Build Tool</returns>
		public ProjectFile FindOrAddProject(FileReference filePath, DirectoryReference baseDir)
		{
			if (filePath == null)
			{
				throw new BuildException("Not valid to call FindOrAddProject() with an empty file path!");
			}

			bool added = false;
			Lazy<ProjectFile>? file;

			// Do we already have this project?
			lock (ProjectFileMap)
			{
				if (!ProjectFileMap.TryGetValue(filePath, out file))
				{
					// Add a new project file for the specified path
					file = new Lazy<ProjectFile>(AllocateProjectFile(filePath, baseDir));
					ProjectFileMap[filePath] = file;
					added = true;
				}
			}

			ProjectFile f = file.Value;

			if (added)
			{
				lock (GeneratedProjectFiles)
				{
					GeneratedProjectFiles.Add(f);
					AllProjectFilesModified = true;
				}
			}

			return f;
		}

		/// <summary>
		/// Allocates a generator-specific project file object
		/// </summary>
		/// <param name="initFilePath">Path to the project file</param>
		/// <param name="baseDir">The base directory for files within this project</param>
		/// <returns>The newly allocated project file object</returns>
		protected abstract ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir);

		/// <summary>
		/// Returns a list of all the known project files
		/// </summary>
		/// <returns>Project file list</returns>
		public List<ProjectFile> AllProjectFiles
		{
			get
			{
				//lock (GeneratedProjectFiles)
				{
					//lock (OtherProjectFiles)
					{
						if (AllProjectFilesModified)
						{
							_allProjectFilesCached.Clear();
							_allProjectFilesCached.AddRange(GeneratedProjectFiles);
							_allProjectFilesCached.AddRange(OtherProjectFiles);
							_allProjectFilesCached.Sort(static (a, b) => a.ProjectFilePath.CompareTo(b.ProjectFilePath));
							AllProjectFilesModified = false;
						}
						return _allProjectFilesCached;
					}
				}
			}
		}

		/// <summary>
		/// Writes the project files to disk
		/// </summary>
		/// <returns>True if successful</returns>
		protected virtual bool WriteProjectFiles(PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			using (ProgressWriter progress = new("Writing project files...", true, logger))
			{
				int totalProjectFileCount = GeneratedProjectFiles.Count + 1;    // +1 for the primary project file, which we'll save next

				GeneratedProjectFiles.Reverse(); // It is likely the biggest projects were added last

				int projectsFinished = 0;
				bool projectCreationFailed = false;
				Parallel2.ForEach(GeneratedProjectFiles, curProject =>
				{
					if (projectCreationFailed)
					{
						return;
					}

					using TelemetrySpan _ = UbtTracer.StartActiveSpan(curProject.ProjectFilePath.GetFileName());

					if (!curProject.WriteProjectFile(SupportedPlatforms, SupportedConfigurations, platformProjectGenerators, logger))
					{
						projectCreationFailed = true;
						return;
					}

					progress.Write(Interlocked.Increment(ref projectsFinished), totalProjectFileCount);
				});

				if (projectCreationFailed)
				{
					return false;
				}

				WritePrimaryProjectFile(UBTProject, platformProjectGenerators, logger);
				progress.Write(totalProjectFileCount, totalProjectFileCount);
			}

			return true;
		}

		/// <summary>
		/// Writes the primary project file (e.g. Visual Studio Solution file)
		/// </summary>
		/// <param name="ubtProject">The UnrealBuildTool project</param>
		/// <param name="platformProjectGenerators">The platform project file generators</param>
		/// <param name="logger"></param>
		/// <returns>True if successful</returns>
		protected abstract bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger);

		/// <summary>
		/// Writes any additional solution-wide debug files (e.g. UnrealVS hints)
		/// </summary>
		/// <param name="platformProjectGenerators">The platform project generators</param>
		/// <param name="intermediateProjectFilesPath">Intermediate project files folder</param>
		/// <param name="logger">Logger for output</param>
		protected virtual void WriteDebugSolutionFiles(PlatformProjectGeneratorCollection platformProjectGenerators, DirectoryReference intermediateProjectFilesPath, ILogger logger)
		{
		}

		/// <summary>
		/// Allows the generator to get additional info about all targets before the IntelliSense pass
		/// </summary>
		/// <param name="platformProjectGenerators">The platform project generators</param>
		/// <param name="targets">The project file and target of each target that the project files are generated for</param>
		/// <param name="logger">Logger for output</param>
		protected virtual void AddAdditionalNativeTargetInformation(PlatformProjectGeneratorCollection platformProjectGenerators, List<(ProjectFile, ProjectTarget)> targets, ILogger logger)
		{
		}

		private static readonly FrozenDictionary<string, string> s_newToLegacyFilenames = new Dictionary<string, string>(FileSystemReference.Comparer)
		{
			{"UE.sln", "UE5.sln"},
			{"UE.slnx", "UE5.slnx"},
			{"Automation_UE.sln", "Automation_UE5.sln"},
			{"Automation_UE.slnx", "Automation_UE5.slnx"},
		}.ToFrozenDictionary();

		private static void CheckForAndDeleteLegacyFiles(FileReference fileReference)
		{
			string fileName = fileReference.GetFileName();

			if (s_newToLegacyFilenames.TryGetValue(fileName, out string? legacyFileName))
			{
				FileReference toDelete = FileReference.Combine(fileReference.Directory, legacyFileName);
				try
				{
					FileReference.Delete(toDelete);
				}
				catch
				{
					// Best effort cleanup.
				}
			}
		}

		/// <summary>
		/// Deletes a file at a generated path that an earlier generation wrote and this one does not, along with its legacy name.
		/// </summary>
		/// <param name="fileReference">Exact generated path of the file</param>
		/// <param name="logger">Logger for output</param>
		protected static void DeleteStaleGeneratedFile(FileReference fileReference, ILogger logger)
		{
			CheckForAndDeleteLegacyFiles(fileReference);

			if (FileReference.Exists(fileReference))
			{
				logger.LogInformation("Deleting stale '{Path}'...", fileReference);
				try
				{
					FileReference.Delete(fileReference);
				}
				catch (Exception ex)
				{
					logger.LogInformation("Unable to delete '{Path}': {Message}", fileReference, ex.Message);
				}
			}
		}

		/// <summary>
		/// Resets all cached file and folder info after a clean, so that the file hash cache recreates the deleted folders and rewrites the deleted files instead of trusting entries for files that no longer exist
		/// </summary>
		internal static void ResetCachedFileInfoAfterClean() => DirectoryItem.ResetAllCachedInfo_SLOW();

		/// <summary>
		/// Gets the file hash cache mounted on a directory, shared with any other generator that uses the same directory at the same time
		/// </summary>
		/// <param name="directory">Directory that holds FileHashCache.bin</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>The file hash cache for the directory</returns>
		internal static FileHashCache AcquireFileHashCache(DirectoryReference directory, ILogger logger)
		{
			lock (s_fileHashCaches)
			{
				if (s_fileHashCaches.TryGetValue(directory, out (FileHashCache Cache, int Users) entry))
				{
					s_fileHashCaches[directory] = (entry.Cache, entry.Users + 1);
					return entry.Cache;
				}

				FileHashCache cache = new(warnOnNoPartition: false, backupModifiedFiles: false);
				cache.MountAll(directory, logger);
				s_fileHashCaches.Add(directory, (cache, 1));
				return cache;
			}
		}

		/// <summary>
		/// Releases a file hash cache from <see cref="AcquireFileHashCache"/>, and saves it when no other generator uses it
		/// </summary>
		/// <param name="directory">Directory the cache was acquired for</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Task that completes when the cache is saved</returns>
		internal static Task ReleaseFileHashCacheAsync(DirectoryReference directory, ILogger logger)
		{
			FileHashCache? cacheToSave = null;
			lock (s_fileHashCaches)
			{
				(FileHashCache Cache, int Users) entry = s_fileHashCaches[directory];
				if (entry.Users > 1)
				{
					s_fileHashCaches[directory] = (entry.Cache, entry.Users - 1);
				}
				else
				{
					s_fileHashCaches.Remove(directory);
					cacheToSave = entry.Cache;
				}
			}
			return cacheToSave?.SaveAllAsync(logger) ?? Task.CompletedTask;
		}

		/// <summary>
		/// Writes the specified string content to a file.  Before writing to the file, it loads the existing file (if present) to see if the contents have changed
		/// </summary>
		/// <param name="fileName">File to write</param>
		/// <param name="newFileContents">File content</param>
		/// <param name="logger"></param>
		/// <param name="inEncoding"></param>
		/// <returns>True if the file was saved, or if it didn't need to be overwritten because the content was unchanged</returns>
		public static bool WriteFileIfChanged(string fileName, string newFileContents, ILogger logger, Encoding? inEncoding = null)
		{
			CheckForAndDeleteLegacyFiles(new(fileName));

			if (Current != null && Current._fileHashCache != null)
			{
				// API is silly, we can discard the task because we pass `allowAsync: false`.
				_ = Current._fileHashCache.WriteFileIfChangedAsync(FileItem.GetItemByPath(fileName), newFileContents, logger, allowAsync: false);
				return true;
			}

			// Check to see if the file already exists, and if so, load it up
			string? loadedFileContent = null;
			bool fileAlreadyExists = File.Exists(fileName);
			if (fileAlreadyExists)
			{
				try
				{
					loadedFileContent = File.ReadAllText(fileName);
				}
				catch (Exception)
				{
					logger.LogInformation("Error while trying to load existing file {FileName}.  Ignored.", fileName);
				}
			}

			// Don't bother saving anything out if the new file content is the same as the old file's content
			bool fileNeedsSave = true;
			if (loadedFileContent != null)
			{
				bool ignoreProjectFileWhitespaces = true;
				if (ProjectFileComparer.CompareOrdinalIgnoreCase(loadedFileContent, newFileContents, ignoreProjectFileWhitespaces) == 0)
				{
					// Exact match!
					fileNeedsSave = false;
				}

				if (!fileNeedsSave)
				{
					logger.LogDebug("Skipped saving {Path} because contents haven't changed.", Path.GetFileName(fileName));
				}
			}

			if (fileNeedsSave)
			{
				// Save the file
				try
				{
					Directory.CreateDirectory(Path.GetDirectoryName(fileName)!);
					// Encoding.Default is UTF8 without bom
					File.WriteAllText(fileName, newFileContents, inEncoding ?? Encoding.Default);
					logger.LogDebug("Saved {Path}", Path.GetFileName(fileName));
				}
				catch (Exception ex)
				{
					// Unable to write to the project file.
					string message = String.Format("Error while trying to write file {0}.  The file is probably read-only.", fileName);
					logger.LogInformation("");
					logger.LogError("{Message}", message);
					throw new BuildException(ex, message);
				}
			}

			return true;
		}

		/// <summary>
		/// Adds the given project to the OtherProjects list
		/// </summary>
		/// <param name="inProject">The project to add</param>
		/// <param name="needsAllPlatformAndConfigurations"></param>
		/// <param name="forceDevelopmentConfiguration"></param>
		/// <param name="projectDeploys"></param>
		/// <param name="inSupportedPlatforms"></param>
		/// <param name="inSupportedConfigurations"></param>
		/// <returns>True if successful</returns>
		public void AddExistingProjectFile(ProjectFile inProject, bool needsAllPlatformAndConfigurations = false, bool forceDevelopmentConfiguration = false, bool projectDeploys = false, List<UnrealTargetPlatform>? inSupportedPlatforms = null, List<UnrealTargetConfiguration>? inSupportedConfigurations = null)
		{
			if (inProject.ProjectTargets.Count != 0)
			{
				throw new BuildException("Expecting existing project to not have any ProjectTargets defined yet.");
			}

			Project projectTarget = new([]);

			if (forceDevelopmentConfiguration)
			{
				projectTarget.ForceDevelopmentConfiguration = true;
			}
			projectTarget.ProjectDeploys = projectDeploys;

			if (needsAllPlatformAndConfigurations)
			{
				// Add all platforms
				projectTarget.ExtraSupportedPlatforms.AddRange(UnrealTargetPlatform.GetValidPlatforms());

				// Add all configurations
				foreach (UnrealTargetConfiguration curConfiguration in (UnrealTargetConfiguration[])Enum.GetValues(typeof(UnrealTargetConfiguration)))
				{
					projectTarget.ExtraSupportedConfigurations.Add(curConfiguration);
				}
			}
			else if (inSupportedPlatforms != null || inSupportedConfigurations != null)
			{
				if (inSupportedPlatforms != null)
				{
					// Add all explicitly specified platforms
					foreach (UnrealTargetPlatform curPlatfrom in inSupportedPlatforms)
					{
						projectTarget.ExtraSupportedPlatforms.Add(curPlatfrom);
					}
				}
				else
				{
					// Otherwise, add all platforms
					projectTarget.ExtraSupportedPlatforms.AddRange(UnrealTargetPlatform.GetValidPlatforms());
				}

				if (inSupportedConfigurations != null)
				{
					// Add all explicitly specified configurations
					foreach (UnrealTargetConfiguration curConfiguration in inSupportedConfigurations)
					{
						projectTarget.ExtraSupportedConfigurations.Add(curConfiguration);
					}
				}
				else
				{
					// Otherwise, add all configurations
					foreach (UnrealTargetConfiguration curConfiguration in (UnrealTargetConfiguration[])Enum.GetValues(typeof(UnrealTargetConfiguration)))
					{
						projectTarget.ExtraSupportedConfigurations.Add(curConfiguration);
					}
				}
			}
			else
			{
				bool foundDevelopmentConfig = false;
				bool foundDebugConfig = false;

				try
				{
					// Parse the project and check if UnrealEngine.csproj.props is imported
					bool configsFound = false;
					if (inProject is VCSharpProjectFile csProject && csProject.IsDotnetCoreOrDotnet5Plus())
					{
						configsFound = true;
						foundDevelopmentConfig = csProject.Configurations.Contains("Development");
						foundDebugConfig = csProject.Configurations.Contains("Debug");
					}

					// Parse the project and ensure both Development and Debug configurations are present
					if (!configsFound)
					{
						foreach (string config in XElement.Load(inProject.ProjectFilePath.FullName).Elements("{http://schemas.microsoft.com/developer/msbuild/2003}PropertyGroup")
										   .Where(node => node.Attribute("Condition") != null)
										   .Select(node => node.Attribute("Condition")!.ToString()))
						{
							configsFound = true;

							if (config.Contains("Development|", StringComparison.Ordinal))
							{
								foundDevelopmentConfig = true;
							}
							else if (config.Contains("Debug|", StringComparison.Ordinal))
							{
								foundDebugConfig = true;
							}
						}
					}

					// for a net core project the PropertyGroup namespace changes, so lets see if we can find if its a project like that, net core also provides a hand semicolon separated list of configurations.
					// This is optional and defaults to Debug;Release if not present which still means Development is not present
					// as such we we expect every proj to have configurations presents.
					if (!configsFound)
					{
						foreach (string config in XElement.Load(inProject.ProjectFilePath.FullName).Elements("PropertyGroup")
							.Elements("Configurations")
							.SelectMany(node => node.Value.Split(';'))
							.ToList())
						{
							if (config == "Development")
							{
								foundDevelopmentConfig = true;
							}
							else if (config == "Debug")
							{
								foundDebugConfig = true;
							}
						}
					}
				}
				catch
				{
					Trace.TraceError("Unable to parse existing project file {0}", inProject.ProjectFilePath.FullName);
				}

				if (!foundDebugConfig || !foundDevelopmentConfig)
				{
					throw new BuildException("Existing C# project {0} must contain a {1} configuration", inProject.ProjectFilePath.FullName, foundDebugConfig ? "Development" : "Debug");
				}

				// For existing project files, just support the default desktop platforms and configurations
				projectTarget.ExtraSupportedPlatforms.AddRange(Utils.GetPlatformsInClass(UnrealPlatformClass.Desktop));
				// Debug and Development only
				projectTarget.ExtraSupportedConfigurations.Add(UnrealTargetConfiguration.Debug);
				projectTarget.ExtraSupportedConfigurations.Add(UnrealTargetConfiguration.Development);
			}

			inProject.ProjectTargets.Add(projectTarget);

			// Existing projects must always have a GUID.  This will throw an exception if one isn't found.
			inProject.LoadGUIDFromExistingProject();

			lock (OtherProjectFiles)
			{
				OtherProjectFiles.Add(inProject);
				AllProjectFilesModified = true;
			}
		}

		/// <summary>
		/// Retrieves the user-set default target name for a given target type. This is used for cases where
		/// a target type can have multiple target names but only one is used for default builds.
		/// </summary>
		/// <param name="projectDirectory">The project directory to find the configuration files in</param>
		/// <param name="targetType">The target type to find a default value for.</param>
		/// <returns>The name of the default target, or null</returns>
		public static string? GetProjectDefaultTargetNameForType(DirectoryReference projectDirectory, TargetType targetType)
		{
			// For now, we only support editor targets.
			if (targetType != TargetType.Editor)
			{
				return null;
			}

			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectDirectory, BuildHostPlatform.Current.Platform);
			string? value;
			ini.TryGetValue("/Script/BuildSettings.BuildSettings", "DefaultEditorTarget", out value);
			return value;
		}

		public virtual string[] GetTargetArguments(string[] arguments)
		{
			// by default we do not forward any arguments to the targets
			return [];
		}

		/// The default project to be built for the solution.
		protected ProjectFile? DefaultProject;

		/// The project for UnrealBuildTool.  Note that when generating project files for installed builds, we won't have
		/// an UnrealBuildTool project at all.
		protected ProjectFile? UBTProject;

		/// List of platforms that we'll support in the project files
		protected List<UnrealTargetPlatform> SupportedPlatforms = [];

		/// List of build configurations that we'll support in the project files
		protected List<UnrealTargetConfiguration> SupportedConfigurations = [];

		/// Map of project file names to their project files.  This includes every single project file in memory or otherwise that
		/// we know about so far.  Note that when generating project files, this map may even include project files that we won't
		/// be including in the generated projects.
		protected readonly Dictionary<FileReference, Lazy<ProjectFile>> ProjectFileMap = [];// Dictionary<FileReference, ProjectFile>();

		/// List of project files that we'll be generating
		protected readonly List<ProjectFile> GeneratedProjectFiles = [];

		/// List of other project files that we want to include in a generated solution file, even though we
		/// aren't generating them ourselves.  Note that these may *not* always be C++ project files (e.g. C#)
		protected readonly List<ProjectFile> OtherProjectFiles = [];

		protected readonly List<ProjectFile> AutomationProjectFiles = [];

		protected readonly List<ProjectFile> UbtPluginProjectFiles = [];

		/// List of top-level folders in the primary project file
		protected PrimaryProjectFolder RootFolder;

		protected bool AllProjectFilesModified = true;
		private readonly List<ProjectFile> _allProjectFilesCached = [];
	}

	/// <summary>
	/// Helper class used for comparing the existing and generated project files.
	/// </summary>
	class ProjectFileComparer
	{
		//static readonly string GUIDRegexPattern = "(\\{){0,1}[0-9a-fA-F]{8}\\-[0-9a-fA-F]{4}\\-[0-9a-fA-F]{4}\\-[0-9a-fA-F]{4}\\-[0-9a-fA-F]{12}(\\}){0,1}";
		//static readonly string GUIDReplaceString = "GUID";

		/// <summary>
		/// Used by CompareOrdinalIgnoreWhitespaceAndCase to determine if a whitespace can be ignored.
		/// </summary>
		/// <param name="whitespace">Whitespace character.</param>
		/// <returns>true if the character can be ignored, false otherwise.</returns>
		static bool CanIgnoreWhitespace(char whitespace)
		{
			// Only ignore spaces and tabs.
			return whitespace == ' ' || whitespace == '\t';
		}

		/*
		/// <summary>
		/// Replaces all GUIDs in the project file with "GUID" text.
		/// </summary>
		/// <param name="ProjectFileContents">Contents of the project file to remove GUIDs from.</param>
		/// <returns>String with all GUIDs replaced with "GUID" text.</returns>
		static string StripGUIDs(string ProjectFileContents)
		{
			// Replace all GUIDs with "GUID" text.
			return System.Text.RegularExpressions.Regex.Replace(ProjectFileContents, GUIDRegexPattern, GUIDReplaceString);
		}
		*/

		/// <summary>
		/// Compares two project files ignoring whitespaces, case and GUIDs.
		/// </summary>
		/// <remarks>
		/// Compares two specified String objects by evaluating the numeric values of the corresponding Char objects in each string.
		/// Only space and tabulation characters are ignored. Ignores leading whitespaces at the beginning of each line and 
		/// differences in whitespace sequences between matching non-whitespace sub-strings.
		/// </remarks>
		/// <param name="strA">The first string to compare.</param>
		/// <param name="strB">The second string to compare. </param>
		/// <returns>An integer that indicates the lexical relationship between the two comparands.</returns>
		public static int CompareOrdinalIgnoreWhitespaceAndCase(string strA, string strB)
		{
			// Remove GUIDs before processing the strings.
			//StrA = StripGUIDs(StrA);
			//StrB = StripGUIDs(StrB);

			int indexA = 0;
			int indexB = 0;
			while (indexA < strA.Length && indexB < strB.Length)
			{
				char a = Char.ToLowerInvariant(strA[indexA]);
				char b = Char.ToLowerInvariant(strB[indexB]);
				if (Char.IsWhiteSpace(a) && Char.IsWhiteSpace(b) && CanIgnoreWhitespace(a) && CanIgnoreWhitespace(b))
				{
					// Skip whitespaces in both strings
					for (indexA++; indexA < strA.Length && Char.IsWhiteSpace(strA[indexA]) == true; indexA++)
					{
						;
					}

					for (indexB++; indexB < strB.Length && Char.IsWhiteSpace(strB[indexB]) == true; indexB++)
					{
						;
					}
				}
				else if (Char.IsWhiteSpace(a) && indexA > 0 && strA[indexA - 1] == '\n')
				{
					// Skip whitespaces in StrA at the beginning of each line
					for (indexA++; indexA < strA.Length && Char.IsWhiteSpace(strA[indexA]) == true; indexA++)
					{
						;
					}
				}
				else if (Char.IsWhiteSpace(b) && indexB > 0 && strB[indexB - 1] == '\n')
				{
					// Skip whitespaces in StrA at the beginning of each line
					for (indexB++; indexB < strB.Length && Char.IsWhiteSpace(strB[indexB]) == true; indexB++)
					{
						;
					}
				}
				else if (a != b)
				{
					return a - b;
				}
				else
				{
					indexA++;
					indexB++;
				}
			}
			// Check if we reached the end in both strings
			return (strA.Length - indexA) - (strB.Length - indexB);
		}

		/// <summary>
		/// Compares two project files ignoring case and GUIDs.
		/// </summary>
		/// <param name="strA">The first string to compare.</param>
		/// <param name="strB">The second string to compare. </param>
		/// <returns>An integer that indicates the lexical relationship between the two comparands.</returns>
		public static int CompareOrdinalIgnoreCase(string strA, string strB)
		{
			// Remove GUIDs before processing the strings.
			//StrA = StripGUIDs(StrA);
			//StrB = StripGUIDs(StrB);

			// Use simple ordinal comparison.
			return String.Compare(strA, strB, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Compares two project files ignoring case and GUIDs.
		/// </summary>
		/// <see cref="CompareOrdinalIgnoreWhitespaceAndCase"/>
		/// <param name="strA">The first string to compare.</param>
		/// <param name="strB">The second string to compare. </param>
		/// <param name="ignoreWhitespace">True if whitsapces should be ignored.</param>
		/// <returns>An integer that indicates the lexical relationship between the two comparands.</returns>
		public static int CompareOrdinalIgnoreCase(string strA, string strB, bool ignoreWhitespace)
		{
			if (ignoreWhitespace)
			{
				return CompareOrdinalIgnoreWhitespaceAndCase(strA, strB);
			}
			else
			{
				return CompareOrdinalIgnoreCase(strA, strB);
			}
		}
	}
}
