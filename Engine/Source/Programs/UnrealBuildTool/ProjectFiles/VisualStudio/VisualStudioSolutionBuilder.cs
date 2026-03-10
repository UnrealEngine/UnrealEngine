// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using Microsoft.Extensions.Logging;
using static UnrealBuildTool.VCProjectFileGenerator;

namespace UnrealBuildTool.ProjectFiles.VisualStudio;

internal sealed class VisualStudioSolutionBuilder
{
	public VisualStudioSolutionBuilder(PrimaryProjectFolder rootFolder, List<ProjectFile> allProjectFiles, ILogger logger)
	{
		_rootFolder = rootFolder;
		_logger = logger;
		_allProjectFiles = [.. allProjectFiles.OfType<MSBuildProjectFile>()];
		_projectFolderGuids = GenerateProjectFolderGuids();
	}

	// This the GUID that Visual Studio uses to identify a solution folder
	public const string SolutionFolderGuid = "{2150E333-8FDC-42A3-9474-1A3956D46DE8}";

	public static string FormatGuid(Guid guid) => guid.ToString("B").ToUpperInvariant();

	public void WritePreamble(VCProjectFileFormat format)
	{
		// Solution file header. Note that a leading newline is required for file type detection to work correctly in the shell.

		_sb.AppendLine("Microsoft Visual Studio Solution File, Format Version 12.00");

		switch (format)
		{
			case VCProjectFileFormat.VisualStudio2022:
				_sb.AppendLine("# Visual Studio Version 17");
				_sb.AppendLine("VisualStudioVersion = 17.0.31314.256");
				break;
			case VCProjectFileFormat.VisualStudio2026:
				_sb.AppendLine("# Visual Studio Version 18");
				_sb.AppendLine("VisualStudioVersion = 18.0.11205.157");
				break;
			default:
				throw new BuildException("Unexpected ProjectFileFormat '{0}'", format);
		}

		_sb.AppendLine("MinimumVisualStudioVersion = 10.0.40219.1");
	}

	public void WriteProjectStart(string typeGuid, string name, string path, Guid guid)
	{
		string guidString = FormatGuid(guid);
		_sb.AppendLine($"Project(\"{typeGuid}\") = \"{name}\", \"{path}\", \"{guidString}\"");
	}

	public void WriteProjectEnd()
	{
		_sb.AppendLine("EndProject");
	}

	public void WriteProjectFolders()
	{
		IEnumerable<PrimaryProjectFolder> allSolutionFolders = _projectFolderGuids.Keys.OrderBy(folder => folder.FolderName).ThenBy(folder => _projectFolderGuids[folder]);
		foreach (PrimaryProjectFolder folder in allSolutionFolders)
		{
			Guid guid = _projectFolderGuids[folder];

			WriteProjectStart(SolutionFolderGuid, folder.FolderName, folder.FolderName, guid);
			WriteProjectSolutionItems(folder);
			WriteProjectEnd();
		}
	}

	public void WriteProjects()
	{
		// Project files
		foreach (MSBuildProjectFile project in _allProjectFiles)
		{
			// Visual Studio uses different GUID types depending on the project type
			string typeGuid = project.ProjectTypeGUID;

			// NOTE: The project name in the solution doesn't actually *have* to match the project file name on disk. However,
			// we prefer it when it does match so we use the actual file name here.
			string name = project.ProjectFilePath.GetFileNameWithoutExtension();
			string relativePath = project.ProjectFilePath.MakeRelativeTo(ProjectFileGenerator.PrimaryProjectPath);

			WriteProjectStart(typeGuid, name, relativePath, project.ProjectGUID);

			if (!project.IsStubProject)
			{
				if (project.DependsOnProjects.Count > 0)
				{
					_sb.AppendLine("\tProjectSection(ProjectDependencies) = postProject");

					// Setup any addition dependencies this project has
					foreach (MSBuildProjectFile dependsOnProject in project.DependsOnProjects.Cast<MSBuildProjectFile>())
					{
						string dependsOnProjectGuid = FormatGuid(dependsOnProject.ProjectGUID);
						_sb.AppendLine($"\t\t{dependsOnProjectGuid} = {dependsOnProjectGuid}");
					}

					_sb.AppendLine("\tEndProjectSection");
				}
			}

			WriteProjectEnd();
		}
	}

	public void WriteGlobalStart()
	{
		_sb.AppendLine("Global");
	}

	public void WriteGlobalEnd()
	{
		_sb.AppendLine("EndGlobal");
	}

