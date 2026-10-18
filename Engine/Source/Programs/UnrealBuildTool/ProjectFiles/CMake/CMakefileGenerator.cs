// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class CMakefileProjectFile : ProjectFile
	{
		public CMakefileProjectFile(FileReference initFilePath, DirectoryReference baseDir)
			: base(initFilePath, baseDir)
		{
		}
	}
	/// <summary>
	/// CMakefile project file generator implementation
	/// </summary>
	class CMakefileGenerator : ProjectFileGenerator
	{
		/// <summary>
		/// Creates a new instance of the <see cref="CMakefileGenerator"/> class.
		/// </summary>
		public CMakefileGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache)
			: base(inOnlyGameProject, csharpProjCache)
		{
		}

		/// <summary>
		/// Determines whether or not we should generate code completion data whenever possible.
		/// </summary>
		/// <returns><value>true</value> if we should generate code completion data; <value>false</value> otherwise.</returns>
		public override bool ShouldGenerateIntelliSenseData()
		{
			return true;
		}

		/// <summary>
		/// Is this a project build?
		/// </summary>
		/// <remarks>
		/// This determines if engine files are included in the source lists.
		/// </remarks>
		/// <returns><value>true</value> if we should treat this as a project build; <value>false</value> otherwise.</returns>
		public bool IsProjectBuild => !String.IsNullOrEmpty(GameProjectName);

		/// <summary>
		/// The file extension for this project file.
		/// </summary>
		public override string ProjectFileExtension => ".txt";

		public string ProjectFileName => "CMakeLists" + ProjectFileExtension;

		/// <summary>
		/// The CMake helper file extension
		/// </summary>
		public static string CMakeExtension => ".cmake";

		/// <summary>
		/// The CMake file used to store the list of includes for the project.
		/// </summary>
		public static string CMakeIncludesFileName => "cmake-includes" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the configuration files (INI) for the engine.
		/// </summary>
		public static string CMakeEngineConfigsFileName => "cmake-config-engine" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the configuration files (INI) for the project.
		/// </summary>
		public static string CMakeProjectConfigsFileName => "cmake-config-project" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the additional build configuration files (CSharp) for the engine.
		/// </summary>
		public static string CMakeEngineCSFileName => "cmake-csharp-engine" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the additional configuration files (CSharp) for the project.
		/// </summary>
		public static string CMakeProjectCSFileName => "cmake-csharp-project" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the additional shader files (usf/ush) for the engine.
		/// </summary>
		public static string CMakeEngineShadersFileName => "cmake-shaders-engine" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the additional shader files (usf/ush) for the project.
		/// </summary>
		public static string CMakeProjectShadersFileName => "cmake-shaders-project" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the list of engine headers.
		/// </summary>
		public static string CMakeEngineHeadersFileName => "cmake-headers-ue" + CMakeExtension;
		/// <summary>
		/// The CMake file used to store the list of engine headers.
		/// </summary>
		public static string CMakeProjectHeadersFileName => "cmake-headers-project" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the list of sources for the engine.
		/// </summary>
		public static string CMakeEngineSourcesFileName => "cmake-sources-engine" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the list of sources for the project.
		/// </summary>
		public static string CMakeProjectSourcesFileName => "cmake-sources-project" + CMakeExtension;

		/// <summary>
		/// The CMake file used to store the list of definitions for the project.
		/// </summary>
		public static string CMakeDefinitionsFileName => "cmake-definitions" + CMakeExtension;

		/// <summary>
		/// Writes the primary project file (e.g. Visual Studio Solution file)
		/// </summary>
		/// <param name="UBTProject">The UnrealBuildTool project</param>
		/// <param name="PlatformProjectGenerators">The registered platform project generators</param>
		/// <returns>True if successful</returns>
		/// <param name="Logger"></param>
		protected override bool WritePrimaryProjectFile(ProjectFile? UBTProject, PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			return true;
		}

		private void AppendCleanedPathToList(StringBuilder engineFiles, StringBuilder projectFiles, string sourceFileRelativeToRoot, string fullName, string gameProjectPath, string unrealRootPath, string gameRootPath)
		{
			if (!sourceFileRelativeToRoot.StartsWith("..", StringComparison.Ordinal) && !Path.IsPathRooted(sourceFileRelativeToRoot))
			{
				engineFiles.Append("\t\"" + unrealRootPath + "/Engine/" + Utils.CleanDirectorySeparators(sourceFileRelativeToRoot, '/') + "\"\n");
			}
			else
			{
				if (String.IsNullOrEmpty(GameProjectName))
				{
					engineFiles.Append("\t\"" + Utils.CleanDirectorySeparators(sourceFileRelativeToRoot, '/').Substring(3) + "\"\n");
				}
				else
				{
					string relativeGameSourcePath = Utils.MakePathRelativeTo(fullName, gameProjectPath);
					projectFiles.Append("\t\"" + gameRootPath + "/" + Utils.CleanDirectorySeparators(relativeGameSourcePath, '/') + "\"\n");
				}
			}
		}

		private bool WriteCMakeLists(ILogger logger)
		{
			string buildCommand;
			const string CMakeSectionEnd = " )\n\n";
			StringBuilder cmakefileContent = new();

			// Create Engine/Project specific lists
			StringBuilder cmakeEngineSourceFilesList = new("set(ENGINE_SOURCE_FILES \n");
			StringBuilder cmakeProjectSourceFilesList = new("set(PROJECT_SOURCE_FILES \n");
			StringBuilder cmakeEngineHeaderFilesList = new("set(ENGINE_HEADER_FILES \n");
			StringBuilder cmakeProjectHeaderFilesList = new("set(PROJECT_HEADER_FILES \n");
			StringBuilder cmakeEngineCSFilesList = new("set(ENGINE_CSHARP_FILES \n");
			StringBuilder cmakeProjectCSFilesList = new("set(PROJECT_CSHARP_FILES \n");
			StringBuilder cmakeEngineConfigFilesList = new("set(ENGINE_CONFIG_FILES \n");
			StringBuilder cmakeProjectConfigFilesList = new("set(PROJECT_CONFIG_FILES \n");
			StringBuilder cmakeEngineShaderFilesList = new("set(ENGINE_SHADER_FILES \n");
			StringBuilder cmakeProjectShaderFilesList = new("set(PROJECT_SHADER_FILES \n");

			StringBuilder includeDirectoriesList = new("include_directories( \n");
			StringBuilder preprocessorDefinitionsList = new("add_definitions( \n");

			string unrealRootPath = Utils.CleanDirectorySeparators(Unreal.RootDirectory.FullName, '/');
			string cmakeGameRootPath = "";
			string gameProjectPath = "";
			string cmakeGameProjectFile = "";

			string hostArchitecture;
			string setCompiler = "";
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				hostArchitecture = "Win64";
				buildCommand = "call \"" + unrealRootPath + "/Engine/Build/BatchFiles/Build.bat\"";
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				hostArchitecture = "Mac";
				buildCommand = "cd \"" + unrealRootPath + "\" && bash \"" + unrealRootPath + "/Engine/Build/BatchFiles/" + hostArchitecture + "/Build.sh\"";
				bIncludeIOSTargets = true;
				bIncludeTVOSTargets = true;
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
			{
				hostArchitecture = "Linux";
				buildCommand = "cd \"" + unrealRootPath + "\" && bash \"" + unrealRootPath + "/Engine/Build/BatchFiles/" + hostArchitecture + "/Build.sh\"";

				string? compilerPath = LinuxCommon.WhichClang(logger);
				setCompiler = "set(CMAKE_CXX_COMPILER " + compilerPath + ")\n\n";
			}
			else
			{
				throw new BuildException("ERROR: CMakefileGenerator does not support this platform");
			}

			if (IsProjectBuild)
			{
				gameProjectPath = OnlyGameProject!.Directory.FullName;
				cmakeGameRootPath = Utils.CleanDirectorySeparators(OnlyGameProject.Directory.FullName, '/');
				cmakeGameProjectFile = Utils.CleanDirectorySeparators(OnlyGameProject.FullName, '/');
			}

			// Additional CMake file definitions
			string engineHeadersFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeEngineHeadersFileName).ToNormalizedPath();
			string projectHeadersFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeProjectHeadersFileName).ToNormalizedPath();
			string engineSourcesFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeEngineSourcesFileName).ToNormalizedPath();
			string projectSourcesFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeProjectSourcesFileName).ToNormalizedPath();
			//string ProjectFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeProjectSourcesFileName).ToNormalizedPath();
			string includeFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeIncludesFileName).ToNormalizedPath();
			string engineConfigsFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeEngineConfigsFileName).ToNormalizedPath();
			string projectConfigsFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeProjectConfigsFileName).ToNormalizedPath();
			string engineCSFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeEngineCSFileName).ToNormalizedPath();
			string projectCSFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeProjectCSFileName).ToNormalizedPath();
			string engineShadersFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeEngineShadersFileName).ToNormalizedPath();
			string projectShadersFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeProjectShadersFileName).ToNormalizedPath();
			string definitionsFilePath = FileReference.Combine(IntermediateProjectFilesPath, CMakeDefinitionsFileName).ToNormalizedPath();

			cmakefileContent.Append(
				"# Makefile generated by CMakefileGenerator.cs (v1.2)\n" +
				"# *DO NOT EDIT*\n\n" +
				"cmake_minimum_required (VERSION 2.6)\n" +
				"project (Unreal)\n\n" +
				"# CMake Flags\n" +
				"set(CMAKE_CXX_STANDARD 14)\n" + // Need to keep this updated
				"set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS 1 CACHE BOOL \"\" FORCE)\n" +
				"set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_INCLUDES 1 CACHE BOOL \"\" FORCE)\n\n" +
				setCompiler +
				"# Standard Includes\n" +
				"include(\"" + includeFilePath + "\")\n" +
				"include(\"" + definitionsFilePath + "\")\n" +
				"include(\"" + engineHeadersFilePath + "\")\n" +
				"include(\"" + projectHeadersFilePath + "\")\n" +
				"include(\"" + engineSourcesFilePath + "\")\n" +
				"include(\"" + projectSourcesFilePath + "\")\n" +
				"include(\"" + engineCSFilePath + "\")\n" +
				"include(\"" + projectCSFilePath + "\")\n\n"
			);

			List<string> includeDirectories = [];
			List<string> preprocessorDefinitions = [];

			foreach (ProjectFile curProject in GeneratedProjectFiles)
			{
				foreach (string includeSearchPath in curProject.IntelliSenseIncludeSearchPaths)
				{
					string includeDirectory = GetIncludeDirectory(includeSearchPath, Path.GetDirectoryName(curProject.ProjectFilePath.FullName)!);
					if (includeDirectory != null && !includeDirectories.Contains(includeDirectory))
					{
						if (includeDirectory.Contains(Unreal.RootDirectory.FullName, StringComparison.Ordinal))
						{
							includeDirectories.Add(includeDirectory.Replace(Unreal.RootDirectory.FullName, unrealRootPath, StringComparison.Ordinal));
						}
						else
						{
							// If the path isn't rooted, then it is relative to the game root
							if (!Path.IsPathRooted(includeDirectory))
							{
								includeDirectories.Add(cmakeGameRootPath + "/" + includeDirectory);
							}
							else
							{
								// This is a rooted path like /usr/local/sometool/include
								includeDirectories.Add(includeDirectory);
							}
						}
					}
				}

				foreach (string preProcessorDefinition in curProject.IntelliSensePreprocessorDefinitions)
				{
					string definition = preProcessorDefinition.Replace("TEXT(\"", "", StringComparison.Ordinal).Replace("\")", "", StringComparison.Ordinal).Replace("()=", "=", StringComparison.Ordinal);
					string alternateDefinition = definition.Contains("=0", StringComparison.Ordinal) ? definition.Replace("=0", "=1", StringComparison.Ordinal) : definition.Replace("=1", "=0", StringComparison.Ordinal);

					if (definition.Equals("WITH_EDITORONLY_DATA=0", StringComparison.Ordinal))
					{
						definition = alternateDefinition;
					}

					if (!preprocessorDefinitions.Contains(definition) &&
						!preprocessorDefinitions.Contains(alternateDefinition) &&
						!definition.StartsWith("UE_ENGINE_DIRECTORY", StringComparison.Ordinal) &&
						!definition.StartsWith("ORIGINAL_FILE_NAME", StringComparison.Ordinal))
					{
						preprocessorDefinitions.Add(definition);
					}
				}
			}

			// Create SourceFiles, HeaderFiles, and ConfigFiles sections.
			List<FileReference> allModuleFiles = DiscoverModules(FindGameProjects(logger), null);
			foreach (FileReference curModuleFile in allModuleFiles)
			{
				List<FileReference> foundFiles = SourceFileSearch.FindModuleSourceFiles(curModuleFile);
				foreach (FileReference curSourceFile in foundFiles)
				{
					string sourceFileRelativeToRoot = curSourceFile.MakeRelativeTo(Unreal.EngineDirectory);

					// Exclude files/folders on a per-platform basis.
					if (!IsPathExcludedOnPlatform(sourceFileRelativeToRoot))
					{
						if (sourceFileRelativeToRoot.EndsWith(".cpp", StringComparison.Ordinal))
						{
							AppendCleanedPathToList(cmakeEngineSourceFilesList, cmakeProjectSourceFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
						}
						else if (sourceFileRelativeToRoot.EndsWith(".h", StringComparison.Ordinal))
						{
							AppendCleanedPathToList(cmakeEngineHeaderFilesList, cmakeProjectHeaderFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
						}
						else if (sourceFileRelativeToRoot.EndsWith(".cs", StringComparison.Ordinal))
						{
							AppendCleanedPathToList(cmakeEngineCSFilesList, cmakeProjectCSFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
						}
						else if (sourceFileRelativeToRoot.EndsWith(".usf", StringComparison.Ordinal) || sourceFileRelativeToRoot.EndsWith(".ush", StringComparison.Ordinal))
						{
							AppendCleanedPathToList(cmakeEngineShaderFilesList, cmakeProjectShaderFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
						}
						else if (sourceFileRelativeToRoot.EndsWith(".ini", StringComparison.Ordinal))
						{
							AppendCleanedPathToList(cmakeEngineConfigFilesList, cmakeProjectConfigFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
						}
					}
				}
			}

			foreach (string includeDirectory in includeDirectories)
			{
				includeDirectoriesList.Append("\t\"" + Utils.CleanDirectorySeparators(includeDirectory, '/') + "\"\n");
			}

			foreach (string preprocessorDefinition in preprocessorDefinitions)
			{
				int eqPos = preprocessorDefinition.IndexOf('=', StringComparison.Ordinal);
				if (eqPos >= 0)
				{
					string key = preprocessorDefinition.Substring(0, eqPos);
					string value = preprocessorDefinition.Substring(eqPos).Replace("\"", "\\\"", StringComparison.Ordinal);
					preprocessorDefinitionsList.Append("\t\"-D" + key + value + "\"\n");
				}
				else
				{
					preprocessorDefinitionsList.Append("\t\"-D" + preprocessorDefinition + "\"\n");
				}
			}

			// Add Engine/Shaders files (game are added via modules)
			List<FileReference> engineShaderFiles = SourceFileSearch.FindFiles(DirectoryReference.Combine(Unreal.EngineDirectory, "Shaders"));
			foreach (FileReference curSourceFile in engineShaderFiles)
			{
				string sourceFileRelativeToRoot = curSourceFile.MakeRelativeTo(Unreal.EngineDirectory);
				if (sourceFileRelativeToRoot.EndsWith(".usf", StringComparison.Ordinal) || sourceFileRelativeToRoot.EndsWith(".ush", StringComparison.Ordinal))
				{
					AppendCleanedPathToList(cmakeEngineShaderFilesList, cmakeProjectShaderFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
				}
			}

			// Add Engine/Config ini files (game are added via modules)
			List<FileReference> engineConfigFiles = SourceFileSearch.FindFiles(DirectoryReference.Combine(Unreal.EngineDirectory, "Config"));
			foreach (FileReference curSourceFile in engineConfigFiles)
			{
				string sourceFileRelativeToRoot = curSourceFile.MakeRelativeTo(Unreal.EngineDirectory);
				if (sourceFileRelativeToRoot.EndsWith(".ini", StringComparison.Ordinal))
				{
					AppendCleanedPathToList(cmakeEngineConfigFilesList, cmakeProjectConfigFilesList, sourceFileRelativeToRoot, curSourceFile.FullName, gameProjectPath, unrealRootPath, cmakeGameRootPath);
				}
			}

			// Add section end to section strings;
			cmakeEngineSourceFilesList.Append(CMakeSectionEnd);
			cmakeEngineHeaderFilesList.Append(CMakeSectionEnd);
			cmakeEngineCSFilesList.Append(CMakeSectionEnd);
			cmakeEngineConfigFilesList.Append(CMakeSectionEnd);
			cmakeEngineShaderFilesList.Append(CMakeSectionEnd);

			cmakeProjectSourceFilesList.Append(CMakeSectionEnd);
			cmakeProjectHeaderFilesList.Append(CMakeSectionEnd);
			cmakeProjectCSFilesList.Append(CMakeSectionEnd);
			cmakeProjectConfigFilesList.Append(CMakeSectionEnd);
			cmakeProjectShaderFilesList.Append(CMakeSectionEnd);

			includeDirectoriesList.Append(CMakeSectionEnd);
			preprocessorDefinitionsList.Append(CMakeSectionEnd);

			if (bIncludeShaderSource)
			{
				cmakefileContent.Append("# Optional Shader Include\n");
				if (!IsProjectBuild || bIncludeEngineSource)
				{
					cmakefileContent.Append("include(\"" + engineShadersFilePath + "\")\n");
					cmakefileContent.Append("set_source_files_properties(${ENGINE_SHADER_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)\n");
				}
				cmakefileContent.Append("include(\"" + projectShadersFilePath + "\")\n");
				cmakefileContent.Append("set_source_files_properties(${PROJECT_SHADER_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)\n");
				cmakefileContent.Append("source_group(\"Shader Files\" REGULAR_EXPRESSION .*.usf)\n\n");
			}

			if (bIncludeConfigFiles)
			{
				cmakefileContent.Append("# Optional Config Include\n");
				if (!IsProjectBuild || bIncludeEngineSource)
				{
					cmakefileContent.Append("include(\"" + engineConfigsFilePath + "\")\n");
					cmakefileContent.Append("set_source_files_properties(${ENGINE_CONFIG_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)\n");
				}
				cmakefileContent.Append("include(\"" + projectConfigsFilePath + "\")\n");
				cmakefileContent.Append("set_source_files_properties(${PROJECT_CONFIG_FILES} PROPERTIES HEADER_FILE_ONLY TRUE)\n");
				cmakefileContent.Append("source_group(\"Config Files\" REGULAR_EXPRESSION .*.ini)\n\n");
			}

			string cmakeProjectCmdArg = "";
			string ubtArguements = "";

			if (bGeneratingGameProjectFiles)
			{
				ubtArguements += " -game";
			}
			// Should the builder output progress ticks
			if (ProgressWriter.s_bWriteMarkup)
			{
				ubtArguements += " -progress";
			}

			foreach (ProjectFile project in GeneratedProjectFiles)
			{
				foreach (ProjectTarget targetFile in project.ProjectTargets.OfType<ProjectTarget>())
				{
					if (targetFile.TargetFilePath == null)
					{
						continue;
					}

					string targetName = targetFile.TargetFilePath.GetFileNameWithoutAnyExtensions();       // Remove both ".cs" and ".

					foreach (UnrealTargetConfiguration curConfiguration in (UnrealTargetConfiguration[])Enum.GetValues(typeof(UnrealTargetConfiguration)))
					{
						if (curConfiguration != UnrealTargetConfiguration.Unknown && curConfiguration != UnrealTargetConfiguration.Development)
						{
							if (InstalledPlatformInfo.IsValidConfiguration(curConfiguration, EProjectType.Code) && !IsTargetExcluded(targetName, BuildHostPlatform.Current.Platform, curConfiguration))
							{
								if (targetName == GameProjectName || targetName == (GameProjectName + "Editor"))
								{
									cmakeProjectCmdArg = "\"-project=" + cmakeGameProjectFile + "\"";
								}

								string confName = Enum.GetName(typeof(UnrealTargetConfiguration), curConfiguration)!;
								cmakefileContent.Append(String.Format("add_custom_target({0}-{3}-{1} {5} {0} {3} {1} {2}{4} -buildscw VERBATIM)\n", targetName, confName, cmakeProjectCmdArg, hostArchitecture, ubtArguements, buildCommand));

								// Add iOS and TVOS targets if valid
								if (bIncludeIOSTargets && !IsTargetExcluded(targetName, UnrealTargetPlatform.IOS, curConfiguration))
								{
									cmakefileContent.Append(String.Format("add_custom_target({0}-{3}-{1} {5} {0} {3} {1} {2}{4} VERBATIM)\n", targetName, confName, cmakeProjectCmdArg, UnrealTargetPlatform.IOS, ubtArguements, buildCommand));
								}
								if (bIncludeTVOSTargets && !IsTargetExcluded(targetName, UnrealTargetPlatform.TVOS, curConfiguration))
								{
									cmakefileContent.Append(String.Format("add_custom_target({0}-{3}-{1} {5} {0} {3} {1} {2}{4} VERBATIM)\n", targetName, confName, cmakeProjectCmdArg, UnrealTargetPlatform.TVOS, ubtArguements, buildCommand));
								}
							}
						}
					}
					if (!IsTargetExcluded(targetName, BuildHostPlatform.Current.Platform, UnrealTargetConfiguration.Development))
					{
						if (targetName == GameProjectName || targetName == (GameProjectName + "Editor"))
						{
							cmakeProjectCmdArg = "\"-project=" + cmakeGameProjectFile + "\"";
						}

						cmakefileContent.Append(String.Format("add_custom_target({0} {4} {0} {2} Development {1}{3} -buildscw VERBATIM)\n\n", targetName, cmakeProjectCmdArg, hostArchitecture, ubtArguements, buildCommand));

						// Add iOS and TVOS targets if valid
						if (bIncludeIOSTargets && !IsTargetExcluded(targetName, UnrealTargetPlatform.IOS, UnrealTargetConfiguration.Development))
						{
							cmakefileContent.Append(String.Format("add_custom_target({0}-{3} {5} {0} {3} {1} {2}{4} VERBATIM)\n", targetName, UnrealTargetConfiguration.Development, cmakeProjectCmdArg, UnrealTargetPlatform.IOS, ubtArguements, buildCommand));
						}
						if (bIncludeTVOSTargets && !IsTargetExcluded(targetName, UnrealTargetPlatform.TVOS, UnrealTargetConfiguration.Development))
						{
							cmakefileContent.Append(String.Format("add_custom_target({0}-{3} {5} {0} {3} {1} {2}{4} VERBATIM)\n", targetName, UnrealTargetConfiguration.Development, cmakeProjectCmdArg, UnrealTargetPlatform.TVOS, ubtArguements, buildCommand));
						}
					}
				}
			}

			// Create Build Template
			if (IsProjectBuild && !bIncludeEngineSource)
			{
				cmakefileContent.AppendLine("add_executable(FakeTarget ${PROJECT_HEADER_FILES} ${PROJECT_SOURCE_FILES} ${PROJECT_CSHARP_FILES} ${PROJECT_SHADER_FILES} ${PROJECT_CONFIG_FILES})");
			}
			else
			{
				cmakefileContent.AppendLine("add_executable(FakeTarget ${ENGINE_HEADER_FILES} ${ENGINE_SOURCE_FILES} ${ENGINE_CSHARP_FILES} ${ENGINE_SHADER_FILES} ${ENGINE_CONFIG_FILES} ${PROJECT_HEADER_FILES} ${PROJECT_SOURCE_FILES} ${PROJECT_CSHARP_FILES} ${PROJECT_SHADER_FILES} ${PROJECT_CONFIG_FILES})");
			}

			string fullFileName = Path.Combine(PrimaryProjectPath.FullName, ProjectFileName);

			// Write out CMake files
			bool bWriteMakeList = WriteFileIfChanged(fullFileName, cmakefileContent.ToString(), logger);
			bool bWriteEngineHeaders = WriteFileIfChanged(engineHeadersFilePath, cmakeEngineHeaderFilesList.ToString(), logger);
			bool bWriteProjectHeaders = WriteFileIfChanged(projectHeadersFilePath, cmakeProjectHeaderFilesList.ToString(), logger);
			bool bWriteEngineSources = WriteFileIfChanged(engineSourcesFilePath, cmakeEngineSourceFilesList.ToString(), logger);
			bool bWriteProjectSources = WriteFileIfChanged(projectSourcesFilePath, cmakeProjectSourceFilesList.ToString(), logger);
			bool bWriteIncludes = WriteFileIfChanged(includeFilePath, includeDirectoriesList.ToString(), logger);
			bool bWriteDefinitions = WriteFileIfChanged(definitionsFilePath, preprocessorDefinitionsList.ToString(), logger);
			bool bWriteEngineConfigs = WriteFileIfChanged(engineConfigsFilePath, cmakeEngineConfigFilesList.ToString(), logger);
			bool bWriteProjectConfigs = WriteFileIfChanged(projectConfigsFilePath, cmakeProjectConfigFilesList.ToString(), logger);
			bool bWriteEngineShaders = WriteFileIfChanged(engineShadersFilePath, cmakeEngineShaderFilesList.ToString(), logger);
			bool bWriteProjectShaders = WriteFileIfChanged(projectShadersFilePath, cmakeProjectShaderFilesList.ToString(), logger);
			bool bWriteEngineCS = WriteFileIfChanged(engineCSFilePath, cmakeEngineCSFilesList.ToString(), logger);
			bool bWriteProjectCS = WriteFileIfChanged(projectCSFilePath, cmakeProjectCSFilesList.ToString(), logger);

			// Return success flag if all files were written out successfully
			return bWriteMakeList &&
					bWriteEngineHeaders && bWriteProjectHeaders &&
					bWriteEngineSources && bWriteProjectSources &&
					bWriteEngineConfigs && bWriteProjectConfigs &&
					bWriteEngineCS && bWriteProjectCS &&
					bWriteEngineShaders && bWriteProjectShaders &&
					bWriteIncludes && bWriteDefinitions;
		}

		private static bool IsPathExcludedOnPlatform(string sourceFileRelativeToRoot)
		{
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
			{
				return IsPathExcludedOnLinux(sourceFileRelativeToRoot);
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				return IsPathExcludedOnMac(sourceFileRelativeToRoot);
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				return IsPathExcludedOnWindows(sourceFileRelativeToRoot);
			}
			else
			{
				return false;
			}
		}

		private static bool IsPathExcludedOnLinux(string sourceFileRelativeToRoot)
		{
			// minimal filtering as it is helpful to be able to look up symbols from other platforms
			return sourceFileRelativeToRoot.Contains("Source/ThirdParty/", StringComparison.Ordinal);
		}

		private static bool IsPathExcludedOnMac(string sourceFileRelativeToRoot)
		{
			return sourceFileRelativeToRoot.Contains("Source/ThirdParty/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/Windows/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/Linux/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/VisualStudioSourceCodeAccess/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/WmfMedia/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/WindowsDeviceProfileSelector/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/WindowsMoviePlayer/", StringComparison.Ordinal) ||
				sourceFileRelativeToRoot.Contains("/WinRT/", StringComparison.Ordinal);
		}

		private static bool IsPathExcludedOnWindows(string sourceFileRelativeToRoot)
		{
			// minimal filtering as it is helpful to be able to look up symbols from other platforms
			return sourceFileRelativeToRoot.Contains("Source\\ThirdParty\\", StringComparison.Ordinal);
		}

		private bool IsTargetExcluded(string targetName, UnrealTargetPlatform targetPlatform, UnrealTargetConfiguration targetConfig)
		{
			if (targetPlatform == UnrealTargetPlatform.IOS || targetPlatform == UnrealTargetPlatform.TVOS)
			{
				if (
					(
						targetName.StartsWith("UnrealGame", StringComparison.Ordinal) ||
						(IsProjectBuild && targetName.StartsWith(GameProjectName!, StringComparison.Ordinal)) || targetName.StartsWith("QAGame", StringComparison.Ordinal)
					) && !targetName.StartsWith("QAGameEditor", StringComparison.Ordinal))
				{
					return false;
				}
				return true;
			}
			// Only do this level of filtering if we are trying to speed things up tremendously
			if (bCmakeMinimalTargets)
			{
				// Editor or game builds get all target configs
				// The game project editor or game get all configs
				if ((targetName.StartsWith("UnrealEditor", StringComparison.Ordinal) && !targetName.StartsWith("UnrealEditorServices", StringComparison.Ordinal)) ||
					targetName.StartsWith("UnrealGame", StringComparison.Ordinal) ||
					(IsProjectBuild && targetName.StartsWith(GameProjectName!, StringComparison.Ordinal)))
				{
					return false;
				}
				// SCW & CRC are minimally included as just development builds
				else if (targetConfig == UnrealTargetConfiguration.Development &&
					(targetName.StartsWith("ShaderCompileWorker", StringComparison.Ordinal) || targetName.StartsWith("CrashReportClient", StringComparison.Ordinal)))
				{
					return false;
				}
				else if ((targetName.StartsWith("QAGameEditor", StringComparison.Ordinal) && !targetName.StartsWith("QAGameEditorServices", StringComparison.Ordinal)) || targetName.StartsWith("QAGame", StringComparison.Ordinal))
				{
					return false;
				}
				return true;
			}
			return false;
		}

		/// Adds the include directory to the list, after converting it to relative to Unreal root
		private static string GetIncludeDirectory(string includeDir, string projectDir)
		{
			string fullProjectPath = Path.GetFullPath(PrimaryProjectPath.FullName);
			string fullPath;
			// Check for paths outside of both the engine and the project
			if (Path.IsPathRooted(includeDir) &&
				!includeDir.StartsWith(fullProjectPath, StringComparison.Ordinal) &&
				!includeDir.StartsWith(Unreal.RootDirectory.FullName, StringComparison.Ordinal))
			{
				// Full path to a folder outside of project
				fullPath = includeDir;
			}
			else
			{
				fullPath = Path.GetFullPath(Path.Combine(projectDir, includeDir));
				if (!fullPath.StartsWith(Unreal.RootDirectory.FullName, StringComparison.Ordinal))
				{
					fullPath = Utils.MakePathRelativeTo(fullPath, fullProjectPath);
				}
				fullPath = fullPath.TrimEnd('/');
			}
			return fullPath;
		}

		#region ProjectFileGenerator implementation

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			return WriteCMakeLists(Logger);
		}

		/// <summary>
		/// This will filter out numerous targets to speed up cmake processing
		/// </summary>
		protected bool bCmakeMinimalTargets = false;

		/// <summary>
		/// Whether to include iOS targets or not
		/// </summary>
		protected bool bIncludeIOSTargets = false;

		/// <summary>
		/// Whether to include TVOS targets or not
		/// </summary>
		protected bool bIncludeTVOSTargets = false;

		protected override void ConfigureProjectFileGeneration(string[] Arguments, ref bool IncludeAllPlatforms, ILogger Logger)
		{
			base.ConfigureProjectFileGeneration(Arguments, ref IncludeAllPlatforms, Logger);
			// Check for minimal build targets to speed up cmake processing
			foreach (string curArgument in Arguments)
			{
				switch (curArgument.ToUpperInvariant())
				{
					case "-CMAKEMINIMALTARGETS":
						// To speed things up
						bIncludeDocumentation = false;
						bIncludeShaderSource = true;
						bIncludeTemplateFiles = false;
						bIncludeConfigFiles = true;
						// We want to filter out sets of targets to speed up builds via cmake
						bCmakeMinimalTargets = true;
						break;
				}
			}
		}

		/// <summary>
		/// Allocates a generator-specific project file object
		/// </summary>
		/// <param name="InitFilePath">Path to the project file</param>
		/// <param name="BaseDir">The base directory for files within this project</param>
		/// <returns>The newly allocated project file object</returns>
		protected override ProjectFile AllocateProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
		{
			return new CMakefileProjectFile(InitFilePath, BaseDir);
		}

		public override void CleanProjectFiles(DirectoryReference InPrimaryProjectDirectory, string InPrimaryProjectName, DirectoryReference InIntermediateProjectFilesDirectory, ILogger Logger)
		{
			// Remove Project File
			FileReference primaryProjectFile = FileReference.Combine(InPrimaryProjectDirectory, ProjectFileName);
			if (FileReference.Exists(primaryProjectFile))
			{
				FileReference.Delete(primaryProjectFile);
			}

			// Remove Headers Files
			FileReference engineHeadersFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeEngineHeadersFileName);
			if (FileReference.Exists(engineHeadersFile))
			{
				FileReference.Delete(engineHeadersFile);
			}
			FileReference projectHeadersFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeProjectHeadersFileName);
			if (FileReference.Exists(projectHeadersFile))
			{
				FileReference.Delete(projectHeadersFile);
			}

			// Remove Sources Files
			FileReference engineSourcesFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeEngineSourcesFileName);
			if (FileReference.Exists(engineSourcesFile))
			{
				FileReference.Delete(engineSourcesFile);
			}
			FileReference projectSourcesFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeProjectSourcesFileName);
			if (FileReference.Exists(projectSourcesFile))
			{
				FileReference.Delete(projectSourcesFile);
			}

			// Remove Includes File
			FileReference includeFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeIncludesFileName);
			if (FileReference.Exists(includeFile))
			{
				FileReference.Delete(includeFile);
			}

			// Remove CSharp Files
			FileReference engineCSFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeEngineCSFileName);
			if (FileReference.Exists(engineCSFile))
			{
				FileReference.Delete(engineCSFile);
			}
			FileReference projectCSFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeProjectCSFileName);
			if (FileReference.Exists(projectCSFile))
			{
				FileReference.Delete(projectCSFile);
			}

			// Remove Config Files
			FileReference engineConfigFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeEngineConfigsFileName);
			if (FileReference.Exists(engineConfigFile))
			{
				FileReference.Delete(engineConfigFile);
			}
			FileReference projectConfigsFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeProjectConfigsFileName);
			if (FileReference.Exists(projectConfigsFile))
			{
				FileReference.Delete(projectConfigsFile);
			}

			// Remove Config Files
			FileReference engineShadersFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeEngineShadersFileName);
			if (FileReference.Exists(engineShadersFile))
			{
				FileReference.Delete(engineShadersFile);
			}
			FileReference projectShadersFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeProjectShadersFileName);
			if (FileReference.Exists(projectShadersFile))
			{
				FileReference.Delete(projectShadersFile);
			}

			// Remove Definitions File
			FileReference definitionsFile = FileReference.Combine(InIntermediateProjectFilesDirectory, CMakeDefinitionsFileName);
			if (FileReference.Exists(definitionsFile))
			{
				FileReference.Delete(definitionsFile);
			}
		}

		#endregion ProjectFileGenerator implementation
	}
}
