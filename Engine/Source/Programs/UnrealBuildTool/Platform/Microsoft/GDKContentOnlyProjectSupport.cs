// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Helper functionality for easier F5 debugging for blueprint-only projects
	/// </summary>
	public static class GDKContentOnlyProjectSupport
	{
		private class Config
		{
			/// <summary>
			/// Path to the .uproject file to use when F5 debugging a content-only project via the UE5 engine project
			/// </summary>
			[XmlConfigFile(Category = "GDKPlatform")]
			public string ContentOnlyDebugProject = "";

			public Config()
			{
				XmlConfig.ApplyTo(this);
			}
		}

		/// <summary>
		/// Get the configured content-only debug project, if any
		/// </summary>
		public static string ContentOnlyDebugProject
		{
			get
			{
				Config config = new();
				return config.ContentOnlyDebugProject;
			}
		}

		/// <summary>
		/// Helper function to get the content-only debug project for the given target, if applicable and supported
		/// </summary>
		private static string? GetProjectFileFromTargetInternal(ReadOnlyTargetRules target, ILogger logger)
		{
			string projectFileName = ContentOnlyDebugProject;

			// early out if this isn't required
			if (target.ProjectFile != null || target.Type == TargetType.Program || String.IsNullOrEmpty(projectFileName) || !Environment.CommandLine.Contains("-frommsbuild", StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}

			// find & verify the uproject name
			if (String.IsNullOrEmpty(Path.GetExtension(projectFileName)))
			{
				projectFileName += ".uproject";
			}
			if (String.IsNullOrEmpty(Path.GetDirectoryName(projectFileName)))
			{
				FileReference? foundProject = NativeProjectsBase.EnumerateProjectFiles(logger).FirstOrDefault(x => x.GetFileName().Equals(projectFileName, StringComparison.OrdinalIgnoreCase));
				if (foundProject != null)
				{
					projectFileName = foundProject.FullName;
				}
			}
			else if (!Path.IsPathRooted(projectFileName))
			{
				projectFileName = Path.GetFullPath(projectFileName, Unreal.RootDirectory.FullName);
			}
			if (!File.Exists(projectFileName))
			{
				throw new BuildException($"ContentOnlyDebugProject not found: {projectFileName}");
			}

			return projectFileName;
		}

		/// <summary>
		/// Stores the path to the content-only debug project in the target receipt
		/// </summary>
		public static bool ModifyTargetReceipt(ReadOnlyTargetRules target, TargetReceipt receipt, ILogger logger)
		{
			string? projectFileName = GetProjectFileFromTargetInternal(target, logger);
			if (projectFileName == null)
			{
				return false;
			}

			// add the receipt property, root-relative so copies of the tree match
			FileReference projectFile = new(projectFileName);
			string recordedProjectFileName = projectFile.IsUnderDirectory(Unreal.RootDirectory) ? projectFile.MakeRelativeTo(Unreal.RootDirectory) : projectFileName;
			receipt.AdditionalProperties.Add(new ReceiptProperty("ContentOnlyDebugProject", recordedProjectFileName));
			logger.LogInformation("*** GDK F5 debugging for content-only projects is enabled via ContentOnlyDebugProject. Using project {ProjectFileName} ***", projectFileName);
			return true;
		}

		/// <summary>
		/// Retrieves the path to the project from the given target receipt
		/// </summary>
		public static FileReference? GetProjectFileFromTargetReceipt(TargetReceipt receipt, ILogger logger)
		{
			FileReference? projectFile = receipt.ProjectFile;

			// No project file was specified - this might be the UE5 project & someone wants to F5 debug it.
			// We need to know the project so the MicrosoftGame.config can be generated with the correct package data
			if (projectFile == null && receipt.TargetType != TargetType.Program && Environment.CommandLine.Contains("-frommsbuild", StringComparison.OrdinalIgnoreCase))
			{
				string? projectFilePath = receipt.AdditionalProperties.FirstOrDefault(x => x.Name == "ContentOnlyDebugProject")?.Value;
				projectFile = GetVerifiedProjectFile(projectFilePath, logger, true);
				if (projectFile == null)
				{
					return null;
				}
			}

			return projectFile;
		}

		private static FileReference? GetVerifiedProjectFile(string? projectFilePath, ILogger logger, bool useLog)
		{
			FileReference? projectFile = null;

			if (projectFilePath == null)
			{
				if (useLog)
				{
					// ideally this would be a build failure for F5 debugging - unfortunately this same code is run via UnrealVS batch build and we can't distingish it
					logger.LogError("{BuildConfigXmlFileName}: warning : *** No project specified for the engine solution - this is required for F5 debugging so that the correct MicrosoftGame.config can be generated. Missing <ContentOnlyDebugProject> *** \nPlease add this to your BuildConfiguration.xml:\n\n<GDKPlatform>\n\t<ContentOnlyDebugProject>Path/To/Project.uproject</ContentOnlyDebugProject>\n</GDKPlatform>\n", GetBuildConfigXmlFileName());
				}
			}
			else
			{
				if (!Path.IsPathRooted(projectFilePath))
				{
					projectFilePath = Path.Combine(Unreal.RootDirectory.FullName, projectFilePath);
				}

				projectFile = new FileReference(projectFilePath);
				if (!FileReference.Exists(projectFile))
				{
					throw new BuildException($"*** Cannot find ContentOnlyDebugProject {projectFile} ***");
				}

				// see if this project has a temporary target.cs file
				DirectoryReference projectDir = projectFile.Directory;
				DirectoryReference tempSourceDir = DirectoryReference.Combine(projectDir, "Intermediate", "Source");
				if (DirectoryReference.Exists(tempSourceDir) && DirectoryReference.EnumerateFiles(tempSourceDir, "*.target.cs", SearchOption.TopDirectoryOnly).Any())
				{
					throw new BuildException($"{GetBuildConfigXmlFileName()}: error : *** Content-only project {projectFile.GetFileName()} has a temporary target.cs. You need to include temp targets in your solution and debug {projectFile.GetFileNameWithoutAnyExtensions()} directly.\nPlease add this to your BuildConfiguration.xml and regenerate project files: ***\n<ProjectFileGenerator>\n\t<bIncludeTempTargets>true</bIncludeTempTargets>\n</ProjectFileGenerator>\n");
				}
			}

			return projectFile;
		}

		private static string GetBuildConfigXmlFileName()
		{
			// find a BuildConfiguration.xml, favoring the global appdata one
			DirectoryReference? appDataFolder = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.ApplicationData);
			XmlConfig.InputFile? buildConfig = XmlConfig.InputFiles.FirstOrDefault(x => appDataFolder != null && x.Location.IsUnderDirectory(appDataFolder)) ?? XmlConfig.InputFiles.FirstOrDefault();

			// ideally we have a path to a usable BuildConfiguration.xml, but any 'file name' will do; it will get shown in VS's Error List window.
			return buildConfig?.Location.FullName ?? "BuildConfiguration.xml";
		}

		/// <summary>
		/// Retrieves the path to the project from the given target
		/// </summary>
		public static FileReference? GetProjectFileFromTarget(ReadOnlyTargetRules target, ILogger logger, bool useLog = true)
		{
			FileReference? projectFile = target.ProjectFile;

			// No project file was specified - this might be the UE5 project & someone wants to F5 debug it.
			// We need to know the project so the MicrosoftGame.config can be generated with the correct package data
			if (projectFile == null && target.Type != TargetType.Program && Environment.CommandLine.Contains("-frommsbuild", StringComparison.OrdinalIgnoreCase))
			{
				string? projectFilePath = GetProjectFileFromTargetInternal(target, logger);
				projectFile = GetVerifiedProjectFile(projectFilePath, logger, useLog);
				if (projectFile == null)
				{
					return null;
				}

				if (useLog)
				{
					logger.LogInformation("*** GDK F5 debugging for content-only projects is enabled via ContentOnlyDebugProject. Using project {ProjectFileName} ***", projectFilePath);
				}
			}

			return projectFile;
		}
	}
}