	public void WriteSolutionConfigurationPlatforms(List<VCSolutionConfigCombination> solutionConfigCombinations)
	{
		_sb.AppendLine("	GlobalSection(SolutionConfigurationPlatforms) = preSolution");

		HashSet<string> AppendedSolutionConfigAndPlatformNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
		foreach (VCSolutionConfigCombination SolutionConfigCombination in solutionConfigCombinations)
		{
			// We alias "Game" and "Program" to both have the same solution configuration, so we're careful not to add the same combination twice.
			if (!AppendedSolutionConfigAndPlatformNames.Contains(SolutionConfigCombination.VCSolutionConfigAndPlatformName))
			{
				_sb.AppendLine($"		{SolutionConfigCombination.VCSolutionConfigAndPlatformName} = {SolutionConfigCombination.VCSolutionConfigAndPlatformName}");
				AppendedSolutionConfigAndPlatformNames.Add(SolutionConfigCombination.VCSolutionConfigAndPlatformName);
			}
		}

		_sb.AppendLine("	EndGlobalSection");
	}

	public void WriteProjectConfigurationPlatforms(
		List<VCSolutionConfigCombination> solutionConfigCombinations,
		PlatformProjectGeneratorCollection platformProjectGenerators,
		Predicate<MSBuildProjectFile> debugPredicate)
	{
		_sb.AppendLine("	GlobalSection(ProjectConfigurationPlatforms) = postSolution");

		foreach (MSBuildProjectFile project in _allProjectFiles)
		{
			foreach (VCSolutionConfigCombination solutionConfigCombination in solutionConfigCombinations)
			{
				// Get the context for the current solution context
				MSBuildProjectContext? projectContext = project.GetMatchingProjectContext(
					solutionConfigCombination.TargetConfigurationName,
					solutionConfigCombination.Configuration,
					solutionConfigCombination.Platform,
					platformProjectGenerators,
					solutionConfigCombination.Architecture,
					_logger
				);

				if (projectContext == null)
				{
					continue;
				}

				// Override the configuration to build for UBT
				if (debugPredicate(project))
				{
					projectContext.ConfigurationName = "Debug";
				}

				// Write the solution mapping (e.g.  "{4232C52C-680F-4850-8855-DC39419B5E9B}.Debug|iOS.ActiveCfg = iOS_Debug|Win32")
				string guid = FormatGuid(project.ProjectGUID);
				string configAndPlatformName = solutionConfigCombination.VCSolutionConfigAndPlatformName;

				_sb.AppendLine($"		{guid}.{configAndPlatformName}.ActiveCfg = {projectContext.Name}");
				if (projectContext.bBuildByDefault)
				{
					_sb.AppendLine($"		{guid}.{configAndPlatformName}.Build.0 = {projectContext.Name}");
					if (projectContext.bDeployByDefault)
					{
						_sb.AppendLine($"		{guid}.{configAndPlatformName}.Deploy.0 = {projectContext.Name}");
					}
				}
			}
		}

		_sb.AppendLine("	EndGlobalSection");
	}

	public void WriteSolutionConfigurationPlatformsForCSharpOnlySolution(List<string> solutionConfigurations)
	{
		_sb.AppendLine("	GlobalSection(SolutionConfigurationPlatforms) = preSolution");

		foreach (string solutionConfiguration in solutionConfigurations)
		{
			string combination = $"{solutionConfiguration}|Any CPU";
			_sb.AppendLine($"		{combination} = {combination}");
		}

		_sb.AppendLine("	EndGlobalSection");
	}

	public void WriteProjectConfigurationPlatformsForCSharpOnlySolution(List<string> solutionConfigurations)
	{
		_sb.AppendLine("	GlobalSection(ProjectConfigurationPlatforms) = postSolution");

		foreach (VCSharpProjectFile project in _allProjectFiles.Cast<VCSharpProjectFile>())
		{
			foreach (string solutionConfiguration in solutionConfigurations)
			{
				MSBuildProjectContext projectContext = project.GetMatchingProjectContextForCSharp(bPreferBuildByDefault: true, solutionConfiguration);

				// Write the solution mapping (e.g.  "{4232C52C-680F-4850-8855-DC39419B5E9B}.Debug|iOS.ActiveCfg = iOS_Debug|Win32")
				string guid = FormatGuid(project.ProjectGUID);
				string configAndPlatformName = $"{solutionConfiguration}|Any CPU";

				_sb.AppendLine($"		{guid}.{configAndPlatformName}.ActiveCfg = {projectContext.Name}");
				if (projectContext.bBuildByDefault)
				{
					_sb.AppendLine($"		{guid}.{configAndPlatformName}.Build.0 = {projectContext.Name}");
					if (projectContext.bDeployByDefault)
					{
						_sb.AppendLine($"		{guid}.{configAndPlatformName}.Deploy.0 = {projectContext.Name}");
					}
				}
			}
		}

		_sb.AppendLine("	EndGlobalSection");
	}

	public void WriteUnrealVs(HashSet<UnrealTargetPlatform> validPlatforms)
	{
		const string UnrealVSGuid = "ddbf523f-7eb6-4887-bd51-85a714ff87eb";
		string validPlatformsString = String.Join(";", validPlatforms.Select(platform => platform.ToString()));

		_sb.AppendLine("\t# UnrealVS Section");
		_sb.AppendLine($"\tGlobalSection({UnrealVSGuid}) = preSolution");
		_sb.AppendLine($"\t\tAvailablePlatforms={validPlatformsString}");
		_sb.AppendLine("\tEndGlobalSection");
	}

