// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class EddieProjectFileGenerator : ProjectFileGenerator
	{
		public EddieProjectFileGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache)
			: base(inOnlyGameProject, csharpProjCache)
		{
		}

		public override string ProjectFileExtension => ".wkst";

		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesPath, ILogger logger)
		{
			FileReference primaryProjDeleteFilename = FileReference.Combine(inPrimaryProjectDirectory, inPrimaryProjectName + ".wkst");
			if (FileReference.Exists(primaryProjDeleteFilename))
			{
				File.Delete(primaryProjDeleteFilename.FullName);
			}

			// Delete the project files folder
			if (DirectoryReference.Exists(inIntermediateProjectFilesPath))
			{
				try
				{
					Directory.Delete(inIntermediateProjectFilesPath.FullName, true);
				}
				catch (Exception ex)
				{
					logger.LogInformation("Error while trying to clean project files path {InIntermediateProjectFilesPath}. Ignored.", inIntermediateProjectFilesPath);
					logger.LogInformation("\t{Ex}", ex.Message);
				}
			}
		}

		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			return new EddieProjectFile(initFilePath, baseDir);
		}

		private bool WriteEddieWorkset(ILogger logger)
		{
			bool success = false;

			StringBuilder worksetDataContent = new();
			worksetDataContent.Append("# @Eddie Workset@" + ProjectFileGenerator.NewLine);
			worksetDataContent.Append("AddWorkset \"" + PrimaryProjectName + ".wkst\" \"" + PrimaryProjectPath + "\"" + ProjectFileGenerator.NewLine);

#pragma warning disable IDE0059 // Remove unnecessary value assignment - this is a false positive, the null assignment is required as the lambda is recursive.
			System.Action<String /*Path*/, List<PrimaryProjectFolder> /* Folders */>? addProjectsFunction = null;
			addProjectsFunction = (path, folderList) =>
				{
					foreach (PrimaryProjectFolder curFolder in folderList)
					{
						string newPath = path + "/" + curFolder.FolderName;
						worksetDataContent.Append("AddFileGroup \"" + newPath + "\" \"" + curFolder.FolderName + "\"" + ProjectFileGenerator.NewLine);

						addProjectsFunction!(newPath, curFolder.SubFolders);

						foreach (ProjectFile curProject in curFolder.ChildProjects)
						{
							EddieProjectFile? eddieProject = curProject as EddieProjectFile;
							if (eddieProject != null)
							{
								worksetDataContent.Append("AddFile \"" + eddieProject.ToString() + "\" \"" + eddieProject.ProjectFilePath + "\"" + ProjectFileGenerator.NewLine);
							}
						}

						worksetDataContent.Append("EndFileGroup \"" + newPath + "\"" + ProjectFileGenerator.NewLine);
					}
				};
#pragma warning restore IDE0059
			addProjectsFunction(PrimaryProjectName, RootFolder.SubFolders);

			string projectName = PrimaryProjectName;
			string filePath = PrimaryProjectPath + "/" + projectName + ".wkst";

			success = WriteFileIfChanged(filePath, worksetDataContent.ToString(), logger);

			return success;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			return WriteEddieWorkset(logger);
		}

		protected override void ConfigureProjectFileGeneration(string[] arguments, ref bool includeAllPlatforms, ILogger logger)
		{
			// Call parent implementation first
			base.ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);

			if (GeneratingGameProjectFiles)
			{
				IncludeEngineSource = true;
			}
		}
	}
}