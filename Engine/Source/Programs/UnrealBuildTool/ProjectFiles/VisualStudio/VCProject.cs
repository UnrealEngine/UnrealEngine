// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Diagnostics.CodeAnalysis;
using System.IO.Hashing;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.ProjectFiles.VisualStudio;
using static UnrealBuildTool.PlatformProjectGenerator;

namespace UnrealBuildTool
{
	/// <summary>
	/// Specifies the context for building an MSBuild project
	/// </summary>
	class MSBuildProjectContext
	{
		/// <summary>
		/// Name of the configuration
		/// </summary>
		public string ConfigurationName;

		/// <summary>
		/// Name of the platform
		/// </summary>
		public string PlatformName;

		/// <summary>
		/// Whether this context should be built by default
		/// </summary>
		public bool BuildByDefault;

		/// <summary>
		/// Whether this context should be deployed by default
		/// </summary>
		public bool DeployByDefault;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="configurationName">Name of this configuration</param>
		/// <param name="platformName">Name of this platform</param>
		public MSBuildProjectContext(string configurationName, string platformName)
		{
			ConfigurationName = configurationName;
			PlatformName = platformName;
		}

		/// <summary>
		/// The name of this context
		/// </summary>
		public string Name => String.Format("{0}|{1}", ConfigurationName, PlatformName);

		/// <summary>
		/// Serializes this context to a string for debugging
		/// </summary>
		/// <returns>Name of this context</returns>
		public override string ToString()
		{
			return Name;
		}
	}

	/// <summary>
	/// Represents an arbitrary MSBuild project
	/// </summary>
	abstract class MSBuildProjectFile : ProjectFile
	{
		/// The project file version string
		public const string VCProjectFileVersionString = "10.0.30319.1";

		/// The build configuration name to use for stub project configurations.  These are projects whose purpose
		/// is to make it easier for developers to find source files and to provide IntelliSense data for the module
		/// to Visual Studio
		public const string StubProjectConfigurationName = "BuiltWithUnrealBuildTool";

		/// The name of the Visual C++ platform to use for stub project configurations
		/// NOTE: We always use Win32 for the stub project's platform, since that is guaranteed to be supported by Visual Studio
		public const string StubProjectPlatformName = "Win64";

		/// <summary>
		/// The Guid representing the project type e.g. C# or C++
		/// </summary>
		public virtual string ProjectTypeGUID => throw new BuildException("Unrecognized type of project file for Visual Studio solution");

		static Guid PathNamespaceGuid { get; } = new Guid("2D8570D5-7FFC-4E6D-A9D7-E860E117D717");

		/// <summary>
		/// Constructs a new project file object
		/// </summary>
		/// <param name="initFilePath">The path to the project file on disk</param>
		/// <param name="baseDir">The base directory for files within this project</param>
		/// <param name="tryReadProjectGuid">Try read the project guid from already existsing file</param>
		public MSBuildProjectFile(FileReference initFilePath, DirectoryReference baseDir, bool tryReadProjectGuid)
			: base(initFilePath, baseDir)
		{
			// Each project gets its own GUID.  This is stored in the project file and referenced in the solution file.

			_projectGuid = new Lazy<Guid>(() =>
			{
				Guid projectGuid = Guid.Empty;
				// First, check to see if we have an existing file on disk.  If we do, then we'll try to preserve the
				// GUID by loading it from the existing file.
				if (tryReadProjectGuid && FileReference.Exists(ProjectFilePath))
				{
					try
					{
						projectGuid = InternalLoadGUIDFromExistingProject();
					}
					catch (Exception)
					{
						// Failed to find GUID, so just create a new one
						return VCProjectFileGenerator.MakeSha256Guid(PathNamespaceGuid, ProjectFilePath.FullName);
					}
				}

				if (projectGuid == Guid.Empty)
				{
					// Generate a brand new GUID
					projectGuid = VCProjectFileGenerator.MakeSha256Guid(PathNamespaceGuid, ProjectFilePath.FullName);
				}

				return projectGuid;
			});
		}

		/// <summary>
		/// Attempts to load the project's GUID from an existing project file on disk
		/// </summary>
		public Guid InternalLoadGUIDFromExistingProject()
		{
			// Only load GUIDs if we're in project generation mode.  Regular builds don't need GUIDs for anything.
			if (ProjectFileGenerator.GenerateProjectFiles)
			{
				XmlDocument doc = new();
				doc.Load(ProjectFilePath.FullName);

				// @todo projectfiles: Ideally we could do a better job about preserving GUIDs when only minor changes are made
				// to the project (such as adding a single new file.) It would make diffing changes much easier!

				// @todo projectfiles: Can we "seed" a GUID based off the project path and generate consistent GUIDs each time?

				XmlNodeList elements = doc.GetElementsByTagName("ProjectGuid");
				foreach (XmlElement? element in elements)
				{
					if (element == null)
					{
						continue;
					}

					return Guid.ParseExact(element.InnerText.Trim("{}".ToCharArray()), "D");
				}
			}

			return Guid.Empty;
		}

		public override void LoadGUIDFromExistingProject()
		{
			if (!FileReference.Exists(ProjectFilePath))
			{
				throw new Exception("Can't find project file " + ProjectFilePath);
			}
		}

		/// <summary>
		/// Get the project context for the given solution context
		/// </summary>
		/// <param name="solutionProjectParams">The solution project params to get a context for</param>
		/// <param name="platformProjectGenerators">Set of platform project generators</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Project context matching the given solution context</returns>
		public abstract MSBuildProjectContext? GetMatchingProjectContext(
			VisualStudioPrimarySolutionProjectParams solutionProjectParams,
			PlatformProjectGeneratorCollection platformProjectGenerators,
			ILogger logger);

		/// <summary>
		/// Checks to see if the specified solution platform and configuration is able to map to this project
		/// </summary>
		/// <param name="projectTarget">The target that we're checking for a valid platform/config combination</param>
		/// <param name="platform">Platform</param>
		/// <param name="configuration">Configuration</param>
		/// <returns>True if this is a valid combination for this project, otherwise false</returns>
		public static bool IsValidProjectPlatformAndConfiguration(Project projectTarget, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration)
		{
			if (!ProjectFileGenerator.IncludeTestAndShippingConfigs)
			{
				if (configuration == UnrealTargetConfiguration.Test || configuration == UnrealTargetConfiguration.Shipping)
				{
					return false;
				}
			}

			if (!ProjectFileGenerator.IncludeDebugConfigs)
			{
				if (configuration == UnrealTargetConfiguration.Debug || configuration == UnrealTargetConfiguration.DebugGame)
				{
					return false;
				}
			}

			if (!ProjectFileGenerator.IncludeDevelopmentConfigs)
			{
				if (configuration == UnrealTargetConfiguration.Development)
				{
					return false;
				}
			}

			UEBuildPlatform? buildPlatform;
			if (!UEBuildPlatform.TryGetBuildPlatform(platform, out buildPlatform))
			{
				return false;
			}

			if (buildPlatform.HasRequiredSDKsInstalled() != SDKStatus.Valid)
			{
				return false;
			}

			List<UnrealTargetConfiguration> supportedConfigurations = [];
			List<UnrealTargetPlatform> supportedPlatforms = [];
			if (projectTarget.TargetRules != null)
			{
				supportedPlatforms.AddRange(projectTarget.SupportedPlatforms);
				supportedConfigurations.AddRange(projectTarget.TargetRules.GetSupportedConfigurations());
			}

			// Add all of the extra platforms/configurations for this target
			{
				foreach (UnrealTargetPlatform extraPlatform in projectTarget.ExtraSupportedPlatforms)
				{
					if (!supportedPlatforms.Contains(extraPlatform))
					{
						supportedPlatforms.Add(extraPlatform);
					}
				}
				foreach (UnrealTargetConfiguration extraConfig in projectTarget.ExtraSupportedConfigurations)
				{
					if (!supportedConfigurations.Contains(extraConfig))
					{
						supportedConfigurations.Add(extraConfig);
					}
				}
			}

			// Only build for supported platforms
			if (supportedPlatforms.Contains(platform) == false)
			{
				return false;
			}

			// Only build for supported configurations
			if (supportedConfigurations.Contains(configuration) == false)
			{
				return false;
			}

			return true;
		}

		/// <summary>
		/// GUID for this Visual C++ project file
		/// </summary>
		public Guid ProjectGUID => _projectGuid.Value;

		readonly Lazy<Guid> _projectGuid;
	}

	internal partial class VCProjectFile : MSBuildProjectFile
	{
		readonly VCProjectFileFormat _projectFileFormat;
		readonly bool _usePrecompiled;
		readonly bool _makeProjectPerTarget;
		readonly string? _buildToolOverride;
		readonly Dictionary<DirectoryReference, string> _moduleDirToForceIncludePaths = [];
		readonly Dictionary<DirectoryReference, string?> _moduleDirToPchHeaderFile = [];
		readonly HashSet<DirectoryReference> _primaryModuleDirs = [];
		readonly VCProjectFileSettings _settings;

		/// This is the platform name that Visual Studio is always guaranteed to support.  We'll use this as
		/// a platform for any project configurations where our actual platform is not supported by the
		/// installed version of Visual Studio (e.g, "iOS")
		public const string DefaultPlatformName = "x64";

		// This is the GUID that Visual Studio uses to identify a C++ project file in the solution
		public override string ProjectTypeGUID => "{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}";

		/// <summary>
		/// File name prefix of the shared property sheets that hold the platform configuration property groups
		/// </summary>
		internal const string ConfigurationPropsPrefix = "UEConfiguration";

		/// <summary>
		/// Shared property sheets written by the current generation
		/// </summary>
		static readonly ConcurrentDictionary<FileReference, byte> s_writtenSharedPropsFiles = [];

		/// <summary>
		/// Records a shared property sheet that a project of the current generation writes
		/// </summary>
		/// <param name="file">The property sheet</param>
		/// <returns>True if no other project of the current generation has recorded it</returns>
		internal static bool TryAddWrittenSharedPropsFile(FileReference file) => s_writtenSharedPropsFiles.TryAdd(file, 0);

		/// <summary>
		/// Forgets the shared property sheets of earlier generations
		/// </summary>
		internal static void ClearWrittenSharedPropsFiles() => s_writtenSharedPropsFiles.Clear();

		/// <summary>
		/// Matches the file names that GetSharedPropsFileName gives configuration property sheets
		/// </summary>
		/// <returns>The regular expression</returns>
		[GeneratedRegex(@"^" + ConfigurationPropsPrefix + @"\.[0-9A-F]{16}\.props$")]
		private static partial Regex ConfigurationPropsFileNameRegex();

