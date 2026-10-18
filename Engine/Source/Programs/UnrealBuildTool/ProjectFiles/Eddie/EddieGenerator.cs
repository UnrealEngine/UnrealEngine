// Copyright Epic Games, Inc. All Rights Reserved.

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

		public override void CleanProjectFiles(DirectoryReference InPrimaryProjectDirectory, string InPrimaryProjectName, DirectoryReference InIntermediateProjectFilesPath, ILogger Logger)
		{
			FileReference primaryProjDeleteFilename = FileReference.Combine(InPrimaryProjectDirectory, InPrimaryProjectName + ".wkst");
			if (FileReference.Exists(primaryProjDeleteFilename))
			{
				File.Delete(primaryProjDeleteFilename.FullName);
			}

			// Delete the project files folder
			if (DirectoryReference.Exists(InIntermediateProjectFilesPath))
			{
				try
				{
					Directory.Delete(InIntermediateProjectFilesPath.FullName, true);
				}
				catch (Exception ex)
				{
					Logger.LogInformation("Error while trying to clean project files path {InIntermediateProjectFilesPath}. Ignored.", InIntermediateProjectFilesPath);
					Logger.LogInformation("\t{Ex}", ex.Message);
				}
			}
		}

		protected override ProjectFile AllocateProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
		{
			return new EddieProjectFile(InitFilePath, BaseDir);
		}

		private bool WriteEddieWorkset(ILogger logger)
		{
			bool bSuccess = false;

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

			bSuccess = WriteFileIfChanged(filePath, worksetDataContent.ToString(), logger);

			return bSuccess;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? UBTProject, PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			return WriteEddieWorkset(Logger);
		}

		protected override void ConfigureProjectFileGeneration(string[] Arguments, ref bool IncludeAllPlatforms, ILogger Logger)
		{
			// Call parent implementation first
			base.ConfigureProjectFileGeneration(Arguments, ref IncludeAllPlatforms, Logger);

			if (bGeneratingGameProjectFiles)
			{
				bIncludeEngineSource = true;
			}
		}
	}
}