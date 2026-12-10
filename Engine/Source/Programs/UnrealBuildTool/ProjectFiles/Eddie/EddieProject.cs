// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{

	class EddieSourceFile : ProjectFile.SourceFile
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public EddieSourceFile(FileReference initFilePath, DirectoryReference? initRelativeBaseFolder)
			: base(initFilePath, initRelativeBaseFolder)
		{
		}
	}

	class EddieFolder
	{
		public EddieFolder(string inName, string inPath)
		{
			Name = inName;
			Path = inPath;
			FullPath = null;
			IsModuleFolder = false;
		}

		public string Name;
		public string Path;
		public string? FullPath;
		public string? WorksetPath;
		public bool IsModuleFolder;
		public Dictionary<string, EddieFolder> Folders = [];
		public List<EddieSourceFile> Files = [];
	}

	class EddieProjectFile : ProjectFile
	{
		Dictionary<string, EddieFolder> _folders = [];

		public EddieProjectFile(FileReference initFilePath, DirectoryReference baseDir)
			: base(initFilePath, baseDir)
		{
		}

		public override string ToString()
		{
			return ProjectFilePath.GetFileNameWithoutExtension();
		}

		public override SourceFile? AllocSourceFile(FileReference initFilePath, DirectoryReference? initProjectSubFolder)
		{
			if (initFilePath.GetFileName().StartsWith('.'))
			{
				return null;
			}
			return new EddieSourceFile(initFilePath, initProjectSubFolder);
		}

		public static EddieFolder? FindFolderByRelativePath(ref Dictionary<string, EddieFolder> groups, string relativePath)
		{
			string[] parts = relativePath.Split(Path.DirectorySeparatorChar);
			string currentPath = "";
			Dictionary<string, EddieFolder> currentParent = groups;

			foreach (string part in parts)
			{
				EddieFolder currentGroup;

				if (!System.String.IsNullOrEmpty(currentPath))
				{
					currentPath += Path.DirectorySeparatorChar;
				}

				currentPath += part;

				if (!currentParent.TryGetValue(currentPath, out EddieFolder? value))
				{
					currentGroup = new EddieFolder(Path.GetFileName(currentPath), currentPath);
					currentParent.Add(currentPath, currentGroup);
				}
				else
				{
					currentGroup = value;
				}

				if (currentPath == relativePath)
				{
					return currentGroup;
				}

				currentParent = currentGroup.Folders;
			}

			return null;
		}

		private void ParseSourceFilesIntoGroups()
		{
			foreach (SourceFile curSourceFile in SourceFiles)
			{
				EddieSourceFile sourceFile = (EddieSourceFile)curSourceFile;
				string fileName = sourceFile.Reference.GetFileName();
				//string FileExtension = Path.GetExtension(FileName);
				//string FilePath = SourceFile.Reference.MakeRelativeTo(ProjectFilePath.Directory);
				//string FilePathMac = Utils.CleanDirectorySeparators(FilePath, '/');

				string projectRelativeSourceFile = curSourceFile.Reference.MakeRelativeTo(ProjectFilePath.Directory);
				string relativeSourceDirectory = Path.GetDirectoryName(projectRelativeSourceFile)!;
				// Use the specified relative base folder
				if (curSourceFile.BaseFolder != null)   // NOTE: We are looking for null strings, not empty strings!
				{
					relativeSourceDirectory = Path.GetDirectoryName(curSourceFile.Reference.MakeRelativeTo(curSourceFile.BaseFolder))!;
				}
				EddieFolder? group = FindFolderByRelativePath(ref _folders, relativeSourceDirectory);
				if (group != null)
				{
					if (fileName.EndsWith(".build.cs", System.StringComparison.Ordinal) ||
						fileName.EndsWith(".Build.cs", System.StringComparison.Ordinal) ||
						fileName.EndsWith(".csproj", System.StringComparison.Ordinal))
					{
						group.IsModuleFolder = true;
						group.WorksetPath = ProjectFilePath.FullName + "." + group.Name + ".wkst";
					}

					group.FullPath = Path.GetDirectoryName(sourceFile.Reference.FullName);
					group.Files.Add(sourceFile);
				}
			}
		}

		private static void EmitProject(StringBuilder content, Dictionary<string, EddieFolder> folders, ILogger logger)
		{
			foreach (KeyValuePair<string, EddieFolder> curGroup in folders)
			{
				if (Path.GetFileName(curGroup.Key) != "Documentation")
				{
					content.Append("AddFileGroup \"" + Path.GetFileName(curGroup.Key) + "\" \"" + (curGroup.Value.FullPath ?? curGroup.Value.Path) + "\"" + ProjectFileGenerator.NewLine);

					if (curGroup.Value.IsModuleFolder)
					{
						StringBuilder projectFileContent = new();

						projectFileContent.Append("# @Eddie Workset@" + ProjectFileGenerator.NewLine);
						projectFileContent.Append("AddWorkset \"" + Path.GetFileName(curGroup.Key) + ".wkst\" \"" + curGroup.Value.WorksetPath + "\"" + ProjectFileGenerator.NewLine);

						projectFileContent.Append("AddFileGroup \"" + Path.GetFileName(curGroup.Key) + "\" \"" + (curGroup.Value.FullPath ?? curGroup.Value.Path) + "\"" + ProjectFileGenerator.NewLine);

						EmitProject(projectFileContent, curGroup.Value.Folders, logger);

						foreach (EddieSourceFile file in curGroup.Value.Files)
						{
							projectFileContent.Append("AddFile \"" + file.Reference.GetFileName() + "\" \"" + file.Reference.FullName + "\"" + ProjectFileGenerator.NewLine);
						}

						projectFileContent.Append("EndFileGroup \"" + Path.GetFileName(curGroup.Key) + "\"" + ProjectFileGenerator.NewLine);

						ProjectFileGenerator.WriteFileIfChanged(curGroup.Value.WorksetPath!, projectFileContent.ToString(), logger);

						content.Append("AddFile \"" + Path.GetFileName(curGroup.Key) + "\" \"" + curGroup.Value.WorksetPath + "\"" + ProjectFileGenerator.NewLine);
					}
					else
					{
						EmitProject(content, curGroup.Value.Folders, logger);

						foreach (EddieSourceFile file in curGroup.Value.Files)
						{
							content.Append("AddFile \"" + file.Reference.GetFileName() + "\" \"" + file.Reference.FullName + "\"" + ProjectFileGenerator.NewLine);
						}
					}

					content.Append("EndFileGroup \"" + Path.GetFileName(curGroup.Key) + "\"" + ProjectFileGenerator.NewLine);
				}
			}
		}

		public override bool WriteProjectFile(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			//string TargetName = ProjectFilePath.GetFileNameWithoutExtension();

			//FileReference GameProjectPath = null;
			//foreach(ProjectTarget Target in ProjectTargets)
			//{
			//	if(Target.UnrealProjectFilePath != null)
			//	{
			//		GameProjectPath = Target.UnrealProjectFilePath;
			//		break;
			//	}
			//}

			StringBuilder projectFileContent = new();

			projectFileContent.Append("# @Eddie Workset@" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("AddWorkset \"" + ToString() + ".wkst\" \"" + ProjectFilePath.FullName + "\"" + ProjectFileGenerator.NewLine);

			ParseSourceFilesIntoGroups();
			EmitProject(projectFileContent, _folders, logger);

			return ProjectFileGenerator.WriteFileIfChanged(ProjectFilePath.FullName, projectFileContent.ToString(), logger);
		}
	}
}