		/// <summary>
		/// Deletes the configuration property sheets that the current generation did not write, in each folder that it wrote one to
		/// </summary>
		/// <param name="logger">Logger for output</param>
		internal static void DeleteUnwrittenConfigurationPropsFiles(ILogger logger)
		{
			foreach (DirectoryReference directory in s_writtenSharedPropsFiles.Keys.Select(file => file.Directory).Distinct())
			{
				foreach (FileReference file in DirectoryReference.EnumerateFiles(directory, $"{ConfigurationPropsPrefix}.*.props"))
				{
					if (s_writtenSharedPropsFiles.ContainsKey(file) || !ConfigurationPropsFileNameRegex().IsMatch(file.GetFileName()))
					{
						continue;
					}

					logger.LogDebug("Deleting stale property sheet {PropertySheet}", file);
					try
					{
						FileReference.Delete(file);
					}
					catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
					{
						logger.LogInformation("Unable to delete stale property sheet {PropertySheet}: {Message}", file, ex.Message);
						logger.LogDebug(ex, "Exception: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
					}
				}
			}
		}

		/// <summary>
		/// Gets the file name of a shared property sheet from its content
		/// </summary>
		/// <param name="prefix">File name prefix</param>
		/// <param name="content">Content of the property sheet</param>
		/// <returns>File name of the property sheet</returns>
		internal static string GetSharedPropsFileName(string prefix, string content) => $"{prefix}.{XxHash3.HashToUInt64(Encoding.UTF8.GetBytes(content)):X16}.props";

		/// <summary>
		/// Wraps property groups in a property sheet
		/// </summary>
		/// <param name="propertyGroups">Property group elements, one per line</param>
		/// <returns>Content of the property sheet</returns>
		internal static string GetConfigurationPropsContent(string propertyGroups)
		{
			StringBuilder content = new();
			content.AppendLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");
			content.AppendLine("<Project xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">");
			content.Append(propertyGroups);
			content.AppendLine("</Project>");
			return content.ToString();
		}

		/// <summary>
		/// Gets the kind of rebuild and clean command lines that all configurations of a project share
		/// </summary>
		/// <param name="kinds">Kind of each configuration</param>
		/// <returns>The kind shared by every configuration that is not literal, or literal if they differ or all are literal</returns>
		internal static NMakeCommandLineKind GetSharedNMakeCommandLineKind(IEnumerable<NMakeCommandLineKind> kinds)
		{
			NMakeCommandLineKind sharedKind = NMakeCommandLineKind.Literal;
			foreach (NMakeCommandLineKind kind in kinds)
			{
				if (kind != NMakeCommandLineKind.Literal)
				{
					if (sharedKind != NMakeCommandLineKind.Literal && sharedKind != kind)
					{
						return NMakeCommandLineKind.Literal;
					}
					sharedKind = kind;
				}
			}
			return sharedKind;
		}

		/// <summary>
		/// Constructs a new project file object
		/// </summary>
		/// <param name="filePath">The path to the project file on disk</param>
		/// <param name="baseDir">The base directory for files within this project</param>
		/// <param name="projectFileFormat">Visual C++ project file version</param>
		/// <param name="usePrecompiled">Whether to add the -UsePrecompiled argumemnt when building targets</param>
		/// <param name="makeProjectPerTarget">Whether to add roll the target type into the config (ie "Development Editor")</param>
		/// <param name="buildToolOverride">Optional arguments to pass to UBT when building</param>
		/// <param name="settings">Other settings</param>
		/// <param name="tryReadProjectGuid">Try read the project guid from already existsing file</param>
		public VCProjectFile(FileReference filePath, DirectoryReference baseDir, VCProjectFileFormat projectFileFormat, bool usePrecompiled, bool makeProjectPerTarget, string? buildToolOverride, VCProjectFileSettings settings, bool tryReadProjectGuid)
			: base(filePath, baseDir, tryReadProjectGuid)
		{
			_projectFileFormat = projectFileFormat;
			_usePrecompiled = usePrecompiled;
			_makeProjectPerTarget = makeProjectPerTarget;
			_buildToolOverride = buildToolOverride;
			_settings = settings;
		}

		/// <inheritdoc/>
		public override MSBuildProjectContext? GetMatchingProjectContext(
			VisualStudioPrimarySolutionProjectParams projectParams,
			PlatformProjectGeneratorCollection platformProjectGenerators,
			ILogger logger)
		{
			// Stub projects always build in the same configuration
			if (IsStubProject)
			{
				return new MSBuildProjectContext(StubProjectConfigurationName, StubProjectPlatformName);
			}

			// Have to match every solution configuration combination to a project configuration (or use the invalid one)
			string projectConfigurationName = "Invalid";

			// Get the default platform. If there were not valid platforms for this project, just use one that will always be available in VS.
			string projectPlatformName = _invalidConfigPlatformNames!.First();

			// Whether the configuration should be built automatically as part of the solution
			bool buildByDefault = false;

			// Whether this configuration should deploy by default (requires bBuildByDefault)
			bool deployByDefault = false;

			// Programs are built in editor configurations (since the editor is like a desktop program too) and game configurations (since we omit the "game" qualification in the configuration name).
			bool isProgramProject = ProjectTargets.Count != 0 && ProjectTargets[0].TargetRules != null && ProjectTargets[0].TargetRules!.Type == TargetType.Program;
			{
				// Get the target type we expect to find for this project
				TargetType targetConfigurationName = projectParams.ProjectTargetType;
				if (isProgramProject)
				{
					targetConfigurationName = TargetType.Program;
				}
				else if (projectParams.ProjectTargetType == TargetType.Program)
				{
					targetConfigurationName = TargetType.Game;
				}

				// Now, we want to find a target in this project that maps to the current solution config combination.  Only up to one target should
				// and every solution config combination should map to at least one target in one project (otherwise we shouldn't have added it!).
				List<Project> matchingProjectTargets = [];
				foreach (Project projectTarget in ProjectTargets)
				{
					if (VCProjectFile.IsValidProjectPlatformAndConfiguration(projectTarget, projectParams.ProjectPlatform, projectParams.ProjectConfiguration))
					{
						if (projectTarget.TargetRules != null)
						{
							if (_makeProjectPerTarget || targetConfigurationName == projectTarget.TargetRules.Type)
							{
								matchingProjectTargets.Add(projectTarget);
							}
						}
						else
						{
							if (ShouldBuildForAllSolutionTargets || targetConfigurationName == TargetType.Game)
							{
								matchingProjectTargets.Add(projectTarget);
							}
						}
					}
				}

				// Always allow SCW and UnrealLighmass to build in editor configurations
				if (matchingProjectTargets.Count == 0 && projectParams.ProjectTargetType == TargetType.Editor && projectParams.ProjectPlatform == UnrealTargetPlatform.Win64)
				{
					foreach (Project projectTarget in ProjectTargets)
					{
						string targetName = ProjectTargets[0].TargetRules!.Name;
						if (targetName == "ShaderCompileWorker")
						{
							matchingProjectTargets.Add(projectTarget);
							break;
						}
					}
				}

				// Make sure there's only one matching project target
				if (matchingProjectTargets.Count > 1)
				{
					throw new BuildException(
						"Not expecting more than one target for project {0} to match solution configuration {1} {2} {3}",
						ProjectFilePath,
						projectParams.ProjectTargetType,
						projectParams.ProjectConfiguration,
						projectParams.ProjectPlatform);
				}

				// If we found a matching project, get matching configuration
				if (matchingProjectTargets.Count == 1)
				{
					// Get the matching target
					Project matchingProjectTarget = matchingProjectTargets[0];

					// If the project wants to always build in "Development", regardless of what the solution configuration is set to, then we'll do that here.
					UnrealTargetConfiguration projectConfiguration = projectParams.ProjectConfiguration;
					if (matchingProjectTarget.ForceDevelopmentConfiguration && projectParams.ProjectTargetType != TargetType.Game)
					{
						projectConfiguration = UnrealTargetConfiguration.Development;
					}

					// Get the matching project configuration
					UnrealTargetPlatform projectPlatform = projectParams.ProjectPlatform;
					if (IsStubProject)
					{
						if (projectConfiguration != UnrealTargetConfiguration.Unknown)
						{
							throw new BuildException("Stub project was expecting platform and configuration type to be set to Unknown");
						}
						projectConfigurationName = StubProjectConfigurationName;
						projectPlatformName = StubProjectPlatformName;
					}
					else
					{
						if (_projectConfigAndTargetCombinations == null)
						{
							throw new BuildException("Project config and target combinations has not been populated.");
						}

						ProjectConfigAndTargetCombination? combination = _projectConfigAndTargetCombinations.FirstOrDefault(
							projectPlatform == UnrealTargetPlatform.Android && projectParams.ProjectArchitecture == null ?
								// Match first preferred Architecture if none is provided
								combination =>
									combination.Platform == projectPlatform &&
									combination.Configuration == projectConfiguration &&
									combination.ProjectTarget == matchingProjectTarget :
								combination =>
									combination.Platform == projectPlatform &&
									combination.Configuration == projectConfiguration &&
									combination.ProjectTarget == matchingProjectTarget &&
									combination.Architecture == projectParams.ProjectArchitecture);

						if (combination == null)
						{
							if (projectPlatform == UnrealTargetPlatform.Android)
							{
								// ok for Android not to find the architecture
								return null;
							}
							throw new BuildException("Could not find the project config/platform combination in the generated list.");
						}

						projectPlatformName = combination.ProjectPlatformName;
						projectConfigurationName = combination.ProjectConfigurationName;
					}

					// Set whether this project configuration should be built when the user initiates "build solution"
					if (ShouldBuildByDefaultForSolutionTargets)
					{
						// Some targets are "dummy targets"; they only exist to show user friendly errors in VS. Weed them out here, and don't set them to build by default.
						List<UnrealTargetPlatform>? supportedPlatforms = null;
						if (matchingProjectTarget.TargetRules != null)
						{
							supportedPlatforms = [.. matchingProjectTarget.SupportedPlatforms];
						}
						if (supportedPlatforms == null || supportedPlatforms.Contains(projectParams.ProjectPlatform))
						{
							buildByDefault = true;

							PlatformProjectGenerator? projGen = platformProjectGenerators.GetPlatformProjectGenerator(projectParams.ProjectPlatform, true);
							if (matchingProjectTarget.ProjectDeploys ||
								((projGen != null) && (projGen.GetVisualStudioDeploymentEnabled(new VSSettings(projectPlatform, projectConfiguration, _projectFileFormat, projectParams.ProjectArchitecture)) == true)))
							{
								deployByDefault = true;
							}
						}
					}
				}
			}

			return new MSBuildProjectContext(projectConfigurationName, projectPlatformName) { BuildByDefault = buildByDefault, DeployByDefault = deployByDefault };
		}

		class ProjectConfigAndTargetCombination
		{
			public readonly UnrealTargetPlatform? Platform;
			public readonly UnrealTargetConfiguration Configuration;
			public readonly string ProjectPlatformName;
			public readonly string ProjectConfigurationName;
			public readonly ProjectTarget? ProjectTarget;
			public readonly UnrealArch? Architecture;

			public ProjectConfigAndTargetCombination(UnrealTargetPlatform? inPlatform, UnrealTargetConfiguration inConfiguration, string inProjectPlatformName, string inProjectConfigurationName, ProjectTarget? inProjectTarget, UnrealArch? inArchitecture)
			{
				Platform = inPlatform;
				Configuration = inConfiguration;
				ProjectPlatformName = inProjectPlatformName;
				ProjectConfigurationName = inProjectConfigurationName;
				ProjectTarget = inProjectTarget;
				Architecture = inArchitecture;
			}

			public string? ProjectConfigurationAndPlatformName => (ProjectPlatformName == null) ? null : (ProjectConfigurationName + "|" + ProjectPlatformName);

			public override string ToString()
			{
				return $"{ProjectTarget} {Platform} {Configuration} {Architecture}".Trim();
			}
		}

		/// <inheritdoc/>
		public override void AddModuleForIntelliSense(UEBuildModuleCPP module, CppCompileEnvironment compileEnvironment)
		{
			base.AddModuleForIntelliSense(module, compileEnvironment);

			if (_settings.UsePerFileIntellisense)
			{
				List<string> forceIncludePaths = [.. compileEnvironment.ForceIncludeFiles.Select(x => InsertPathVariables(x.Location))];
				string? pchHeaderFile = null;
				if (compileEnvironment.PrecompiledHeaderIncludeFilename != null)
				{
					pchHeaderFile = InsertPathVariables(compileEnvironment.PrecompiledHeaderIncludeFilename);
					forceIncludePaths.Insert(0, pchHeaderFile);
				}
				string forceIncludePathsString = String.Join(";", forceIncludePaths);

				foreach (DirectoryItem moduleDirectory in module.ModuleDirectories)
				{
					// A module that adds another module's directory (such as a test module) must not replace that module's settings
					DirectoryReference directory = moduleDirectory.Location;
					if (directory == module.ModuleDirectory)
					{
						if (_primaryModuleDirs.Add(directory))
						{
							_moduleDirToPchHeaderFile.Remove(directory);
						}
					}
					else if (_primaryModuleDirs.Contains(directory))
					{
						continue;
					}

					if (pchHeaderFile != null)
					{
						_moduleDirToPchHeaderFile[directory] = pchHeaderFile;
					}
					else if (directory != module.ModuleDirectory)
					{
						// Stops the PCH lookup here, so files in this directory do not take the PCH of a module in a parent directory
						_moduleDirToPchHeaderFile[directory] = null;
					}
					_moduleDirToForceIncludePaths[directory] = forceIncludePathsString;
				}
			}
		}

		static string InsertPathVariables(FileReference location)
		{
			if (location.IsUnderDirectory(ProjectFileGenerator.PrimaryProjectPath))
			{
				return String.Format("$(SolutionDir){0}", MSBuildEscaping.EscapeLiteral(location.MakeRelativeTo(ProjectFileGenerator.PrimaryProjectPath)));
			}
			else
			{
				return MSBuildEscaping.EscapeLiteral(location.FullName);
			}
		}

		/// <summary>
		/// Gets highest C++ version which is used in this project
		/// </summary>
		/// <returns>C++ standard version</returns>
		public CppStandardVersion GetIntelliSenseCppVersion()
		{
			if (IntelliSenseCppVersion != CppStandardVersion.Default)
			{
				return IntelliSenseCppVersion;
			}

			CppStandardVersion version = CppStandardVersion.Default;
			foreach (ProjectConfigAndTargetCombination combination in _projectConfigAndTargetCombinations!)
			{
				if (combination.ProjectTarget != null && combination.ProjectTarget.TargetRules != null && combination.ProjectTarget.TargetRules.CppStandard > version)
				{
					version = combination.ProjectTarget.TargetRules.CppStandard;
				}
			}

			return version;
		}

		/// <summary>
		/// Gets compiler switch for specifying in AdditionalOptions in .vcxproj file for specific C++ version
		/// </summary>
		private static string GetCppStandardCompileArgument(CppStandardVersion version)
		{
			switch (version)
			{
				case CppStandardVersion.Cpp20:
					return "/std:c++20";
				case CppStandardVersion.Cpp23:
					return "/std:c++23preview";
				case CppStandardVersion.Cpp26:
				case CppStandardVersion.Latest:
					return "/std:c++latest";
				default:
					throw new BuildException($"Unsupported C++ standard type set: {version}");
			}
		}

		/// <summary>
		/// Gets the conformance switches for AdditionalOptions in the .vcxproj file
		/// </summary>
		/// <param name="target">Rules of the target</param>
		/// <returns>Space-separated compiler switches</returns>
		internal static string GetConformanceCompileArguments(TargetRules target)
		{
			// IntelliSense parses every configuration as MSVC, so the switches do not depend on the platform or the compiler of the target
			List<string> arguments = [];
			if (target.WindowsPlatform.bStrictConformanceMode)
			{
				// This define is needed to ensure that MSVC static analysis mode doesn't declare attributes that are incompatible with strict conformance mode
				arguments.Add("/DSAL_NO_ATTRIBUTE_DECLARATIONS=1");

				arguments.Add("/permissive-");
				arguments.Add("/Zc:strictStrings-"); // Have to disable strict const char* semantics due to Windows headers not being compliant.
			}
			else
			{
				arguments.Add("/Zc:hiddenFriend");
			}

			if (target.WindowsPlatform.bUpdatedCPPMacro)
			{
				arguments.Add("/Zc:__cplusplus");
			}

			if (target.WindowsPlatform.bStrictInlineConformance)
			{
				arguments.Add("/Zc:inline");
			}

			arguments.Add("/Zc:preprocessor");

			if (target.WindowsPlatform.bStrictEnumTypesConformance)
			{
				arguments.Add("/Zc:enumTypes");
			}

			if (target.WindowsPlatform.bStrictODRViolationConformance && target.WindowsPlatform.bOptimizeGlobalData)
			{
				arguments.Add("/Zc:checkGwOdr");
			}
			return String.Join(' ', arguments);
		}

		/// <summary>
		/// Gets compiler switch for specifying in AdditionalOptions in .vcxproj file for coroutines support
		/// </summary>
		private string GetEnableCoroutinesArgument()
		{
			if (IntelliSenseEnableCoroutines)
			{
				if (VCProjectFileGenerator.GetCompilerForIntellisense(_projectFileFormat).IsMSVC())
				{
					return "/await:strict";
				}

				return "-fcoroutines-ts";
			}

			return String.Empty;
		}

		HashSet<string>? _invalidConfigPlatformNames;
		List<ProjectConfigAndTargetCombination>? _projectConfigAndTargetCombinations;

		private void BuildProjectConfigAndTargetCombinations(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators)
		{
			//no need to do this more than once
			if (_projectConfigAndTargetCombinations == null)
			{
				HashSet<string> projectConfigAndTargets = [];
				// Build up a list of platforms and configurations this project will support.  In this list, Unknown simply
				// means that we should use the default "stub" project platform and configuration name.

				// If this is a "stub" project, then only add a single configuration to the project
				_projectConfigAndTargetCombinations = [];
				if (IsStubProject)
				{
					ProjectConfigAndTargetCombination stubCombination = new(UnrealTargetPlatform.Parse(StubProjectPlatformName), UnrealTargetConfiguration.Unknown, StubProjectPlatformName, StubProjectConfigurationName, null, null);
					_projectConfigAndTargetCombinations.Add(stubCombination);
				}
				else
				{
					// Figure out all the desired configurations
					foreach (UnrealTargetConfiguration configuration in inConfigurations)
					{
						//@todo.Rocket: Put this in a commonly accessible place?
						if (InstalledPlatformInfo.IsValidConfiguration(configuration, EProjectType.Code) == false)
						{
							continue;
						}
						foreach (UnrealTargetPlatform platform in inPlatforms)
						{
							if (InstalledPlatformInfo.IsValidPlatform(platform, EProjectType.Code) == false)
							{
								continue;
							}
							UEBuildPlatform? buildPlatform;
							if (UEBuildPlatform.TryGetBuildPlatform(platform, out buildPlatform) && (buildPlatform.HasRequiredSDKsInstalled() == SDKStatus.Valid))
							{
								foreach (ProjectTarget projectTarget in ProjectTargets.OfType<ProjectTarget>())
								{
									if (!IsValidProjectPlatformAndConfiguration(projectTarget, platform, configuration))
									{
										continue;
									}

									Action<UnrealArch?> addProjectAndTargetCombination = (UnrealArch? arch) =>
									{
										PlatformProjectGenerator? platformProjectGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, inAllowFailure: true);
										string projectPlatformName;
										string projectConfigurationName = configuration.ToString();
										bool createDistinctConfigName = false;

										VSSettings vsSettings = new(platform, configuration, _projectFileFormat, arch);

										// Check to see if this platform is supported directly by Visual Studio projects.
										if (platformProjectGenerator != null && platformProjectGenerator.HasVisualStudioSupport(vsSettings))
										{
											// Allow the platform to specify the name used in VisualStudio.
											// Note that the actual name of the platform on the Visual Studio side may be different than what
											// UnrealBuildTool calls it (e.g. "Win64" -> "x64".) GetVisualStudioPlatformName() will figure this out.
											projectPlatformName = platformProjectGenerator.GetVisualStudioPlatformName(vsSettings);

											// The project generator may require a distinct configuration name - typically when two UnrealTargetPlatforms need the same ProjectPlatformName - otherwise the properties overwrite each oter.
											if (platformProjectGenerator.RequiresDistinctVisualStudioConfigurationName(vsSettings))
											{
												createDistinctConfigName = true;
											}
										}
										else
										{
											// Visual Studio doesn't natively support this platform, so we fake it by mapping it to
											// a project configuration that has the platform name in that configuration as a suffix,
											// and then using "x64" as the actual VS platform name
											createDistinctConfigName = true;
											projectPlatformName = DefaultPlatformName;
										}

										if (createDistinctConfigName)
										{
											projectConfigurationName = String.Format("{0}{1}_{2}", platform.ToString(), arch != null ? "_" + arch.ToString() : String.Empty, configuration.ToString());
										}

										TargetType targetConfigurationType = projectTarget.TargetRules!.Type;
										if (!_makeProjectPerTarget && targetConfigurationType != TargetType.Game && targetConfigurationType != TargetType.Program)
										{
											projectConfigurationName += "_" + targetConfigurationType.ToString();
										}

										if (_projectConfigAndTargetCombinations.Any(combination => combination.ProjectPlatformName == projectPlatformName && combination.ProjectConfigurationName == projectConfigurationName))
										{
											throw new BuildException("'{0}' '{1} is already in the platform/config list. This means a platform generator is not marking that the config needs to be distinct.", projectPlatformName, projectConfigurationName);
										}

										_projectConfigAndTargetCombinations.Add(new ProjectConfigAndTargetCombination(platform, configuration, projectPlatformName, projectConfigurationName, projectTarget, arch));
									};

									UnrealArchitectures? architectures = VCProjectFileGenerator.GetPlatformArchitecturesToGenerate(buildPlatform, projectTarget);
									if (architectures == null)
									{
										addProjectAndTargetCombination(null);
									}
									else
									{
										IEnumerable<UnrealArch> archs = architectures.Architectures;
										if (buildPlatform.ArchitectureConfig.Mode == UnrealArchitectureMode.SingleTargetLinkSeparately && buildPlatform.Platform == UnrealTargetPlatform.Android)
										{
											// Order project Architectures first, as they are preferred
											archs = archs.Concat(buildPlatform.ArchitectureConfig.AllSupportedArchitectures.Architectures.Except(archs));
										}

										foreach (UnrealArch arch in archs)
										{
											addProjectAndTargetCombination(arch);
										}
									}
								}
							}
						}
					}
				}

				// Create a list of platforms for the "invalid" configuration. We always require at least one of these.
				if (_projectConfigAndTargetCombinations.Count == 0)
				{
					_invalidConfigPlatformNames = [DefaultPlatformName];
				}
				else
				{
					_invalidConfigPlatformNames = [.. _projectConfigAndTargetCombinations.Select(x => x.ProjectPlatformName)];
				}
			}
		}

		/// <summary>
		/// If found writes a debug project file to disk
		/// </summary>
		/// <returns>True on success</returns>
		public override List<Tuple<ProjectFile, string>> WriteDebugProjectFiles(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			//string ProjectName = ProjectFilePath.GetFileNameWithoutExtension();

			List<UnrealTargetPlatform> projectPlatforms = [];
			List<Tuple<ProjectFile, string>> projectFiles = [];

			BuildProjectConfigAndTargetCombinations(inPlatforms, inConfigurations, platformProjectGenerators);

			foreach (ProjectConfigAndTargetCombination combination in _projectConfigAndTargetCombinations!)
			{
				if (combination.Platform != null && !projectPlatforms.Contains(combination.Platform.Value))
				{
					projectPlatforms.Add(combination.Platform.Value);
				}
			}

			//write out any additional project files
			if (!IsStubProject && ProjectTargets.Any(x => x.TargetRules != null && x.TargetRules.Type != TargetType.Program))
			{
				foreach (UnrealTargetPlatform platform in projectPlatforms)
				{
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
					if (projGenerator != null)
					{
						//write out additional prop file
						projGenerator.WriteAdditionalPropFile();

						//write out additional project user files
						projGenerator.WriteAdditionalProjUserFile(this);

						//write out additional project files
						Tuple<ProjectFile, string>? debugProjectInfo = projGenerator.WriteAdditionalProjFile(this);
						if (debugProjectInfo != null)
						{
							projectFiles.Add(debugProjectInfo);
						}
					}
				}
			}

			return projectFiles;
		}

		private string[]? _filteredIncludeList = null;
		private string[]? _filteredPathsList = null;

		/// <summary>
		/// Gets the paths to leave out of the include paths: the excluded include paths and the excluded file paths
		/// </summary>
		/// <param name="settings">The project file settings</param>
		/// <returns>The excluded paths, trimmed and with native directory separators</returns>
		internal static string[] GetExcludedIncludePaths(VCProjectFileSettings settings) => ParseExcludedPaths($"{settings.ExcludedIncludePaths};{settings.ExcludedFilePaths}");

		/// <summary>
		/// Gets the paths to leave out of the project files
		/// </summary>
		/// <param name="settings">The project file settings</param>
		/// <returns>The excluded paths, trimmed and with native directory separators</returns>
		internal static string[] GetExcludedFilePaths(VCProjectFileSettings settings) => ParseExcludedPaths(settings.ExcludedFilePaths);

		/// <summary>
		/// Splits a semicolon-separated list of excluded paths
		/// </summary>
		/// <param name="excludedPaths">The semicolon-separated paths</param>
		/// <returns>The paths, trimmed and with native directory separators</returns>
		static string[] ParseExcludedPaths(string excludedPaths)
		{
			IEnumerable<string> cleanPaths = excludedPaths.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
				.Select(p => p.Replace('/', Path.DirectorySeparatorChar));

			return [.. cleanPaths];
		}

		/// <summary>
		/// Checks whether a directory matches one of the excluded paths
		/// </summary>
		/// <param name="inPath">The directory to check</param>
		/// <param name="filteredList">The excluded paths</param>
		/// <returns>True if the directory is excluded</returns>
		internal static bool IsPathFilteredOut(DirectoryReference inPath, string[] filteredList)
		{
			if (filteredList.Length > 0)
			{
				// The user might have specified Foo, \Foo, Foo\, or \Foo\ as excludes.
				// Directory paths don't contain a trailing slash so add one to the string
				// we'll compare to our list so we can Contains and EndsWith to catch:
				// <Path>\Foo\Dir
				// <Path>\Foo
				Span<char> initial = stackalloc char[512];
				using StackStringBuilder sb = new(initial);
				sb.Append(inPath.FullName);
				sb.Append(Path.DirectorySeparatorChar);
				ReadOnlySpan<char> pathWithSeparator = sb.AsSpan();

				foreach (string entry in filteredList)
				{
					if (pathWithSeparator.Contains(entry, StringComparison.OrdinalIgnoreCase)
						|| pathWithSeparator.EndsWith(entry, StringComparison.OrdinalIgnoreCase))
					{
						return true;
					}
				}
			}

			return false;
		}

		bool IncludePathIsFilteredOut(DirectoryReference includePath)
		{
			_filteredIncludeList ??= GetExcludedIncludePaths(_settings);
			return IsPathFilteredOut(includePath, _filteredIncludeList);
		}

		bool FilePathIsFilteredOut(DirectoryReference inPath)
		{
			_filteredPathsList ??= GetExcludedFilePaths(_settings);
			return IsPathFilteredOut(inPath, _filteredPathsList);
		}

		bool TryGetBuildEnvironment(DirectoryReference baseDir, [NotNullWhen(true)] out BuildEnvironment? outBuildEnvironment)
		{
			for (DirectoryReference? currentDir = baseDir; currentDir != null; currentDir = currentDir.ParentDirectory)
			{
				BuildEnvironment? buildEnvironment;
				if (BaseDirToBuildEnvironment.TryGetValue(currentDir, out buildEnvironment))
				{
					outBuildEnvironment = buildEnvironment;
					return true;
				}
			}

			outBuildEnvironment = null;
			return false;
		}

		/// <summary>
		/// Append a list of include paths to a property list
		/// </summary>
		/// <param name="builder">String builder for the property value</param>
		/// <param name="collection">Collection of include paths</param>
		/// <param name="ignorePaths">Set of paths to ignore</param>
		void AppendIncludePaths(ref StackStringBuilder builder, IncludePathsCollection collection, HashSet<DirectoryReference> ignorePaths)
		{
			foreach (DirectoryReference includePath in collection.AbsolutePaths)
			{
				if (!ignorePaths.Contains(includePath) && !IncludePathIsFilteredOut(includePath))
				{
					if (MSBuildEscaping.LiteralNeedsEscaping(includePath.FullName))
					{
						builder.Append(MSBuildEscaping.EscapeLiteral(NormalizeProjectPath(includePath)));
					}
					else
					{
						NormalizeProjectPath(ref builder, includePath);
					}
					builder.Append(';');
				}
			}
		}

		/// Implements Project interface
		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		public override bool WriteProjectFile(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			string projectName = ProjectFilePath.GetFileNameWithoutExtension();

			bool success = true;

			// Setup VC project file content
			StringBuilder vcProjectFileContent = new();
			StringBuilder vcFiltersFileContent = new();
			StringBuilder vcUserFileContent = new();
			VisualStudioUserFileSettings vcUserFileSettings = new();

			// Visual Studio doesn't require a *.vcxproj.filters file to even exist alongside the project unless
			// it actually has something of substance in it.  We'll avoid saving it out unless we need to.
			bool filtersFileIsNeeded = false;

			// Project file header
			vcProjectFileContent.AppendLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");
			vcProjectFileContent.AppendLine("<Project DefaultTargets=\"Build\" ToolsVersion=\"{0}\" xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">", VCProjectFileGenerator.GetProjectFileToolVersionString(_projectFileFormat));

			bool generateUserFileContent = platformProjectGenerators.PlatformRequiresVSUserFileGeneration(inPlatforms);
			if (generateUserFileContent)
			{
				vcUserFileContent.AppendLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");
				vcUserFileContent.AppendLine("<Project ToolsVersion=\"{0}\" xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">", VCProjectFileGenerator.GetProjectFileToolVersionString(_projectFileFormat));
			}

			BuildProjectConfigAndTargetCombinations(inPlatforms, inConfigurations, platformProjectGenerators);

			vcProjectFileContent.AppendLine("  <ItemGroup Label=\"ProjectConfigurations\">");

			// Make a list of the platforms and configs as project-format names
			List<UnrealTargetPlatform> projectPlatforms = [];
			List<Tuple<string, UnrealTargetPlatform>> projectPlatformNameAndPlatforms = [];    // ProjectPlatformName, Platform
			List<Tuple<string, UnrealTargetConfiguration>> projectConfigurationNameAndConfigurations = [];    // ProjectConfigurationName, Configuration
			List<ProjectConfigAndTargetCombination> validProjectConfigAndTargetCombinations = [];
			Dictionary<string, HashSet<UnrealTargetPlatform>> projectPlatformNameToPlatform = [];
			foreach (ProjectConfigAndTargetCombination combination in _projectConfigAndTargetCombinations!)
			{
				if (combination.Platform == null)
				{
					continue;
				}
				if (combination.ProjectTarget != null && !IsValidProjectPlatformAndConfiguration(combination.ProjectTarget, (UnrealTargetPlatform)combination.Platform, combination.Configuration))
				{
					continue;
				}
				if (!projectPlatforms.Contains(combination.Platform.Value))
				{
					projectPlatforms.Add(combination.Platform.Value);
				}
				if (!projectPlatformNameAndPlatforms.Any(projectPlatformNameAndPlatformTuple => projectPlatformNameAndPlatformTuple.Item1 == combination.ProjectPlatformName))
				{
					projectPlatformNameAndPlatforms.Add(Tuple.Create(combination.ProjectPlatformName, combination.Platform.Value));
				}
				if (!projectConfigurationNameAndConfigurations.Any(projectConfigurationNameAndConfigurationTuple => projectConfigurationNameAndConfigurationTuple.Item1 == combination.ProjectConfigurationName))
				{
					projectConfigurationNameAndConfigurations.Add(Tuple.Create(combination.ProjectConfigurationName, combination.Configuration));
				}

				validProjectConfigAndTargetCombinations.Add(combination);

				if (projectPlatformNameToPlatform.TryGetValue(combination.ProjectPlatformName, out HashSet<UnrealTargetPlatform>? platformList))
				{
					platformList.Add(combination.Platform.Value);
				}
				else
				{
					projectPlatformNameToPlatform.Add(combination.ProjectPlatformName, [combination.Platform.Value]);
				}
			}

			// Add the "invalid" configuration for each platform. We use this when the solution configuration does not match any project configuration.
			foreach (string invalidConfigPlatformName in _invalidConfigPlatformNames!)
			{
				vcProjectFileContent.AppendLine("    <ProjectConfiguration Include=\"Invalid|{0}\">", invalidConfigPlatformName);
				vcProjectFileContent.AppendLine("      <Configuration>Invalid</Configuration>");
				vcProjectFileContent.AppendLine("      <Platform>{0}</Platform>", invalidConfigPlatformName);
				vcProjectFileContent.AppendLine("    </ProjectConfiguration>");
			}

			// Output ALL the project's config-platform permutations (project files MUST do this)
			foreach (Tuple<string, UnrealTargetConfiguration> configurationTuple in projectConfigurationNameAndConfigurations)
			{
				string projectConfigurationName = configurationTuple.Item1;
				foreach (Tuple<string, UnrealTargetPlatform> platformTuple in projectPlatformNameAndPlatforms)
				{
					string projectPlatformName = platformTuple.Item1;
					vcProjectFileContent.AppendLine("    <ProjectConfiguration Include=\"{0}|{1}\">", projectConfigurationName, projectPlatformName);
					vcProjectFileContent.AppendLine("      <Configuration>{0}</Configuration>", projectConfigurationName);
					vcProjectFileContent.AppendLine("      <Platform>{0}</Platform>", projectPlatformName);
					vcProjectFileContent.AppendLine("    </ProjectConfiguration>");
				}
			}

			vcProjectFileContent.AppendLine("  </ItemGroup>");

			vcFiltersFileContent.AppendLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");
			vcFiltersFileContent.AppendLine("<Project ToolsVersion=\"{0}\" xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\">", VCProjectFileGenerator.GetProjectFileToolVersionString(_projectFileFormat));

			// Platform specific PropertyGroups, etc.
			if (!IsStubProject)
			{
				foreach (UnrealTargetPlatform platform in projectPlatforms)
				{
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
					VSSettings vsSettings = new(platform, UnrealTargetConfiguration.Development, _projectFileFormat, null);
					if (projGenerator != null && projGenerator.HasVisualStudioSupport(vsSettings))
					{
						projGenerator.GetAdditionalVisualStudioPropertyGroups(vsSettings, vcProjectFileContent);
					}
				}
			}

			ProjectConfigAndTargetCombination? foundCombo = _projectConfigAndTargetCombinations.FirstOrDefault(combo => combo != null && combo.ProjectTarget != null && combo.ProjectTarget.TargetRules != null);
			TargetRules? defaultRules = foundCombo?.ProjectTarget?.TargetRules;
			bool isTestTarget = (defaultRules != null && defaultRules.IsTestTarget);

			// Project globals (project GUID, project type, SCC bindings, etc)
			{
				vcProjectFileContent.AppendLine("  <PropertyGroup Label=\"Globals\">");
				vcProjectFileContent.AppendLine("    <ProjectGuid>{0}</ProjectGuid>", ProjectGUID.ToString("B").ToUpperInvariant());
				vcProjectFileContent.AppendLine("    <RootNamespace>{0}</RootNamespace>", MSBuildEscaping.EscapeLiteralText(projectName));
				if (isTestTarget)
				{
					vcProjectFileContent.AppendLine("    <IsTestTarget>true</IsTestTarget>");
				}
				if (ProjectFileGenerator.VisualStudioLinux)
				{
					vcProjectFileContent.AppendLine("      <Keyword>Linux</Keyword>");
					vcProjectFileContent.AppendLine("      <ApplicationType>Linux</ApplicationType>");
					vcProjectFileContent.AppendLine("      <TargetLinuxPlatform>Generic</TargetLinuxPlatform>");
					vcProjectFileContent.AppendLine("      <ApplicationTypeRevision>1.0</ApplicationTypeRevision>");
					vcProjectFileContent.AppendLine("      <LinuxProjectType>{D51BCBC9-82E9-4017-911E-C93873C4EA2B}</LinuxProjectType>");
				}
				vcProjectFileContent.AppendLine("  </PropertyGroup>");
			}

			// look for additional import lines for all platforms for non stub projects
			if (!IsStubProject)
			{
				foreach (UnrealTargetPlatform platform in projectPlatforms)
				{
					VSSettings vsSettings = new(platform, UnrealTargetConfiguration.Development, _projectFileFormat, null);
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
					if (projGenerator != null && projGenerator.HasVisualStudioSupport(vsSettings))
					{
						projGenerator.GetVisualStudioGlobalProperties(vsSettings, vcProjectFileContent);
					}
				}
			}

			// Platform generator configuration groups only depend on the platforms and configurations, so projects share them through a property sheet
			StringBuilder configurationPropertyGroups = new();

			// Write each project configuration PreDefaultProps section
			HashSet<UnrealTargetPlatform> commonPlatformsWritten = [];
			foreach (ProjectConfigAndTargetCombination combination in validProjectConfigAndTargetCombinations)
			{
				if (combination.Platform != null)
				{
					UnrealTargetPlatform targetPlatform = combination.Platform.Value;
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(targetPlatform, true);
					if (projGenerator != null)
					{
						bool projectPlatformRequiresConfigurationName = false;
						if (projectPlatformNameToPlatform.TryGetValue(combination.ProjectPlatformName, out HashSet<UnrealTargetPlatform>? platformList))
						{
							projectPlatformRequiresConfigurationName = platformList.Count > 1;
						}

						// Properties that are common for the unique platform
						// Note that if the platform name is not unique then the common properties will be added below
						if (!projectPlatformRequiresConfigurationName && !commonPlatformsWritten.Contains(combination.Platform.Value))
						{
							StringBuilder commonPlatformToolsetString = new();
							projGenerator.GetVisualStudioPreDefaultString(targetPlatform, commonPlatformToolsetString);

							if (commonPlatformToolsetString.Length > 0)
							{
								string conditionString = "Condition=\"'$(Platform)'=='" + combination.ProjectPlatformName + "'\"";
								configurationPropertyGroups.AppendLine("  <PropertyGroup " + conditionString + " Label=\"Configuration\">");
								configurationPropertyGroups.Append(commonPlatformToolsetString);
								configurationPropertyGroups.AppendLine("  </PropertyGroup>");
							}
							commonPlatformsWritten.Add(targetPlatform);
						}

						// Properties that require the configuration and platform name
						StringBuilder platformToolsetString = new();
						if (projectPlatformRequiresConfigurationName)
						{
							projGenerator.GetVisualStudioPreDefaultString(targetPlatform, platformToolsetString);
						}

						projGenerator.GetVisualStudioPreDefaultString(targetPlatform, combination.Configuration, platformToolsetString);
						if (platformToolsetString.Length > 0)
						{
							string projectConfigurationAndPlatformName = combination.ProjectConfigurationName + "|" + combination.ProjectPlatformName;
							string conditionString = "Condition=\"'$(Configuration)|$(Platform)'=='" + projectConfigurationAndPlatformName + "'\"";
							configurationPropertyGroups.AppendLine("  <PropertyGroup " + conditionString + " Label=\"Configuration\">");
							configurationPropertyGroups.Append(platformToolsetString);
							configurationPropertyGroups.AppendLine("  </PropertyGroup>");
						}
					}
				}
			}

			// Write the per platform/config configuration info
			foreach (Tuple<string, UnrealTargetConfiguration> configurationTuple in projectConfigurationNameAndConfigurations)
			{
				string projectConfigurationName = configurationTuple.Item1;
				UnrealTargetConfiguration targetConfiguration = configurationTuple.Item2;
				foreach (Tuple<string, UnrealTargetPlatform> platformTuple in projectPlatformNameAndPlatforms)
				{
					string projectPlatformName = platformTuple.Item1;
					UnrealTargetPlatform targetPlatform = platformTuple.Item2;

					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(targetPlatform, true);
					if (projGenerator == null)
					{
						continue;
					}

					PlatformProjectGenerator.VSSettings vsSettings = new(targetPlatform, targetConfiguration, _projectFileFormat, null);
					StringBuilder platformToolsetString = new();
					projGenerator.GetVisualStudioPlatformToolsetString(vsSettings, platformToolsetString);
					string platformConfigurationType = projGenerator.GetVisualStudioPlatformConfigurationType(vsSettings);

					// if we are using the defaults set earlier then skip writing this
					if (platformConfigurationType == PlatformProjectGenerator.DefaultPlatformConfigurationType && platformToolsetString.Length == 0)
					{
						continue;
					}

					string projectConfigurationAndPlatformName = projectConfigurationName + "|" + projectPlatformName;
					string conditionString = "Condition=\"'$(Configuration)|$(Platform)'=='" + projectConfigurationAndPlatformName + "'\"";
					configurationPropertyGroups.AppendLine("  <PropertyGroup {0} Label=\"Configuration\">", conditionString);
					configurationPropertyGroups.AppendLine("    <ConfigurationType>{0}</ConfigurationType>", platformConfigurationType);

					if (platformToolsetString.Length == 0)
					{
						VCProjectFileGenerator.AppendPlatformToolsetProperty(configurationPropertyGroups, _projectFileFormat);
					}
					else
					{
						configurationPropertyGroups.Append(platformToolsetString);
					}

					configurationPropertyGroups.AppendLine("  </PropertyGroup>");
				}
			}

			if (configurationPropertyGroups.Length > 0)
			{
				string configurationPropsContent = GetConfigurationPropsContent(configurationPropertyGroups.ToString());
				string configurationPropsFileName = GetSharedPropsFileName(ConfigurationPropsPrefix, configurationPropsContent);
				FileReference configurationPropsFile = FileReference.Combine(ProjectFilePath.Directory, configurationPropsFileName);
				if (TryAddWrittenSharedPropsFile(configurationPropsFile) && !ProjectFileGenerator.WriteFileIfChanged(configurationPropsFile.FullName, configurationPropsContent, logger))
				{
					success = false;
				}
				vcProjectFileContent.AppendLine("  <Import Project=\"{0}\" />", configurationPropsFileName);
			}

			vcProjectFileContent.AppendLine("  <Import Project=\"UECommon.props\" />");
			vcProjectFileContent.AppendLine("  <ImportGroup Label=\"ExtensionSettings\" />");
			vcProjectFileContent.AppendLine("  <PropertyGroup Label=\"UserMacros\" />");

			// Merge as many include paths as possible into the shared list
			HashSet<DirectoryReference> sharedIncludeSearchPathsSet = [];

			// Build up the new include search path string
			StringBuilder sharedIncludeSearchPaths = new();
			{
				// Find out how many source files there are in each directory
				ConcurrentDictionary<DirectoryReference, int> sourceDirToCount = new();
				Parallel2.ForEach(SourceFiles.Where(sf => sf.Reference.HasExtension(".cpp")), sourceFile =>
				{
					sourceDirToCount.AddOrUpdate(sourceFile.Reference.Directory, _ => 1, (k, v) => v + 1);
				});

				// Figure out the most common include paths
				ConcurrentDictionary<DirectoryReference, int> includePathToCount = new();
				Parallel2.ForEach(sourceDirToCount, pair =>
				{
					if (TryGetBuildEnvironment(pair.Key, out BuildEnvironment? outBuildEnvironment))
					{
						foreach (DirectoryReference includePath in outBuildEnvironment.UserIncludePaths.AbsolutePaths)
						{
							includePathToCount.AddOrUpdate(includePath, _ => pair.Value, (k, v) => v + pair.Value);
						}
						foreach (DirectoryReference includePath in outBuildEnvironment.SystemIncludePaths.AbsolutePaths)
						{
							includePathToCount.AddOrUpdate(includePath, _ => pair.Value, (k, v) => v + pair.Value);
						}
						return;
					}
				});

				// Append the most common include paths to the search list.
				if (_settings.MaxSharedIncludePaths > 0)
				{
					foreach (DirectoryReference includePath in includePathToCount.OrderByDescending(x => x.Value).ThenBy(x => x.Key).Select(x => x.Key))
					{
						string relativePath = MSBuildEscaping.EscapeLiteral(NormalizeProjectPath(includePath));
						if (sharedIncludeSearchPaths.Length + relativePath.Length >= _settings.MaxSharedIncludePaths)
						{
							break;
						}

						if (!IncludePathIsFilteredOut(includePath))
						{
							sharedIncludeSearchPathsSet.Add(includePath);
							sharedIncludeSearchPaths.AppendFormat("{0};", relativePath);
						}
					}
				}
			}

			// Gather source folder and file info
			ConcurrentBag<AliasedFile> localAliasedFiles = [.. AliasedFiles];
			ConcurrentDictionary<DirectoryReference, string?> directoryToPchFile = new();
			ConcurrentDictionary<DirectoryReference, string> directoryToForceIncludePaths = new();
			ConcurrentDictionary<DirectoryReference, string> directoryToIncludeSearchPaths = new();
			{
				Parallel2.ForEach(SourceFiles, curFile =>
				{
					// get the filetype as represented to Visual Studio
					VCFileType fileType = GetVCFileType(curFile.Reference.FullName);

					DirectoryReference fileSystemPathDir = curFile.Reference.Directory;

					// if the filetype is an include and its path is filtered out, skip it entirely (should we do this for any type of
					// file? Possibly, but not today due to potential fallout)
					if (CanVCFileTypeBeIncluded(fileType) && IncludePathIsFilteredOut(fileSystemPathDir))
					{
						return;
					}

					// Allow filtering of any type of file
					if (FilePathIsFilteredOut(fileSystemPathDir))
					{
						return;
					}

					// We want all source file and directory paths in the project files to be relative to the project file's
					// location on the disk.  Convert the path to be relative to the project file directory
					string projectRelativeSourceFile = curFile.Reference.MakeRelativeTo(ProjectFilePath.Directory);

					// By default, files will appear relative to the project file in the solution.  This is kind of the normal Visual
					// Studio way to do things, but because our generated project files are emitted to intermediate folders, if we always
					// did this it would yield really ugly paths int he solution explorer
					string filterRelativeSourceDirectory;
					if (curFile.BaseFolder == null)
					{
						filterRelativeSourceDirectory = projectRelativeSourceFile;
					}
					else
					{
						filterRelativeSourceDirectory = curFile.Reference.MakeRelativeTo(curFile.BaseFolder);
					}

					// Manually remove the filename for the filter. We run through this code path a lot, so just do it manually.
					int lastSeparatorIdx = filterRelativeSourceDirectory.LastIndexOf(Path.DirectorySeparatorChar);
					if (lastSeparatorIdx == -1)
					{
						filterRelativeSourceDirectory = "";
					}
					else
					{
						filterRelativeSourceDirectory = filterRelativeSourceDirectory.Substring(0, lastSeparatorIdx);
					}

					AliasedFile localAliasedFile = new(curFile.Reference, projectRelativeSourceFile, filterRelativeSourceDirectory);
					localAliasedFiles.Add(localAliasedFile);

					if (!CanVCFileTypeBeCompiled(fileType))
					{
						return;
					}

					DirectoryReference directory = localAliasedFile.Location.Directory;

					// Find the PCH file
					directoryToPchFile.GetOrAdd(directory, _ =>
					{
						string? pchHeaderFile = null;
						for (DirectoryReference? parentDir = directory; parentDir != null; parentDir = parentDir.ParentDirectory)
						{
							if (_moduleDirToPchHeaderFile.TryGetValue(parentDir, out pchHeaderFile))
							{
								break;
							}
						}
						return pchHeaderFile;
					});

					// Find the force-included headers
					directoryToForceIncludePaths.GetOrAdd(directory, _ =>
					{
						string? forceIncludePaths = null;
						for (DirectoryReference? parentDir = directory; parentDir != null; parentDir = parentDir.ParentDirectory)
						{
							if (_moduleDirToForceIncludePaths.TryGetValue(parentDir, out forceIncludePaths))
							{
								break;
							}
						}

						// filter here. It's a little more graceful to do it where this info is built but easier to follow if we filter 
						// things our right before they're written.
						if (!String.IsNullOrEmpty(forceIncludePaths))
						{
							IEnumerable<string> pathList = forceIncludePaths.Split([';'], StringSplitOptions.RemoveEmptyEntries);
							forceIncludePaths = String.Join(";", pathList.Where(p => !IncludePathIsFilteredOut(new DirectoryReference(MSBuildEscaping.UnescapeLiteral(p)))));
						}

						forceIncludePaths ??= String.Empty;

						return forceIncludePaths;
					});

					if (TryGetBuildEnvironment(directory, out BuildEnvironment? buildEnvironment))
					{
						directoryToIncludeSearchPaths.GetOrAdd(directory, _ =>
						{
							Span<char> initial = stackalloc char[32*1024];
							StackStringBuilder builder = new(initial);
							AppendIncludePaths(ref builder, buildEnvironment.UserIncludePaths, sharedIncludeSearchPathsSet);
							AppendIncludePaths(ref builder, buildEnvironment.SystemIncludePaths, sharedIncludeSearchPathsSet);
							string res = builder.ToString();
							builder.Dispose();
							return res;
						});
					}
				});
			}

			// Check to see if all the source settings are the same
			string commonForcedIncludes = String.Empty;
			string commonAdditionalOptions = String.Empty;
			{
				if (!directoryToForceIncludePaths.IsEmpty)
				{
					string forceIncludePathToCheck = directoryToForceIncludePaths.Values.First();
					if (directoryToForceIncludePaths.Values.All(x => x == forceIncludePathToCheck))
					{
						commonForcedIncludes = forceIncludePathToCheck;
						directoryToForceIncludePaths.Clear();
					}
				}

				if (!directoryToPchFile.IsEmpty)
				{
					string? pchFileToCheck = directoryToPchFile.Values.FirstOrDefault();
					if (directoryToPchFile.Values.All(x => x == pchFileToCheck))
					{
						if (!String.IsNullOrEmpty(pchFileToCheck))
						{
							commonAdditionalOptions = $"/Yu\"{pchFileToCheck}\"";
						}
						directoryToPchFile.Clear();
					}
				}
			}

			StringBuilder vcPreprocessorDefinitions = new();
			foreach (string curDef in IntelliSensePreprocessorDefinitions)
			{
				if (vcPreprocessorDefinitions.Length > 0)
				{
					vcPreprocessorDefinitions.Append(';');
				}
				vcPreprocessorDefinitions.Append(MSBuildEscaping.EscapeLiteral(curDef));
			}

			Func<TargetRules?, string> getAdditionalOptionsString = (TargetRules? targetRules) =>
			{
				return String.Format("{0} {1}{2}{3}", GetCppStandardCompileArgument(GetIntelliSenseCppVersion()),
					GetEnableCoroutinesArgument(),
					targetRules != null ? (" " + GetConformanceCompileArguments(targetRules)) : String.Empty,
					commonAdditionalOptions.Length > 0 ? (" " + commonAdditionalOptions) : String.Empty);
			};

			string defaultAdditionalOptions = getAdditionalOptionsString(defaultRules);

			// Write common IntelliSense info
			{
				// @todo projectfiles: Currently we are storing defines/include paths for ALL configurations rather than using ConditionString and storing
				//      this data uniquely for each target configuration.  IntelliSense may behave better if we did that, but it will result in a LOT more
				//      data being stored into the project file, and might make the IDE perform worse when switching configurations!
				vcProjectFileContent.AppendLine("  <PropertyGroup>");
				vcProjectFileContent.AppendLine("    <NMakePreprocessorDefinitions>$(NMakePreprocessorDefinitions){0}</NMakePreprocessorDefinitions>", (vcPreprocessorDefinitions.Length > 0 ? MSBuildEscaping.EscapeText(";" + vcPreprocessorDefinitions) : String.Empty));
				// Each path ends with ';'.
				vcProjectFileContent.AppendLine("    <UEModuleIncludePaths>{0}</UEModuleIncludePaths>", MSBuildEscaping.EscapeText(sharedIncludeSearchPaths.ToString()));
				// NOTE: Setting the IncludePath property rather than NMakeIncludeSearchPath results in significantly less
				// memory usage, because NMakeIncludeSearchPath metadata is duplicated to each output item. Functionality should be identical for
				// intellisense results.
				vcProjectFileContent.AppendLine("    <IncludePath>$(IncludePath);$(UEModuleIncludePaths)$(DefaultSystemIncludePaths);</IncludePath>");
				vcProjectFileContent.AppendLine("    <NMakeForcedIncludes>$(NMakeForcedIncludes){0}</NMakeForcedIncludes>", (commonForcedIncludes.Length > 0 ? MSBuildEscaping.EscapeText(";" + commonForcedIncludes) : ""));
				vcProjectFileContent.AppendLine("    <NMakeAssemblySearchPath>$(NMakeAssemblySearchPath)</NMakeAssemblySearchPath>");
				vcProjectFileContent.AppendLine("    <AdditionalOptions>{0}</AdditionalOptions>", MSBuildEscaping.EscapeText(defaultAdditionalOptions));
				vcProjectFileContent.AppendLine("  </PropertyGroup>");
			}

			TargetRules?[] combinationRules = new TargetRules?[_projectConfigAndTargetCombinations.Count];
			if (!IsStubProject)
			{
				Parallel2.For(0, _projectConfigAndTargetCombinations.Count, index =>
				{
					combinationRules[index] = CreateCombinationRules(_projectConfigAndTargetCombinations[index]);
				});
			}

			// Write configuration properties
			for (int index = 0; index < _projectConfigAndTargetCombinations.Count; index++)
			{
				TargetRules? targetRules = combinationRules[index];
				if (targetRules != null)
				{
					vcProjectFileContent.Append(GetAdditionalOptionsOverride(_projectConfigAndTargetCombinations[index].ProjectConfigurationAndPlatformName, getAdditionalOptionsString(targetRules), defaultAdditionalOptions));
				}
			}

			// Write each configuration
			{
				StringBuilder[] tmpVCProjectFileContent = new StringBuilder[_projectConfigAndTargetCombinations.Count];
				StringBuilder[] tmpVCUserFileContent = new StringBuilder[_projectConfigAndTargetCombinations.Count];
				NMakeCommandLineKind[] commandLineKinds = new NMakeCommandLineKind[_projectConfigAndTargetCombinations.Count];

				// Visual Studio Linux command lines reference the NMake command lines in each configuration group, so they stay literal
				NMakeCommandLineKind derivedCommandLineKind = NMakeCommandLineKind.Literal;
				if (!IsStubProject && !ProjectFileGenerator.VisualStudioLinux && _settings.ShareNMakeCommandLines)
				{
					derivedCommandLineKind = GetSharedNMakeCommandLineKind(combinationRules.Select(rules => rules == null ? NMakeCommandLineKind.Literal : rules.IsTestTarget ? NMakeCommandLineKind.Test : NMakeCommandLineKind.Standard));
				}

				Parallel2.For(0, _projectConfigAndTargetCombinations.Count, index =>
				{
					tmpVCProjectFileContent[index] = new StringBuilder();
					tmpVCUserFileContent[index] = new StringBuilder();

					commandLineKinds[index] = WriteConfiguration(projectName, _projectConfigAndTargetCombinations[index], combinationRules[index], derivedCommandLineKind, tmpVCProjectFileContent[index], platformProjectGenerators, generateUserFileContent ? tmpVCUserFileContent[index] : null, generateUserFileContent ? vcUserFileSettings : null);
				});

				for (int index = 0; index < _projectConfigAndTargetCombinations.Count; index++)
				{
					if (tmpVCProjectFileContent[index].Length > 0) 
					{
						vcProjectFileContent.Append(tmpVCProjectFileContent[index]);
					}

					if (tmpVCUserFileContent[index].Length > 0) 
					{
						vcUserFileContent.Append(tmpVCUserFileContent[index]);
					}
				}

				if (derivedCommandLineKind != NMakeCommandLineKind.Literal && commandLineKinds.Contains(derivedCommandLineKind))
				{
					vcProjectFileContent.AppendLine("  <Import Project=\"{0}\" />", VCProjectFileGenerator.GetNMakeCommandLinesPropsFileName(derivedCommandLineKind));
				}
			}

			{
				// Collapse common values
				{
					StringBuilder commonProjectFileContent = new();

					void AddProperties(IDictionary<DirectoryReference, string> directoryToStringDict, string commonPropertyPrefix, string propertyNamePrefix, string propertyValuePrefix)
					{
						Dictionary<string, string> updatedValues = new(StringComparer.Ordinal);
						List<KeyValuePair<DirectoryReference, string>> kvpList = [.. directoryToStringDict];
						kvpList.SortBy(kvp => kvp.Key);

						// Map each directory to a property
						{
							int propertyIndex = 0;

							StringBuilder propertyNameBuilder = new(propertyNamePrefix);
							int propertyNameBuilderLength = propertyNameBuilder.Length;
							string nextPropertyName = propertyNameBuilder.ToString();

							foreach (KeyValuePair<DirectoryReference, string> directoryKVP in kvpList)
							{
								string? value = directoryKVP.Value;
								if (String.IsNullOrEmpty(value))
								{
									continue;
								}

								if (updatedValues.TryAdd(value, nextPropertyName))
								{
									string propertyName = nextPropertyName;
									propertyNameBuilder.Append('_').Append(++propertyIndex);
									nextPropertyName = propertyNameBuilder.ToString();
									propertyNameBuilder.Length = propertyNameBuilderLength;
									directoryToStringDict[directoryKVP.Key] = propertyName;
								}
								else
								{
									directoryToStringDict[directoryKVP.Key] = updatedValues[value];
								}
							}
						}

						// Find the common property values
						Dictionary<string, string> valueToCommonPropertyDict = new(StringComparer.Ordinal);
						{
							Dictionary<string, int> valueAndCount = [];
							foreach (string propertyValue in updatedValues.Keys)
							{
								if (!String.IsNullOrEmpty(propertyValue))
								{
									IEnumerable<string> pathList = propertyValue.Split([';'], StringSplitOptions.RemoveEmptyEntries);
									foreach (string path in pathList)
									{
										if (valueAndCount.TryGetValue(path, out int pathCount))
										{
											valueAndCount[path] = ++pathCount;
										}
										else
										{
											valueAndCount[path] = 1;
										}
									}
								}
							}

							List<string> commonProperties = [.. valueAndCount.Where(kvp => kvp.Value > 1).Select(kvp => kvp.Key)];
							commonProperties.Sort(StringComparer.Ordinal);

							// Write out the common property values
							int commonPropertyValueIndex = 0;
							foreach (string? commonProperty in commonProperties)
							{
								string propertyName = commonPropertyPrefix;
								if (commonPropertyValueIndex > 0)
								{
									propertyName += "_" + commonPropertyValueIndex;
								}
								commonPropertyValueIndex++;
								valueToCommonPropertyDict.Add(commonProperty, $"$({propertyName})");
								commonProjectFileContent.AppendLine($"    <{propertyName}>{MSBuildEscaping.EscapeText(commonProperty)}</{propertyName}>");
							}
						}

						// Write out the updated properties
						foreach (KeyValuePair<string, string> kvp in updatedValues)
						{
							string[] pathArray = kvp.Key.Split([';'], StringSplitOptions.RemoveEmptyEntries);
							for (int index = 0; index < pathArray.Length; index++)
							{
								if (valueToCommonPropertyDict.TryGetValue(pathArray[index], out string? propertyValue) && !String.IsNullOrEmpty(propertyValue))
								{
									pathArray[index] = propertyValue;
								}
							}
							Array.Sort(pathArray, String.CompareOrdinal);
							string newValue = String.Join(";", pathArray);
							commonProjectFileContent.AppendLine($"    <{kvp.Value}>{propertyValuePrefix}{MSBuildEscaping.EscapeText(newValue)}</{kvp.Value}>");
						}
					}

					// Use short names on these because there are _a ton_ of them in the big projects. the vcxproj of our biggest project went from 70mb to 31mb

					//AdditionalIncludeDirectories
					AddProperties(directoryToIncludeSearchPaths, "AID", "ClCompile_AdditionalIncludeDirectories", "$(NMakeIncludeSearchPath);");

					//ForcedIncludeFiles
					AddProperties(directoryToForceIncludePaths, "FIF", "ClCompile_ForcedIncludeFiles", String.Empty);

					// AdditionalOptions
					{
						int valueIndex = 0;
						Dictionary<string, string> updatedValues = [];
						List<KeyValuePair<DirectoryReference, string?>> kvpList = [.. directoryToPchFile];
						kvpList.SortBy(kvp => kvp.Key);

						StringBuilder propertyNameBuilder = new("ClCompile_AdditionalOptions");
						int propertyNameBuilderLength = propertyNameBuilder.Length;
						string nextPropertyName = propertyNameBuilder.ToString();

						foreach (KeyValuePair<DirectoryReference, string?> directoryKVP in kvpList)
						{
							string? value = directoryKVP.Value;
							if (String.IsNullOrEmpty(value))
							{
								continue;
							}
							if (updatedValues.TryAdd(value, nextPropertyName))
							{
								string propertyName = nextPropertyName;
								propertyNameBuilder.Append('_').Append(++valueIndex);
								nextPropertyName = propertyNameBuilder.ToString();
								propertyNameBuilder.Length = propertyNameBuilderLength;

								commonProjectFileContent.AppendLine($"    <{propertyName}>$(AdditionalOptions) /Yu\"{MSBuildEscaping.EscapeText(value)}\"</{propertyName}>");
								directoryToPchFile[directoryKVP.Key] = propertyName;
							}
							else
							{
								directoryToPchFile[directoryKVP.Key] = updatedValues[value];
							}
						}
					}

					if (commonProjectFileContent.Length > 0)
					{
						vcProjectFileContent.AppendLine("  <PropertyGroup>");
						vcProjectFileContent.Append(commonProjectFileContent);
						vcProjectFileContent.AppendLine("  </PropertyGroup>");
					}
				}

				vcFiltersFileContent.AppendLine("  <ItemGroup>");

				vcProjectFileContent.AppendLine("  <ItemGroup>");

				// Add all file directories to the filters file as solution filters
				HashSet<string> filterDirectories = [];

				AliasedFile[] localAliasedFilesArray = [.. localAliasedFiles];
				Array.Sort(localAliasedFilesArray);

				foreach (AliasedFile aliasedFile in localAliasedFilesArray)
				{
					// No need to add the root directory relative to the project (it would just be an empty string!)
					if (!String.IsNullOrWhiteSpace(aliasedFile.ProjectPath))
					{
						filtersFileIsNeeded = EnsureFilterPathExists(aliasedFile.ProjectPath, vcFiltersFileContent, filterDirectories);
					}

					// Get the filetype as represented to Visual Studio
					VCFileType fileType = GetVCFileType(aliasedFile.FileSystemPath);
					string vcFileType = GetVCFileTypeString(fileType);

					if (!CanVCFileTypeBeCompiled(fileType))
					{
						vcProjectFileContent.AppendLine("    <{0} Include=\"{1}\"/>", vcFileType, MSBuildEscaping.EscapeLiteralAttribute(aliasedFile.FileSystemPath));
					}
					else
					{
						DirectoryReference directory = aliasedFile.Location.Directory;

						// Find the include search paths
						if (TryGetBuildEnvironment(directory, out BuildEnvironment? buildEnvironment))
						{
							StringBuilder clCompileInfo = new();
							if (directoryToIncludeSearchPaths.TryGetValue(directory, out string? directoryToIncludeSearchPathValue) && !String.IsNullOrEmpty(directoryToIncludeSearchPathValue))
							{
								clCompileInfo.AppendLine($"      <AdditionalIncludeDirectories>$({directoryToIncludeSearchPathValue})</AdditionalIncludeDirectories>");
							}

							if (directoryToForceIncludePaths.TryGetValue(directory, out string? directoryToForceIncludePathValue) && !String.IsNullOrEmpty(directoryToForceIncludePathValue))
							{
								clCompileInfo.AppendLine($"      <ForcedIncludeFiles>$({directoryToForceIncludePathValue})</ForcedIncludeFiles>");
							}

							if (!directoryToPchFile.IsEmpty)
							{
								string? pchHeaderFile = directoryToPchFile[directory];
								if (pchHeaderFile != null && _projectFileFormat >= VCProjectFileFormat.VisualStudio2022)
								{
									clCompileInfo.AppendLine($"      <AdditionalOptions>$({directoryToPchFile[directory]})</AdditionalOptions>");
								}
							}

							if (clCompileInfo.Length == 0)
							{
								vcProjectFileContent.AppendLine("    <{0} Include=\"{1}\"/>", vcFileType, MSBuildEscaping.EscapeLiteralAttribute(aliasedFile.FileSystemPath));
							}
							else
							{
								vcProjectFileContent.AppendLine("    <{0} Include=\"{1}\">", vcFileType, MSBuildEscaping.EscapeLiteralAttribute(aliasedFile.FileSystemPath));
								vcProjectFileContent.Append(clCompileInfo);
								vcProjectFileContent.AppendLine("    </{0}>", vcFileType);
							}
						}
						else
						{
							vcProjectFileContent.AppendLine("    <{0} Include=\"{1}\"/>", vcFileType, MSBuildEscaping.EscapeLiteralAttribute(aliasedFile.FileSystemPath));
						}
					}

					if (!String.IsNullOrWhiteSpace(aliasedFile.ProjectPath))
					{
						vcFiltersFileContent.AppendLine("    <{0} Include=\"{1}\">", vcFileType, MSBuildEscaping.EscapeLiteralAttribute(aliasedFile.FileSystemPath));
						vcFiltersFileContent.AppendLine("      <Filter>{0}</Filter>", Utils.CleanDirectorySeparators(MSBuildEscaping.EscapeLiteralText(aliasedFile.ProjectPath)));
						vcFiltersFileContent.AppendLine("    </{0}>", vcFileType);

						filtersFileIsNeeded = true;
					}
					else
					{
						// No need to specify the root directory relative to the project (it would just be an empty string!)
						vcFiltersFileContent.AppendLine("    <{0} Include=\"{1}\" />", vcFileType, MSBuildEscaping.EscapeLiteralAttribute(aliasedFile.FileSystemPath));
					}
				}

				vcProjectFileContent.AppendLine("  </ItemGroup>");

				vcFiltersFileContent.AppendLine("  </ItemGroup>");
			}

			// For Installed engine builds, include engine source in the source search paths if it exists. We never build it locally, so the debugger can't find it.
			if (Unreal.IsEngineInstalled() && !IsStubProject)
			{
				vcProjectFileContent.AppendLine("  <PropertyGroup>");
				vcProjectFileContent.Append("    <SourcePath>");
				foreach (string directoryName in Directory.EnumerateDirectories(Unreal.EngineSourceDirectory.FullName, "*", SearchOption.AllDirectories))
				{
					if (Directory.EnumerateFiles(directoryName, "*.cpp").Any())
					{
						vcProjectFileContent.Append(MSBuildEscaping.EscapeLiteralText(directoryName));
						vcProjectFileContent.Append(';');
					}
				}
				vcProjectFileContent.AppendLine("</SourcePath>");
				vcProjectFileContent.AppendLine("  </PropertyGroup>");
			}

			string outputManifestString = "";
			if (!IsStubProject)
			{
				foreach (UnrealTargetPlatform platform in projectPlatforms)
				{
					VSSettings vsSettings = new(platform, UnrealTargetConfiguration.Development, _projectFileFormat, null);
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
					if (projGenerator != null && projGenerator.HasVisualStudioSupport(vsSettings))
					{
						// @todo projectfiles: Serious hacks here because we are trying to emit one-time platform-specific sections that need information
						//    about a target type, but the project file may contain many types of targets!  Some of this logic will need to move into
						//    the per-target configuration writing code.
						TargetType hackTargetType = TargetType.Game;
						FileReference? hackTargetFilePath = null;
						foreach (ProjectConfigAndTargetCombination combination in _projectConfigAndTargetCombinations)
						{
							if (combination.Platform == platform &&
								combination.ProjectTarget!.TargetRules != null &&
								combination.ProjectTarget.TargetRules.Type == hackTargetType)
							{
								hackTargetFilePath = combination.ProjectTarget.TargetFilePath;// ProjectConfigAndTargetCombinations[0].ProjectTarget.TargetFilePath;
								break;
							}
						}

						if (hackTargetFilePath != null)
						{
							outputManifestString += projGenerator.GetVisualStudioOutputManifestSection(vsSettings, hackTargetType, hackTargetFilePath, ProjectFilePath);
						}
					}
				}
			}

			vcProjectFileContent.Append(outputManifestString); // output manifest must come before the Cpp.targets file.
			vcProjectFileContent.AppendLine("  <ItemDefinitionGroup>");
			vcProjectFileContent.AppendLine("  </ItemDefinitionGroup>");
			vcProjectFileContent.AppendLine("  <Import Project=\"$(VCTargetsPath)\\Microsoft.Cpp.targets\" />");
			// Make sure CleanDependsOn is defined empty so the CppClean task isn't run when cleaning targets (use makefile instead)
			vcProjectFileContent.AppendLine("  <PropertyGroup>");
			vcProjectFileContent.AppendLine("    <CleanDependsOn> $(CleanDependsOn); </CleanDependsOn>");
			vcProjectFileContent.AppendLine("    <CppCleanDependsOn></CppCleanDependsOn>");
			vcProjectFileContent.AppendLine("  </PropertyGroup>");

			FileReference[] vsTestRunSettingsFiles = [.. ProjectTargets.Select(target => target.TargetRules?.VSTestRunSettingsFile)
				.Where(file => file != null).Select(file => file!).Distinct()];
			if (vsTestRunSettingsFiles.Length == 1)
			{
				string runSettingsRelativePath = vsTestRunSettingsFiles[0].MakeRelativeTo(ProjectFilePath.Directory);
				vcProjectFileContent.AppendLine("  <PropertyGroup>");
				vcProjectFileContent.AppendLine($"    <RunSettingsFilePath>$(ProjectDir){MSBuildEscaping.EscapeLiteralText(runSettingsRelativePath)}</RunSettingsFilePath>");
				vcProjectFileContent.AppendLine("  </PropertyGroup>");
			}
			else if (vsTestRunSettingsFiles.Length > 1)
			{
				string files = String.Join(", ", vsTestRunSettingsFiles.Select(file => file!.FullName));
				logger.LogWarning("Inconsistent VSTest run settings files for project '{ProjectFilePath}': {Files}", ProjectFilePath, files);
			}

			if (!IsStubProject)
			{
				foreach (UnrealTargetPlatform platform in projectPlatforms)
				{
					PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
					VSSettings vsSettings = new(platform, UnrealTargetConfiguration.Development, _projectFileFormat, null);
					if (projGenerator != null && projGenerator.HasVisualStudioSupport(vsSettings))
					{
						projGenerator.GetVisualStudioTargetOverrides(vsSettings, vcProjectFileContent);
					}
				}
			}
			vcProjectFileContent.AppendLine("  <ImportGroup Label=\"ExtensionTargets\">");
			vcProjectFileContent.AppendLine("  </ImportGroup>");

			WriteTargets(projectPlatforms, platformProjectGenerators, vcProjectFileContent);

			vcProjectFileContent.AppendLine("</Project>");

			vcFiltersFileContent.AppendLine("</Project>");

			if (generateUserFileContent)
			{
				vcUserFileContent.AppendLine("</Project>");
			}

			// Save the project file
			if (success)
			{
				success = ProjectFileGenerator.WriteFileIfChanged(ProjectFilePath.FullName, vcProjectFileContent.ToString(), logger);
			}

			// Save the filters file
			if (success)
			{
				// Create a path to the project file's filters file
				string vcFiltersFilePath = ProjectFilePath.FullName + ".filters";
				if (filtersFileIsNeeded)
				{
					success = ProjectFileGenerator.WriteFileIfChanged(vcFiltersFilePath, vcFiltersFileContent.ToString(), logger);
				}
				else
				{
					logger.LogDebug("Deleting Visual C++ filters file which is no longer needed: {File}", vcFiltersFilePath);

					// Delete the filters file, if one exists.  We no longer need it
					try
					{
						File.Delete(vcFiltersFilePath);
					}
					catch (Exception)
					{
						logger.LogInformation("Error deleting filters file (file may not be writable): {File}", vcFiltersFilePath);
					}
				}
			}

			// Save the user file, if required
			if (vcUserFileContent.Length > 0)
			{
				// Create a path to the project file's user file
				string vcUserFilePath = ProjectFilePath.FullName + ".user";
				// Never overwrite the existing user path as it will cause them to lose their settings
				if (ProjectFileGenerator.ForceUpdateAllFiles || File.Exists(vcUserFilePath) == false)
				{
					success = ProjectFileGenerator.WriteFileIfChanged(vcUserFilePath, vcUserFileContent.ToString(), logger);
				}
				else
				{
					success = PatchVCUserFile(vcUserFilePath, vcUserFileContent.ToString(), vcUserFileSettings, logger);
				}
			}

			return success;
		}

		private static bool PatchVCUserFile(string fileName, string newFileContents, VisualStudioUserFileSettings userFileSettings, ILogger logger)
		{
			// Before we start, see if any relevant property is present in the new contents.
			if (userFileSettings.PropertiesToPatch.Any(newFileContents.Contains) == false)
			{
				return true;
			}

			XDocument currentContent;
			try
			{
				currentContent = XDocument.Load(fileName);
			}
			catch (Exception ex)
			{
				string message = String.Format("Error while trying to parse XML file {0}.", fileName);
				logger.LogError("{Message}", message);
				throw new BuildException(ex, message);
			}

			XDocument newContent;
			try
			{
				newContent = XDocument.Parse(newFileContents);
			}
			catch (Exception ex)
			{
				string message = String.Format("Error while trying to parse XML new data for file {0} ('{1}').", fileName, newFileContents);
				logger.LogError("{Message}", message);
				throw new BuildException(ex, message);
			}

			if (currentContent.Root == null || newContent.Root == null)
			{
				return true;
			}

			XNamespace ns = newContent.Root.Name.Namespace;
			// Skip patching if namespaces don't match (should never be the case?)
			if (ns != currentContent.Root.Name.Namespace)
			{
				return false;
			}

			// Create dictionaries with key == Condition of each <PropertyGroup> and value == <PropertyGroup> XElement itself for both current and new document.
			Dictionary<string, XElement> currentPropertyGroups = currentContent
				.Descendants(ns + "PropertyGroup")
				.Select(element => (Attribute: element.Attribute("Condition"), Element: element))
				.Where(pair => pair.Attribute != null)
				.ToDictionary(pair => pair.Attribute!.Value, pair => pair.Element);

			Dictionary<string, XElement> newPropertyGroups = newContent
				.Descendants(ns + "PropertyGroup")
				.Select(element => (Attribute: element.Attribute("Condition"), Element: element))
				.Where(pair => pair.Attribute != null)
				.ToDictionary(pair => pair.Attribute!.Value, pair => pair.Element);

			bool needsSaving = false;

			// Go over every <PropertyGroup> in new document.
			foreach ((string attribute, XElement newPropertyGroup) in newPropertyGroups)
			{
				// Check if new document <PropertyGroup> contains any properties that we need to patch in the current document.
				if (newPropertyGroup.Elements().Any(element => userFileSettings.PropertiesToPatch.Contains(element.Name.LocalName)) == false)
				{
					continue;
				}

				// Check if <PropertyGroup> with same "Condition" attribute already exist in the current document.
				// If yes, update required properties in existing <PropertyGroup> but preserve any other property in current document order.
				if (currentPropertyGroups.TryGetValue(attribute, out XElement? currentPropertyGroup))
				{
					// Preserve values from current document for relevant properties by patching corresponding properties in new document. 
					IEnumerable<XElement> elementsToPreserveValuesFrom = currentPropertyGroup
						.Elements()
						.Where(element => userFileSettings.PropertiesToPatchOrderButPreserveValue.Contains(element.Name.LocalName));
					foreach (XElement currentElement in elementsToPreserveValuesFrom)
					{
						XElement? newElement = newPropertyGroup.Element(currentElement.Name);
						newElement?.Value = currentElement.Value;
					}

					XElement[] currentPropertyGroupElementsForPatch = [.. currentPropertyGroup
						.Elements()
						.Where(element => userFileSettings.PropertiesToPatch.Contains(element.Name.LocalName))];

					XElement[] newPropertyGroupElementsForPatch = [.. newPropertyGroup
						.Elements()
						.Where(element => userFileSettings.PropertiesToPatch.Contains(element.Name.LocalName))];

					// Check if all properties are already has the correct value and order, and skip patching if so.
					if (currentPropertyGroupElementsForPatch.Length == newPropertyGroupElementsForPatch.Length &&
						!currentPropertyGroupElementsForPatch.Where((currentProperty, i) => currentProperty.Name != newPropertyGroupElementsForPatch[i].Name || currentProperty.Value != newPropertyGroupElementsForPatch[i].Value).Any())
					{
						continue;
					}

					// Remove all existing properties that we need to update from existing document, this simplifies logic of adding them,
					// because we need to update the values and ensure the order of properties is as declared in the new document,
					// because the order of properties is important for MSBuild when one property uses a value of another property.
					currentPropertyGroupElementsForPatch.Remove();

					// Add new properties to existing <PropertyGroup> in the order as they are defined in new document.
					currentPropertyGroup.Add(newPropertyGroupElementsForPatch);

					needsSaving = true;
				}
				else // Otherwise add new <PropertyGroup> as-is to the end of existing document.
				{
					currentContent.Root.Add(newPropertyGroup);
					needsSaving = true;
				}
			}

			if (needsSaving)
			{
				try
				{
					currentContent.Save(fileName);
					logger.LogDebug("Patching {Path}.", Path.GetFileName(fileName));
				}
				catch (Exception ex)
				{
					string message = String.Format("Error while trying to write file {0}. The file is probably read-only.", fileName);
					logger.LogError("{Message}", message);
					throw new BuildException(ex, message);
				}
			}
			else
			{
				logger.LogDebug("{Path} doesn't require patching.", Path.GetFileName(fileName));
			}

			return true;
		}

		private class ProjectConfigurationForGenerator : ProjectBuildConfiguration
		{
			public override string ConfigurationName => _combination.ProjectConfigurationName;
			public override string BuildCommand => $"{EscapePath(MSBuildEscaping.EscapeLiteral(NormalizeProjectPath(_commandBuilder.BuildScript)))} {_commandBuilder.GetBuildArguments()}";

			private readonly ProjectConfigAndTargetCombination _combination;
			private readonly BuildCommandBuilder _commandBuilder;

			public ProjectConfigurationForGenerator(ProjectConfigAndTargetCombination inCombination, BuildCommandBuilder inCommandBuilder)
			{
				_combination = inCombination;
				_commandBuilder = inCommandBuilder;
			}
		}

		/// <summary>
		/// Write additional Target elements if needed by per-platform generators.
		/// </summary>
		/// <param name="projectPlatforms"></param>
		/// <param name="platformProjectGenerators"></param>
		/// <param name="vcProjectFileContent"></param>
		private void WriteTargets(List<UnrealTargetPlatform> projectPlatforms, PlatformProjectGeneratorCollection platformProjectGenerators, StringBuilder vcProjectFileContent)
		{
			foreach (UnrealTargetPlatform platform in projectPlatforms)
			{
				PlatformProjectGenerator? projGenerator = platformProjectGenerators.GetPlatformProjectGenerator(platform, true);
				if (projGenerator != null && projGenerator.HasVisualStudioTargets(platform))
				{
					IEnumerable<ProjectConfigAndTargetCombination> platformCombinations = _projectConfigAndTargetCombinations!.Where(combination => combination.Platform == platform);

					if (platformCombinations.Any())
					{
						List<ProjectBuildConfiguration> platformConfigurations = [.. platformCombinations.Select(combination =>
							{
								string uprojectPath = "";
								if (IsForeignProject)
								{
									uprojectPath = String.Format("\"{0}\"", InsertPathVariables(combination.ProjectTarget!.UnrealProjectFilePath!));
								}

								BuildCommandBuilder builder = CreateArgumentsBuilder(combination, uprojectPath, projGenerator);

								return new ProjectConfigurationForGenerator(combination, builder) as ProjectBuildConfiguration;
							}
						)];

						projGenerator.GetVisualStudioTargetsString(platform, platformConfigurations, vcProjectFileContent);
					}
				}
			}
		}

		private static bool EnsureFilterPathExists(string filterRelativeSourceDirectory, StringBuilder vcFiltersFileContent, HashSet<string> filterDirectories)
		{
			// We only want each directory to appear once in the filters file
			string pathRemaining = Utils.CleanDirectorySeparators(filterRelativeSourceDirectory);
			bool filtersFileIsNeeded = false;
			if (!filterDirectories.Contains(pathRemaining))
			{
				// Make sure all subdirectories leading up to this directory each have their own filter, too!
				List<string> allDirectoriesInPath = [];
				string pathSoFar = "";
				for (; ; )
				{
					if (pathRemaining.Length > 0)
					{
						int slashIndex = pathRemaining.IndexOf(Path.DirectorySeparatorChar, StringComparison.Ordinal);
						string splitDirectory;
						if (slashIndex != -1)
						{
							splitDirectory = pathRemaining.Substring(0, slashIndex);
							pathRemaining = pathRemaining.Substring(splitDirectory.Length + 1);
						}
						else
						{
							splitDirectory = pathRemaining;
							pathRemaining = "";
						}
						if (!String.IsNullOrEmpty(pathSoFar))
						{
							pathSoFar += Path.DirectorySeparatorChar;
						}
						pathSoFar += splitDirectory;

						allDirectoriesInPath.Add(pathSoFar);
					}
					else
					{
						break;
					}
				}

				foreach (string leadingDirectory in allDirectoriesInPath)
				{
					if (filterDirectories.Add(leadingDirectory))
					{
						// Generate a unique stable GUID for this folder by hashing the LeadingDirectory string
						// NOTE: When saving generated project files, we ignore differences in GUIDs if every other part of the file
						//       matches identically with the pre-existing file
						string filterGUID = VCProjectFileGenerator.MakeSha256Guid(leadingDirectory).ToString("B").ToUpperInvariant();

						vcFiltersFileContent.AppendLine("    <Filter Include=\"{0}\">", MSBuildEscaping.EscapeLiteralAttribute(leadingDirectory));
						vcFiltersFileContent.AppendLine("      <UniqueIdentifier>{0}</UniqueIdentifier>", filterGUID);
						vcFiltersFileContent.AppendLine("    </Filter>");

						filtersFileIsNeeded = true;
					}
				}
			}

			return filtersFileIsNeeded;
		}

		private enum VCFileType
		{
			None,
			CCode,
			Header,
			Inline,
			Resource,
			Manifest,
		};

		/// <summary>
		/// Returns the VCFileType string based on the VCFileType enum.
		/// </summary>
		/// <param name="fileType"></param>
		/// <returns>Name of the element in MSBuild project file for this file type</returns>
		private string GetVCFileTypeString(VCFileType fileType)
		{
			switch (fileType)
			{
				default:
				case VCFileType.None:
					return "None";
				case VCFileType.CCode:
					return "ClCompile";
				case VCFileType.Header:
					return _settings.HeadersAsClCompile ? "ClCompile" : "ClInclude";
				case VCFileType.Inline:
					return "ClInclude";
				case VCFileType.Resource:
					return "ResourceCompile";
				case VCFileType.Manifest:
					return "Manifest";
			}
		}

		private static bool CanVCFileTypeBeIncluded(VCFileType fileType)
		{
			return fileType == VCFileType.Header || fileType == VCFileType.Inline;
		}

		private bool CanVCFileTypeBeCompiled(VCFileType fileType)
		{
			return fileType == VCFileType.CCode || (fileType == VCFileType.Header && _settings.HeadersAsClCompile);
		}

		/// <summary>
		/// Returns the VCFileType enum value based on the file path.
		/// </summary>
		/// <param name="path">The path of the file to return type for.</param>
		/// <returns>VCFileType enum value for this file.</returns>
		private static VCFileType GetVCFileType(string path)
		{
			// What type of file is this?
			if (path.EndsWith(".h", StringComparison.InvariantCultureIgnoreCase))
			{
				return VCFileType.Header;
			}
			if (path.EndsWith(".inl", StringComparison.InvariantCultureIgnoreCase))
			{
				return VCFileType.Inline;
			}
			if (path.EndsWith(".cpp", StringComparison.InvariantCultureIgnoreCase))
			{
				return VCFileType.CCode;
			}
			if (path.EndsWith(".rc", StringComparison.InvariantCultureIgnoreCase))
			{
				return VCFileType.Resource;
			}
			if (path.EndsWith(".manifest", StringComparison.InvariantCultureIgnoreCase))
			{
				return VCFileType.Manifest;
			}

			return VCFileType.None;
		}

		// Helper class to generate NMake build commands and arguments
		public class BuildCommandBuilder
		{
			public bool EditorDependsOnShaderCompileWorker = true;
			public bool BuildLiveCodingConsole;
			public bool AddFastPDBToProjects;

			public bool IsForeignProject;
			public bool UsePrecompiled;
			public bool IsFromMSBuild;

			public PlatformProjectGenerator? ProjectGenerator;

			public FileReference BuildScript { get; }
			public FileReference RebuildScript { get; }
			public FileReference CleanScript { get; }

			private readonly string? _buildToolOverride;

			private readonly string _uprojectPath;

			private readonly VSSettings _vsSettings;
			private readonly ProjectTarget _projectTarget;

			public BuildCommandBuilder(VSSettings inVSSettings, ProjectTarget inProjectTarget, string inUProjectPath, string? inBuildToolOverride = null)
			{
				_vsSettings = inVSSettings;
				_projectTarget = inProjectTarget;
				_uprojectPath = inUProjectPath;
				_buildToolOverride = inBuildToolOverride;

				DirectoryReference batchFilesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles");
				BuildScript = FileReference.Combine(batchFilesDirectory, "Build.bat");
				RebuildScript = FileReference.Combine(batchFilesDirectory, "Rebuild.bat");
				CleanScript = FileReference.Combine(batchFilesDirectory, "Clean.bat");
			}

			public string GetBuildArguments(bool allowExtraTargets = true)
			{
				TargetRules targetRulesObject = _projectTarget.TargetRules!;
				string targetName = _projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions();

				StringBuilder buildArguments = new();

				buildArguments.AppendFormat("{0} {1} {2}", targetName, _vsSettings.Platform.ToString(), _vsSettings.Configuration.ToString());
				if (_uprojectPath.Length > 0)
				{
					buildArguments.AppendFormat(" -Project={0}", _uprojectPath);
				}

				List<string> extraTargets = [];
				if (!UsePrecompiled && allowExtraTargets)
				{
					if (targetRulesObject.Type == TargetType.Editor && EditorDependsOnShaderCompileWorker && !Unreal.IsEngineInstalled())
					{
						string projParam = _uprojectPath.Length > 0 ? $" -Project=\\\"{_uprojectPath.Trim('"')}\\\"" : "";
						extraTargets.Add($"ShaderCompileWorker Win64 Development{projParam}");
					}
					if (targetRulesObject.bWithLiveCoding && BuildLiveCodingConsole && !Unreal.IsEngineInstalled() && targetRulesObject.Name != "LiveCodingConsole")
					{
						extraTargets.Add(targetRulesObject.bUseDebugLiveCodingConsole ? "LiveCodingConsole Win64 Debug" : "LiveCodingConsole Win64 Development");
					}
				}

				if (extraTargets.Count > 0)
				{
					buildArguments.Replace("\"", "\\\"");
					buildArguments.Insert(0, "-Target=\"");
					buildArguments.Append('"');
					foreach (string extraTarget in extraTargets)
					{
						buildArguments.AppendFormat(" -Target=\"{0} -Quiet\"", extraTarget);
					}
				}

				if (UsePrecompiled)
				{
					buildArguments.Append(" -UsePrecompiled");
				}

				// Always wait for the mutex between UBT invocations, so that building the whole solution doesn't fail.
				buildArguments.Append(" -WaitMutex");

				if (IsFromMSBuild)
				{
					buildArguments.Append(" -FromMsBuild");
				}

				if (AddFastPDBToProjects)
				{
					// Pass Fast PDB option to make use of Visual Studio's /DEBUG:FASTLINK option
					buildArguments.Append(" -FastPDB");
				}

				if (_buildToolOverride != null)
				{
					buildArguments.AppendFormat(" {0}", _buildToolOverride);
				}

				if (ProjectGenerator != null)
				{
					buildArguments.Append(ProjectGenerator.GetExtraBuildArguments(_vsSettings));
				}

				if (_vsSettings.Architecture != null)
				{
					buildArguments.AppendFormat(" -architecture={0}", _vsSettings.Architecture);
				}

				return buildArguments.ToString();
			}
		}

		private BuildCommandBuilder CreateArgumentsBuilder(ProjectConfigAndTargetCombination combination, string uprojectPath, PlatformProjectGenerator? projGenerator)
		{
			BuildCommandBuilder builder = new(new VSSettings(combination.Platform!.Value, combination.Configuration, _projectFileFormat, combination.Architecture),
				combination.ProjectTarget!, uprojectPath, _buildToolOverride)
			{
				ProjectGenerator = projGenerator,
				EditorDependsOnShaderCompileWorker = _settings.EditorDependsOnShaderCompileWorker,
				BuildLiveCodingConsole = _settings.BuildLiveCodingConsole,
				AddFastPDBToProjects = _settings.AddFastPDBToProjects,
				IsForeignProject = IsForeignProject,
				UsePrecompiled = _usePrecompiled,
				// Always include a flag to format log messages for MSBuild
				IsFromMSBuild = true
			};

			return builder;
		}

		/// <summary>
		/// Gets the property group that overrides the default AdditionalOptions for one project configuration
		/// </summary>
		/// <param name="projectConfigurationAndPlatformName">The 'Configuration|Platform' name of the project configuration</param>
		/// <param name="additionalOptions">AdditionalOptions of the project configuration</param>
		/// <param name="defaultAdditionalOptions">AdditionalOptions written for all configurations</param>
		/// <returns>The property group, or an empty string if the options match the default</returns>
		internal static string GetAdditionalOptionsOverride(string? projectConfigurationAndPlatformName, string additionalOptions, string defaultAdditionalOptions)
		{
			if (additionalOptions == defaultAdditionalOptions)
			{
				return String.Empty;
			}

			// The condition includes the configuration because platforms without Visual Studio support share the VS platform name of the host platform
			StringBuilder propertyGroup = new();
			propertyGroup.AppendLine("  <PropertyGroup Condition=\"'$(Configuration)|$(Platform)'=='" + projectConfigurationAndPlatformName + "'\">");
			propertyGroup.AppendLine("    <AdditionalOptions>{0}</AdditionalOptions>", MSBuildEscaping.EscapeText(additionalOptions));
			propertyGroup.AppendLine("  </PropertyGroup>");
			return propertyGroup.ToString();
		}

		/// <summary>
		/// Creates the target rules for the platform, configuration and architecture of a combination
		/// </summary>
		/// <param name="combination">The combination to create rules for</param>
		/// <returns>The rules, the target's default rules if creation fails, or null if the combination writes no build configuration</returns>
		private static TargetRules? CreateCombinationRules(ProjectConfigAndTargetCombination combination)
		{
			ProjectTarget? projectTarget = combination.ProjectTarget;
			if (projectTarget == null || combination.Platform == null)
			{
				return null;
			}

			UnrealTargetPlatform platform = combination.Platform.Value;
			if (Unreal.IsEngineInstalled() && projectTarget.TargetRules != null && !projectTarget.SupportedPlatforms.Contains(platform))
			{
				return null;
			}

			try
			{
				if (combination.Architecture != null)
				{
					return projectTarget.CreateRulesDelegateWithArch(platform, combination.Configuration, combination.Architecture.Value);
				}
				return projectTarget.CreateRulesDelegate(platform, combination.Configuration);
			}
			catch (BuildException)
			{
				return projectTarget.TargetRules;
			}
		}

		/// <summary>
		/// Writes the property groups of one project configuration
		/// </summary>
		/// <param name="projectName">Name of the project</param>
		/// <param name="combination">Configuration to write</param>
		/// <param name="combinationRules">Target rules created for the configuration by CreateCombinationRules</param>
		/// <param name="derivedCommandLineKind">Kind of rebuild and clean command lines that a shared property sheet derives, so they are not written</param>
		/// <param name="vcProjectFileContent">Receives the project file content</param>
		/// <param name="platformProjectGenerators">Platform project generators</param>
		/// <param name="vcUserFileContent">Receives the user file content, or null</param>
		/// <param name="vcUserFileSettings">User file settings, or null</param>
		/// <returns>Kind of the rebuild and clean command lines of the configuration</returns>
		private NMakeCommandLineKind WriteConfiguration(string projectName, ProjectConfigAndTargetCombination combination, TargetRules? combinationRules, NMakeCommandLineKind derivedCommandLineKind, StringBuilder vcProjectFileContent, PlatformProjectGeneratorCollection platformProjectGenerators, StringBuilder? vcUserFileContent, VisualStudioUserFileSettings? vcUserFileSettings)
		{
			NMakeCommandLineKind commandLineKind = NMakeCommandLineKind.Literal;
			UnrealTargetConfiguration configuration = combination.Configuration;

			PlatformProjectGenerator? projGenerator = combination.Platform != null ? platformProjectGenerators.GetPlatformProjectGenerator(combination.Platform.Value, true) : null;

			FileReference? uprojectPathNullable = combination.ProjectTarget?.UnrealProjectFilePath;
			string uprojectPath = "";
			if (uprojectPathNullable != null)
			{
				uprojectPath = String.Format("\"{0}\"", InsertPathVariables(uprojectPathNullable));
			}

			string conditionString = "Condition=\"'$(Configuration)|$(Platform)'=='" + combination.ProjectConfigurationAndPlatformName + "'\"";

			{
				// Add custom import info
				if (projGenerator != null)
				{
					StringBuilder customImportGroupInfo = new();
					projGenerator.GetVisualStudioImportGroupProperties(new(combination.Platform!.Value, configuration, _projectFileFormat, null), customImportGroupInfo);
					if (customImportGroupInfo.Length != 0)
					{
						vcProjectFileContent.AppendLine("  <ImportGroup {0} Label=\"PropertySheets\">", conditionString);
						vcProjectFileContent.Append(customImportGroupInfo);
						vcProjectFileContent.AppendLine("  </ImportGroup>");
					}
				}

				DirectoryReference projectDirectory = ProjectFilePath.Directory;
				FileReference? nmakePath = null;

				if (IsStubProject)
				{
					vcProjectFileContent.AppendLine("  <PropertyGroup {0}>", conditionString);
					vcProjectFileContent.AppendLine("    <NMakeBuildCommandLine>@rem Nothing to do.</NMakeBuildCommandLine>");
					vcProjectFileContent.AppendLine("    <NMakeReBuildCommandLine>@rem Nothing to do.</NMakeReBuildCommandLine>");
					vcProjectFileContent.AppendLine("    <NMakeCleanCommandLine>@rem Nothing to do.</NMakeCleanCommandLine>");
					if (ProjectFileGenerator.VisualStudioLinux)
					{
						vcProjectFileContent.AppendLine("    <BuildCommandLine>$(NMakeBuildCommandLine)</BuildCommandLine>");
						vcProjectFileContent.AppendLine("    <ReBuildCommandLine>$(NMakeReBuildCommandLine)</ReBuildCommandLine>");
						vcProjectFileContent.AppendLine("    <CleanCommandLine>$(NMakeCleanCommandLine)</CleanCommandLine>");
						vcProjectFileContent.AppendLine("    <LocalBuildOutputs />");
						vcProjectFileContent.AppendLine("    <SourcesToCopyRemotelyOverride />");
					}
					vcProjectFileContent.AppendLine("  </PropertyGroup>");
				}
				else if (Unreal.IsEngineInstalled() && combination.ProjectTarget != null && combination.ProjectTarget.TargetRules != null &&
					(combination.Platform == null || !combination.ProjectTarget.SupportedPlatforms.Contains(combination.Platform.Value)))
				{
					string targetName = MSBuildEscaping.EscapeText(combination.ProjectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions());
					string validPlatforms = MSBuildEscaping.EscapeText(String.Join(", ", combination.ProjectTarget.SupportedPlatforms.Select(x => x.ToString())));

					vcProjectFileContent.AppendLine("  <PropertyGroup {0}>", conditionString);
					vcProjectFileContent.AppendLine("    <NMakeBuildCommandLine>@echo {0} is not a supported platform for {1}. Valid platforms are {2}.</NMakeBuildCommandLine>", combination.Platform!, targetName, validPlatforms);
					vcProjectFileContent.AppendLine("    <NMakeReBuildCommandLine>@echo {0} is not a supported platform for {1}. Valid platforms are {2}.</NMakeReBuildCommandLine>", combination.Platform!, targetName, validPlatforms);
					vcProjectFileContent.AppendLine("    <NMakeCleanCommandLine>@echo {0} is not a supported platform for {1}. Valid platforms are {2}.</NMakeCleanCommandLine>", combination.Platform!, targetName, validPlatforms);
					vcProjectFileContent.AppendLine("    <NMakeOutput/>");
					if (ProjectFileGenerator.VisualStudioLinux)
					{
						vcProjectFileContent.AppendLine("    <BuildCommandLine>$(NMakeBuildCommandLine)</BuildCommandLine>");
						vcProjectFileContent.AppendLine("    <ReBuildCommandLine>$(NMakeReBuildCommandLine)</ReBuildCommandLine>");
						vcProjectFileContent.AppendLine("    <CleanCommandLine>$(NMakeCleanCommandLine)</CleanCommandLine>");
						vcProjectFileContent.AppendLine("    <LocalBuildOutputs />");
						vcProjectFileContent.AppendLine("    <SourcesToCopyRemotelyOverride />");
					}
					vcProjectFileContent.AppendLine("  </PropertyGroup>");
				}
				else
				{
					UnrealTargetPlatform platform = combination.Platform!.Value;
					if (combinationRules == null || combination.ProjectTarget == null)
					{
						throw new BuildException($"Could not create target rules for {combination}.");
					}
					TargetRules targetRulesObject = combinationRules;
					FileReference targetFilePath = combination.ProjectTarget.TargetFilePath;
					string ubtPlatformName = platform.ToString();
					string ubtConfigurationName = configuration.ToString();
					VSSettings vsSettings = new(platform, configuration, _projectFileFormat, null);
					if (combination.Architecture != null)
					{
						vsSettings.Architecture = combination.Architecture;
					}

					// Setup output path
					UEBuildPlatform buildPlatform = UEBuildPlatform.GetBuildPlatform(platform);

					// Figure out if this is a monolithic build
					bool shouldCompileMonolithic = buildPlatform.ShouldCompileMonolithicBinary(platform) | (targetRulesObject.LinkType == TargetLinkType.Monolithic);

					// Get the .uproject directory
					DirectoryReference? uprojectDirectory = DirectoryReference.FromFile(combination.ProjectTarget.UnrealProjectFilePath);

					bool outputExecutableToEngineBinaries = UEBuildTarget.ShouldOutputExecutableToEngineBinaries(new ReadOnlyTargetRules(targetRulesObject), shouldCompileMonolithic);

					// Get the output directory
					DirectoryReference rootOutputDirectory;
					if (uprojectDirectory != null && (shouldCompileMonolithic || targetRulesObject.BuildEnvironment == TargetBuildEnvironment.Unique) && targetRulesObject.File!.IsUnderDirectory(uprojectDirectory))
					{
						rootOutputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(uprojectDirectory, targetRulesObject.File!);
					}
					else if (outputExecutableToEngineBinaries)
					{
						rootOutputDirectory = Unreal.EngineDirectory;
					}
					else
					{
						rootOutputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, targetRulesObject.File!);
					}

					if (targetRulesObject.OutputFile != null)
					{
						nmakePath = FileReference.Combine(rootOutputDirectory, targetRulesObject.OutputFile);
					}
					else
					{
						// Get the output directory
						DirectoryReference outputDirectory = DirectoryReference.Combine(rootOutputDirectory, "Binaries", ubtPlatformName);

						if (!String.IsNullOrEmpty(targetRulesObject.ExeBinariesSubFolder))
						{
							outputDirectory = DirectoryReference.Combine(outputDirectory, targetRulesObject.ExeBinariesSubFolder);
						}

						// Get the executable name (minus any platform or config suffixes)
						string baseExeName = targetRulesObject.Name;
						if (!shouldCompileMonolithic && targetRulesObject.Type != TargetType.Program && targetRulesObject.BuildEnvironment != TargetBuildEnvironment.Unique && !outputExecutableToEngineBinaries)
						{
							baseExeName = "Unreal" + targetRulesObject.Type.ToString();
						}

						// Make the output file path
						nmakePath = FileReference.Combine(outputDirectory, baseExeName);
						if (configuration != targetRulesObject.UndecoratedConfiguration)
						{
							nmakePath += targetRulesObject.DecoratedSeparator + ubtPlatformName + targetRulesObject.DecoratedSeparator + ubtConfigurationName;
						}
						if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(targetRulesObject.Architectures))
						{
							nmakePath += targetRulesObject.Architecture.ToString();
						}
						else if (combination.Architecture != null) // support the case where the project/platform combination explicitly sets an architecture(e.g. Win64)
						{
							UnrealArch architecture = (UnrealArch)combination.Architecture;
							if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(new UnrealArchitectures(architecture)))
							{
								nmakePath += architecture.ToString();
							}
						}
						nmakePath += buildPlatform.GetBinaryExtension(UEBuildBinaryType.Executable);
					}

					vcProjectFileContent.AppendLine("  <PropertyGroup {0}>", conditionString);

					if (projGenerator != null)
					{
						StringBuilder pathsStringBuilder = new();
						projGenerator.GetVisualStudioPathsEntries(vsSettings, targetRulesObject.Type, targetFilePath, ProjectFilePath, nmakePath, pathsStringBuilder);
						vcProjectFileContent.Append(pathsStringBuilder);
					}

					// This is the standard UE based project NMake build line:
					//	..\..\Build\BatchFiles\Build.bat <TARGETNAME> <PLATFORM> <CONFIGURATION>
					//	ie ..\..\Build\BatchFiles\Build.bat BlankProgram Win64 Debug

					BuildCommandBuilder builder = CreateArgumentsBuilder(combination, uprojectPath, projGenerator);
					string buildArguments = MSBuildEscaping.EscapeText(builder.GetBuildArguments());

					// NMake Build command line
					if (targetRulesObject.IsTestTarget)
					{
						commandLineKind = NMakeCommandLineKind.Test;
						vcProjectFileContent.AppendLine("    <NMakeBuildCommandLine>$(BuildBatchScript) {0} -Mode=Test</NMakeBuildCommandLine>", buildArguments);
						if (derivedCommandLineKind != commandLineKind)
						{
							vcProjectFileContent.AppendLine("    <NMakeReBuildCommandLine>$(BuildBatchScript) {0} -Mode=Test -RebuildTests</NMakeReBuildCommandLine>", buildArguments);
							vcProjectFileContent.AppendLine("    <NMakeCleanCommandLine>$(BuildBatchScript) {0} -Mode=Test -CleanTests</NMakeCleanCommandLine>", buildArguments);
						}
					}
					else
					{
						commandLineKind = NMakeCommandLineKind.Standard;
						vcProjectFileContent.AppendLine("    <NMakeBuildCommandLine>$(BuildBatchScript) {0}</NMakeBuildCommandLine>", buildArguments);
						if (derivedCommandLineKind != commandLineKind)
						{
							vcProjectFileContent.AppendLine("    <NMakeReBuildCommandLine>$(RebuildBatchScript) {0}</NMakeReBuildCommandLine>", buildArguments);
							vcProjectFileContent.AppendLine("    <NMakeCleanCommandLine>$(CleanBatchScript) {0}</NMakeCleanCommandLine>", buildArguments);
						}
					}
					if (targetRulesObject.bBuildConsoleAppOnly)
					{
						vcProjectFileContent.AppendLine("    <NMakeOutput>{0}</NMakeOutput>", MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(UEBuildBinary.GetAdditionalConsoleAppPath(new FileReference(nmakePath.FullName)))));
					} 
					else 
					{
						vcProjectFileContent.AppendLine("    <NMakeOutput>{0}</NMakeOutput>", MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath)));
					}
					if (ProjectFileGenerator.VisualStudioLinux)
					{
						vcProjectFileContent.AppendLine("    <BuildCommandLine>$(NMakeBuildCommandLine)</BuildCommandLine>");
						vcProjectFileContent.AppendLine("    <ReBuildCommandLine>$(NMakeReBuildCommandLine)</ReBuildCommandLine>");
						vcProjectFileContent.AppendLine("    <CleanCommandLine>$(NMakeCleanCommandLine)</CleanCommandLine>");
						if (targetRulesObject.Platform.IsInGroup(UnrealPlatformGroup.Linux))
						{
							vcProjectFileContent.AppendLine("    <LocalBuildOutputs>{0};{1};{2}</LocalBuildOutputs>",
								MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath)), MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath.ChangeExtension(".debug"))), MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath.ChangeExtension(".sym"))));
							vcProjectFileContent.AppendLine("    <PreLaunchCommand>chmod +x $(RemoteDeployDir)/{0}</PreLaunchCommand>", MSBuildEscaping.EscapeLiteralText(nmakePath.GetFileName()));
							vcProjectFileContent.AppendLine("    <RemoteDebuggerCommand>$(RemoteDeployDir)/{0}</RemoteDebuggerCommand>", MSBuildEscaping.EscapeLiteralText(nmakePath.GetFileName()));
						}
					}

					if (targetRulesObject.Type == TargetType.Game || targetRulesObject.Type == TargetType.Client || targetRulesObject.Type == TargetType.Server)
					{
						// Allow platforms to add any special properties they require
						platformProjectGenerators.GenerateGamePlatformSpecificProperties(platform, configuration, targetRulesObject.Type, vcProjectFileContent, rootOutputDirectory, targetFilePath);
					}
					else if (targetRulesObject.Type == TargetType.Editor && targetRulesObject.ProjectFile != null && targetRulesObject.LinkType == TargetLinkType.Modular && targetRulesObject.BuildEnvironment == TargetBuildEnvironment.Unique)
					{
						vcProjectFileContent.AppendLine("    <LocalDebuggerCommandArguments>{0} -Project=\"{1}\"</LocalDebuggerCommandArguments>", MSBuildEscaping.EscapeText(targetRulesObject.Name), MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(targetRulesObject.ProjectFile)));
					}

					vcProjectFileContent.AppendLine("  </PropertyGroup>");

					if (projGenerator != null)
					{
						vcProjectFileContent.Append(projGenerator.GetVisualStudioLayoutDirSection(vsSettings, conditionString, combination.ProjectTarget.TargetRules!.Type, combination.ProjectTarget.TargetFilePath, ProjectFilePath, nmakePath));
					}

					string buildArgumentsForFileCompiles = MSBuildEscaping.EscapeText(builder.GetBuildArguments(allowExtraTargets: false));
					vcProjectFileContent.AppendLine("  <ItemDefinitionGroup {0}>", conditionString);
					vcProjectFileContent.AppendLine("    <NMakeCompile>");
					vcProjectFileContent.AppendLine($"      <NMakeCompileFileCommandLine>$(BuildBatchScript) {buildArgumentsForFileCompiles} -WorkingDir=$(MSBuildProjectDirectory) -Files=$(SelectedFiles)</NMakeCompileFileCommandLine>");
					vcProjectFileContent.AppendLine("    </NMakeCompile>");
					if (targetRulesObject.bIsBuildingConsoleApplication)
					{
						// Let Visual Studio keep the console window open when debugging stops. Ignored by the build.
						vcProjectFileContent.AppendLine("    <Link>");
						vcProjectFileContent.AppendLine("      <SubSystem>Console</SubSystem>");
						vcProjectFileContent.AppendLine("    </Link>");
					}
					if (ProjectFileGenerator.VisualStudioLinux && targetRulesObject.Platform.IsInGroup(UnrealPlatformGroup.Linux))
					{
						vcProjectFileContent.AppendLine("    <PostBuildEvent>");
						vcProjectFileContent.AppendLine("      <AdditionalSourcesToCopyMapping>{0}:=$(RemoteDeployDir)/{1};{2}:=$(RemoteDeployDir)/{3};{4}:=$(RemoteDeployDir)/{5}</AdditionalSourcesToCopyMapping>",
							MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath)), MSBuildEscaping.EscapeLiteralText(nmakePath.GetFileName()),
							MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath.ChangeExtension(".debug"))), MSBuildEscaping.EscapeLiteralText(nmakePath.ChangeExtension(".debug").GetFileName()),
							MSBuildEscaping.EscapeLiteralText(NormalizeProjectPath(nmakePath.ChangeExtension(".sym"))), MSBuildEscaping.EscapeLiteralText(nmakePath.ChangeExtension(".sym").GetFileName()));
						vcProjectFileContent.AppendLine("    </PostBuildEvent>");
					}
					vcProjectFileContent.AppendLine("  </ItemDefinitionGroup>");
				}

				if (vcUserFileContent != null && vcUserFileSettings != null && combination.ProjectTarget != null)
				{
					TargetRules targetRulesObject = combination.ProjectTarget.TargetRules!;

					if (projGenerator != null)
					{
						string? foreignUProjectPath = (IsForeignProject && !String.IsNullOrEmpty(uprojectPath)) ? uprojectPath : null;
						vcUserFileContent.Append(projGenerator.GetVisualStudioUserFileStrings(vcUserFileSettings, new(combination.Platform!.Value, configuration, _projectFileFormat, combination.Architecture), conditionString, targetRulesObject, combination.ProjectTarget.TargetFilePath, ProjectFilePath, nmakePath, projectName, uprojectPath, foreignUProjectPath));
					}
				}
			}

			return commandLineKind;
		}
	}
}