	public void WriteSolutionProperties()
	{
		// HideSolutionNode sets whether or not the top-level solution entry is completely hidden in the UI.
		// We don't want that, as we need users to be able to right click on the solution tree item.
		_sb.AppendLine("	GlobalSection(SolutionProperties) = preSolution");
		_sb.AppendLine("		HideSolutionNode = FALSE");
		_sb.AppendLine("	EndGlobalSection");
	}

	public void WriteNestedProjects()
	{
		_sb.AppendLine("	GlobalSection(NestedProjects) = preSolution");

		// Every entry in this section is in the format "Guid1 = Guid2".  Guid1 is the child project (or solution
		// filter)'s GUID, and Guid2 is the solution filter directory to parent the child project (or solution
		// filter) to. This sets up the hierarchical solution explorer tree for all solution folders and projects.

		void FolderProcessorFunction(List<PrimaryProjectFolder> localFolders)
		{
			foreach (PrimaryProjectFolder folder in localFolders)
			{
				if (!_projectFolderGuids.TryGetValue(folder, out Guid folderGuid))
				{
					continue;
				}

				string folderGuidString = FormatGuid(_projectFolderGuids[folder]);

				foreach (MSBuildProjectFile childProject in folder.ChildProjects)
				{
					if (_allProjectFiles.Contains(childProject))
					{
						//	e.g. "{BF6FB09F-A2A6-468F-BE6F-DEBE07EAD3EA} = {C43B6BB5-3EF0-4784-B896-4099753BCDA9}"
						_sb.AppendLine($"		{FormatGuid(childProject.ProjectGUID)} = {folderGuidString}");
					}
				}

				foreach (PrimaryProjectFolder subFolder in folder.SubFolders)
				{
					// if this folder has no projects anywhere under it then skip it
					if (_projectFolderGuids.TryGetValue(subFolder, out Guid subFolderGuid))
					{
						//	e.g. "{BF6FB09F-A2A6-468F-BE6F-DEBE07EAD3EA} = {C43B6BB5-3EF0-4784-B896-4099753BCDA9}"
						_sb.AppendLine($"		{FormatGuid(subFolderGuid)} = {folderGuidString}");
					}
				}

				// Recurse into subfolders
				FolderProcessorFunction(folder.SubFolders);
			}
		}

		FolderProcessorFunction(_rootFolder.SubFolders);

		_sb.AppendLine("	EndGlobalSection");
	}

	/// <summary>
	/// Add any files that are inlined right inside the solution folder
	/// </summary>
	public void WriteProjectSolutionItems(PrimaryProjectFolder folder)
	{
		if (folder.Files.Count > 0)
		{
			_sb.AppendLine("	ProjectSection(SolutionItems) = preProject");
			foreach (string CurFile in folder.Files)
			{
				// Syntax is:  <relative file path> = <relative file path>
				_sb.AppendLine("		" + CurFile + " = " + CurFile);
			}
			_sb.AppendLine("	EndProjectSection");
		}
	}

	private bool FolderHasAnyProjects(PrimaryProjectFolder ProjectFolder)
	{
		foreach (MSBuildProjectFile ChildProject in ProjectFolder.ChildProjects)
		{
			if (_allProjectFiles.Contains(ChildProject))
			{
				return true;
			}
		}

		foreach (PrimaryProjectFolder SubFolder in ProjectFolder.SubFolders)
		{
			if (FolderHasAnyProjects(SubFolder))
			{
				return true;
			}
		}

		return false;
	}

	private Dictionary<PrimaryProjectFolder, Guid> GenerateProjectFolderGuids()
	{
		Dictionary<PrimaryProjectFolder, Guid> guids = [];
		foreach (PrimaryProjectFolder folder in _rootFolder.SubFolders)
		{
			GenerateProjectFolderGuids("UE5", folder, guids);
		}
		return guids;
	}

	private void GenerateProjectFolderGuids(
		string parentPath,
		PrimaryProjectFolder folder,
		Dictionary<PrimaryProjectFolder, Guid> guids)
	{
		if (!FolderHasAnyProjects(folder))
		{
			return;
		}

		string path = String.Format("{0}/{1}", parentPath, folder.FolderName);
		guids[folder] = MakeMd5Guid(path);

		foreach (PrimaryProjectFolder subFolder in folder.SubFolders)
		{
			GenerateProjectFolderGuids(path, subFolder, guids);
		}
	}

	public override string ToString() => _sb.ToString();

	private readonly StringBuilder _sb = new();
	private readonly PrimaryProjectFolder _rootFolder;
	private readonly ILogger _logger;
	private readonly List<MSBuildProjectFile> _allProjectFiles;
	private readonly Dictionary<PrimaryProjectFolder, Guid> _projectFolderGuids;
}
