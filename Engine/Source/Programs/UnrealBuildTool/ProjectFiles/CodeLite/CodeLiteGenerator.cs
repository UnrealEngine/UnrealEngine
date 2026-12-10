// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Xml;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	enum CodeliteProjectFileFormat
	{
		CodeLite9,
		CodeLite10
	}

	class CodeLiteGenerator : ProjectFileGenerator
	{
		public string SolutionExtension = ".workspace";
		public string CodeCompletionFileName = "CodeCompletionFolders.txt";
		public string CodeCompletionPreProcessorFileName = "CodeLitePreProcessor.txt";
		readonly CodeliteProjectFileFormat _projectFileFormat = CodeliteProjectFileFormat.CodeLite10;

		public CodeLiteGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache, CommandLineArguments commandLine)
			: base(inOnlyGameProject, csharpProjCache)
		{
			if (commandLine.HasOption("-cl10"))
			{
				_projectFileFormat = CodeliteProjectFileFormat.CodeLite10;
			}
			else if (commandLine.HasOption("-cl9"))
			{
				_projectFileFormat = CodeliteProjectFileFormat.CodeLite9;
			}
		}

		//
		// Returns CodeLite's project filename extension.
		//
		public override string ProjectFileExtension => ".project";
		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			string solutionFileName = PrimaryProjectName + SolutionExtension;
			string codeCompletionFile = PrimaryProjectName + CodeCompletionFileName;
			string codeCompletionPreProcessorFile = PrimaryProjectName + CodeCompletionPreProcessorFileName;

			string fullCodeLitePrimaryFile = Path.Combine(PrimaryProjectPath.FullName, solutionFileName);
			string fullCodeLiteCodeCompletionFile = Path.Combine(PrimaryProjectPath.FullName, codeCompletionFile);
			string fullCodeLiteCodeCompletionPreProcessorFile = Path.Combine(PrimaryProjectPath.FullName, codeCompletionPreProcessorFile);

			//
			// HACK 
			// TODO This is for now a hack. According to the original submitter, Eranif (a CodeLite developer) will support code completion folders in *.workspace files.
			// We create a separate file with all the folder name in it to copy manually into the code completion
			// filed of CodeLite workspace. (Workspace Settings/Code Completion -> copy the content of the file threre.)
			List<string> includeDirectories = [];
			List<string> preProcessor = [];

			foreach (ProjectFile curProject in GeneratedProjectFiles)
			{
				CodeLiteProject? project = curProject as CodeLiteProject;
				if (project == null)
				{
					continue;
				}

				foreach (string currentPath in project.IntelliSenseIncludeSearchPaths)
				{
					// Convert relative path into absolute.
					DirectoryReference intelliSenseIncludeSearchPath = DirectoryReference.Combine(project.ProjectFilePath.Directory, currentPath);
					includeDirectories.Add(intelliSenseIncludeSearchPath.FullName);
				}
				foreach (string currentPath in project.IntelliSenseSystemIncludeSearchPaths)
				{
					// Convert relative path into absolute.
					DirectoryReference intelliSenseSystemIncludeSearchPath = DirectoryReference.Combine(project.ProjectFilePath.Directory, currentPath);
					includeDirectories.Add(intelliSenseSystemIncludeSearchPath.FullName);
				}

				foreach (string curDef in project.IntelliSensePreprocessorDefinitions)
				{
					if (!preProcessor.Contains(curDef))
					{
						preProcessor.Add(curDef);
					}
				}
			}

			//
			// Write code completions data into files.
			//
			File.WriteAllLines(fullCodeLiteCodeCompletionFile, includeDirectories);
			File.WriteAllLines(fullCodeLiteCodeCompletionPreProcessorFile, preProcessor);

			//
			// Write CodeLites Workspace
			//
			XmlWriterSettings settings = new();
			settings.Indent = true;

			XElement codeLiteWorkspace = new("CodeLite_Workspace");
			XAttribute codeLiteWorkspaceName = new("Name", PrimaryProjectName);
			XAttribute codeLiteWorkspaceSWTLW = new("SWTLW", "Yes"); // This flag will only work in CodeLite version > 8.0. See below
			codeLiteWorkspace.Add(codeLiteWorkspaceName);
			codeLiteWorkspace.Add(codeLiteWorkspaceSWTLW);

			//
			// ATTN This part will work for the next release of CodeLite. That may
			// be CodeLite version > 8.0. CodeLite 8.0 does not have this functionality.
			// TODO Macros are ignored for now.
			//
			// Write Code Completion folders into the WorkspaceParserPaths section.
			//
			XElement codeLiteWorkspaceParserPaths = new("WorkspaceParserPaths");
			foreach (string currentPath in includeDirectories)
			{
				XElement codeLiteWorkspaceParserPathInclude = new("Include");
				XAttribute codeLiteWorkspaceParserPath = new("Path", currentPath);
				codeLiteWorkspaceParserPathInclude.Add(codeLiteWorkspaceParserPath);
				codeLiteWorkspaceParserPaths.Add(codeLiteWorkspaceParserPathInclude);

			}
			codeLiteWorkspace.Add(codeLiteWorkspaceParserPaths);

			//
			// Write project file information into CodeLite's workspace file.
			//
			XElement? codeLiteWorkspaceTargetEngine = null;
			XElement? codeLiteWorkspaceTargetPrograms = null;
			XElement? codeLiteWorkspaceTargetGame = null;

			foreach (ProjectFile curProject in AllProjectFiles)
			{
				string projectExtension = curProject.ProjectFilePath.GetExtension();

				//
				// TODO For now ignore C# project files.
				//
				if (projectExtension == ".csproj")
				{
					continue;
				}

				//
				// Iterate through all targets.
				//
				foreach (ProjectTarget currentTarget in curProject.ProjectTargets.OfType<ProjectTarget>())
				{
					string[] tmp = currentTarget.ToString().Split('.');
					string projectTargetFileName = curProject.ProjectFilePath.Directory.MakeRelativeTo(PrimaryProjectPath) + "/" + tmp[0] + projectExtension;
					string projectName = tmp[0];

					XElement codeLiteWorkspaceProject = new("Project");
					XAttribute codeLiteWorkspaceProjectName = new("Name", projectName);
					XAttribute codeLiteWorkspaceProjectPath = new("Path", projectTargetFileName);
					XAttribute codeLiteWorkspaceProjectActive = new("Active", "No");
					codeLiteWorkspaceProject.Add(codeLiteWorkspaceProjectName);
					codeLiteWorkspaceProject.Add(codeLiteWorkspaceProjectPath);
					codeLiteWorkspaceProject.Add(codeLiteWorkspaceProjectActive);

					//
					// For CodeLite 10 we can use virtual folder to group projects.
					//
					if (_projectFileFormat == CodeliteProjectFileFormat.CodeLite10)
					{
						if ((currentTarget.TargetRules!.Type == TargetType.Client) ||
							(currentTarget.TargetRules.Type == TargetType.Server) ||
							(currentTarget.TargetRules.Type == TargetType.Editor) ||
							(currentTarget.TargetRules.Type == TargetType.Game))
						{
							if (projectName.Equals("UnrealClient", StringComparison.Ordinal) ||
								projectName.Equals("UnrealServer", StringComparison.Ordinal) ||
								projectName.Equals("UnrealGame", StringComparison.Ordinal) ||
								projectName.Equals("UnrealEditor", StringComparison.Ordinal))
							{
								if (codeLiteWorkspaceTargetEngine == null)
								{
									codeLiteWorkspaceTargetEngine = new XElement("VirtualDirectory");
									XAttribute codeLiteWorkspaceTargetEngineName = new("Name", "Engine");
									codeLiteWorkspaceTargetEngine.Add(codeLiteWorkspaceTargetEngineName);
								}
								codeLiteWorkspaceTargetEngine.Add(codeLiteWorkspaceProject);
							}
							else
							{
								if (codeLiteWorkspaceTargetGame == null)
								{
									codeLiteWorkspaceTargetGame = new XElement("VirtualDirectory");
									XAttribute codeLiteWorkspaceTargetGameName = new("Name", "Game");
									codeLiteWorkspaceTargetGame.Add(codeLiteWorkspaceTargetGameName);
								}
								codeLiteWorkspaceTargetGame.Add(codeLiteWorkspaceProject);
							}
						}
						else if (currentTarget.TargetRules.Type == TargetType.Program)
						{
							if (codeLiteWorkspaceTargetPrograms == null)
							{
								codeLiteWorkspaceTargetPrograms = new XElement("VirtualDirectory");
								XAttribute codeLiteWorkspaceTargetProgramsName = new("Name", "Programs");
								codeLiteWorkspaceTargetPrograms.Add(codeLiteWorkspaceTargetProgramsName);
							}
							codeLiteWorkspaceTargetPrograms.Add(codeLiteWorkspaceProject);
						}
					}
					else if (_projectFileFormat == CodeliteProjectFileFormat.CodeLite9)
					{
						codeLiteWorkspace.Add(codeLiteWorkspaceProject);
					}
				}
			}
			if (_projectFileFormat == CodeliteProjectFileFormat.CodeLite10)
			{

				if (codeLiteWorkspaceTargetEngine != null)
				{
					codeLiteWorkspace.Add(codeLiteWorkspaceTargetEngine);
				}
				if (codeLiteWorkspaceTargetPrograms != null)
				{
					codeLiteWorkspace.Add(codeLiteWorkspaceTargetPrograms);
				}
				if (codeLiteWorkspaceTargetGame != null)
				{
					codeLiteWorkspace.Add(codeLiteWorkspaceTargetGame);
				}
			}
			//
			// We need to create the configuration matrix. That will assign the project configuration to 
			// the samge workspace configuration.
			//
			List<ProjectTarget> workspaceTargets = [.. AllProjectFiles.Where(project => project.ProjectFilePath.GetExtension() != ".csproj").SelectMany(project => project.ProjectTargets.OfType<ProjectTarget>())];
			ILookup<UnrealTargetConfiguration, ProjectTargetMatrixEntry> buildMatrixEntries = ProjectTargetMatrix.Enumerate(ProjectTargetMatrixPolicy.CodeLiteWorkspace, [.. SupportedConfigurations.Distinct()], [BuildHostPlatform.Current.Platform], workspaceTargets).ToLookup(entry => entry.Configuration);

			XElement codeLiteWorkspaceBuildMatrix = new("BuildMatrix");
			foreach (UnrealTargetConfiguration curConfiguration in SupportedConfigurations.Where(ProjectTargetMatrixPolicy.CodeLiteWorkspace.IsValidConfiguration))
			{
				XElement codeLiteWorkspaceBuildMatrixConfiguration = new("WorkspaceConfiguration");
				XAttribute codeLiteWorkspaceProjectName = new("Name", curConfiguration.ToString());
				XAttribute codeLiteWorkspaceProjectSelected = new("Selected", "no");
				codeLiteWorkspaceBuildMatrixConfiguration.Add(codeLiteWorkspaceProjectName);
				codeLiteWorkspaceBuildMatrixConfiguration.Add(codeLiteWorkspaceProjectSelected);

				foreach (ProjectTargetMatrixEntry entry in buildMatrixEntries[curConfiguration])
				{
					string[] tmp = entry.Target.ToString().Split('.');
					string projectName = tmp[0];

					XElement codeLiteWorkspaceBuildMatrixConfigurationProject = new("Project");
					XAttribute codeLiteWorkspaceBuildMatrixConfigurationProjectName = new("Name", projectName);
					XAttribute codeLiteWorkspaceBuildMatrixConfigurationProjectConfigName = new("ConfigName", curConfiguration.ToString());
					codeLiteWorkspaceBuildMatrixConfigurationProject.Add(codeLiteWorkspaceBuildMatrixConfigurationProjectName);
					codeLiteWorkspaceBuildMatrixConfigurationProject.Add(codeLiteWorkspaceBuildMatrixConfigurationProjectConfigName);
					codeLiteWorkspaceBuildMatrixConfiguration.Add(codeLiteWorkspaceBuildMatrixConfigurationProject);
				}
				codeLiteWorkspaceBuildMatrix.Add(codeLiteWorkspaceBuildMatrixConfiguration);
			}

			codeLiteWorkspace.Add(codeLiteWorkspaceBuildMatrix);
			codeLiteWorkspace.Save(fullCodeLitePrimaryFile);

			return true;
		}

		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			return new CodeLiteProject(initFilePath, baseDir, OnlyGameProject);
		}

		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
			// TODO Delete all files here. Not finished yet.
			string solutionFileName = inPrimaryProjectName + SolutionExtension;
			string codeCompletionFile = inPrimaryProjectName + CodeCompletionFileName;
			string codeCompletionPreProcessorFile = inPrimaryProjectName + CodeCompletionPreProcessorFileName;

			FileReference fullCodeLitePrimaryFile = FileReference.Combine(inPrimaryProjectDirectory, solutionFileName);
			FileReference fullCodeLiteCodeCompletionFile = FileReference.Combine(inPrimaryProjectDirectory, codeCompletionFile);
			FileReference fullCodeLiteCodeCompletionPreProcessorFile = FileReference.Combine(inPrimaryProjectDirectory, codeCompletionPreProcessorFile);

			if (FileReference.Exists(fullCodeLitePrimaryFile))
			{
				FileReference.Delete(fullCodeLitePrimaryFile);
			}
			if (FileReference.Exists(fullCodeLiteCodeCompletionFile))
			{
				FileReference.Delete(fullCodeLiteCodeCompletionFile);
			}
			if (FileReference.Exists(fullCodeLiteCodeCompletionPreProcessorFile))
			{
				FileReference.Delete(fullCodeLiteCodeCompletionPreProcessorFile);
			}

			// Delete the project files folder
			if (DirectoryReference.Exists(inIntermediateProjectFilesDirectory))
			{
				try
				{
					Directory.Delete(inIntermediateProjectFilesDirectory.FullName, true);
				}
				catch (Exception ex)
				{
					logger.LogInformation("Error while trying to clean project files path {InIntermediateProjectFilesDirectory}. Ignored.", inIntermediateProjectFilesDirectory);
					logger.LogInformation("\t{Ex}", ex.Message);
				}
			}
		}
	}
}
