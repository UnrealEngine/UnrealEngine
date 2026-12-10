// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Cryptography;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	enum XcodePerPlatformMode
	{
		OneWorkspacePerPlatform,
		OneTargetPerPlatform,
	}

	/// <summary>
	/// Xcode project file generator implementation
	/// </summary>
	class XcodeProjectFileGenerator : ProjectFileGenerator
	{
		/// <summary>
		///  Xcode makes a project per target, for modern to be able to pull in Cooked data
		/// </summary>
		protected override bool MakeProjectPerTarget => true;
		protected override bool AllowContentOnlyProjects => true;
		protected override bool AllowMultiModuleReference => true;

		public DirectoryReference? XCWorkspace;

		// always seed the random number the same, so multiple runs of the generator will generate the same project
		static readonly Random s_rand = new(0);

		// The project whose IDs MakeXcodeGuid makes on this thread, and how many IDs it has made for it
		[ThreadStatic]
		private static (string ProjectKey, int Count)? s_stableGuidProject;

		// how to handle multiple platforms
		public static XcodePerPlatformMode PerPlatformMode = XcodePerPlatformMode.OneWorkspacePerPlatform;

		/// <summary>
		/// Mark for distribution builds
		/// </summary>
		readonly bool _forDistribution = false;

		/// <summary>
		/// Don't use entitlements
		/// </summary>
		readonly bool _noEntitlements = false;

		/// <summary>
		/// Override BundleID
		/// </summary>
		readonly string _bundleIdentifier = "";

		/// <summary>
		/// Override AppName
		/// </summary>
		readonly string _appName = "";

		/// <summary>
		/// Store the single game project (when using -game -project=...) to a place that XcodeProjectLegacy can easily retrieve it
		/// </summary>
		public static FileReference? SingleGameProject = null;

		/// <summary>
		/// Shared file that the project agnostic projects can point to to get content only projects working nicely in Xcode
		/// </summary>
		public static FileReference ContentOnlySettingsFile = FileReference.Combine(Unreal.EngineDirectory, "Build/Xcode/ContentOnlySettings.xcconfig");

		/// <summary>
		/// A static copy of ProjectPlatforms from the base class
		/// </summary>
		public static List<UnrealTargetPlatform> XcodePlatforms = [];

		public static List<UnrealTargetPlatform?> WorkspacePlatforms = [];
		public static List<UnrealTargetPlatform?> RunTargetPlatforms = [];
		public static List<UnrealTargetPlatform?> NullPlatformList = [null];
		/// <summary>
		/// The configuration of the IntelliSense targets (<see cref="IntelliSenseMergeConsumer.CreateKey"/>) that the native info of each project comes from, and so the one its framework, bundle and dylib paths were resolved for. A path that depends on the configuration is only correct for this one.
		/// </summary>
		internal const UnrealTargetConfiguration NativeInfoConfiguration = UnrealTargetConfiguration.Development;

		/// <summary>
		/// Should we generate only a run project (no build/index targets)
		/// </summary>
		public static bool GenerateRunOnlyProject = false;

		/// <summary>
		/// Platforms we should generate IntelliSense data for, Xcode projects should index for each Apple platform.
		/// </summary>
		protected override List<UnrealTargetPlatform> GetIntelliSensePlatforms()
		{
			if (MakeProjectPerTarget)
			{
				// For now just allow indexing to work on Mac and IOS, enabling too many will make GPF and workspaces even slower
				List<UnrealTargetPlatform> platforms = [UnrealTargetPlatform.Mac, UnrealTargetPlatform.IOS];

				// Without IntelliSense the targets only give native info, which only the run targets of XcodePlatforms read
				return base.ShouldGenerateIntelliSenseData() ? platforms : [.. platforms.Intersect(XcodePlatforms)];
			}
			else
			{
				// If sharing projects across platform targets, we are unable to index separately (due to generated headers being platform dependent)
				// Choose Mac to be the platform for indexing
				return [UnrealTargetPlatform.Mac];
			}
		}

		/// <summary>
		/// Whether the IntelliSense pass creates targets, which it does without IntelliSense too unless the app is created on Windows
		/// </summary>
		/// <returns>True if the pass creates targets</returns>
		public override bool ShouldGenerateIntelliSenseData()
		{
			// The run-only project passes -NoIntellisense and still needs the native info of its target
			return base.ShouldGenerateIntelliSenseData() || !AppleExports.CreatingAppOnWindows(OnlyGameProject);
		}

		/// <summary>
		/// Whether the IntelliSense pass creates module compile environments, which only IntelliSense needs
		/// </summary>
		/// <returns>True unless -NoIntellisense turned IntelliSense off</returns>
		public override bool ShouldGenerateIntelliSenseCompileEnvironments()
		{
			// The base method returns the value of the override above
			return base.ShouldGenerateIntelliSenseData();
		}

		public XcodeProjectFileGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache, CommandLineArguments commandLine)
			: base(inOnlyGameProject, csharpProjCache)
		{
			SingleGameProject = inOnlyGameProject;
			if (commandLine.HasOption("-distribution"))
			{
				_forDistribution = true;
			}
			if (commandLine.HasOption("-noEntitlements"))
			{
				_noEntitlements = true;
			}
			if (commandLine.HasValue("-bundleID="))
			{
				_bundleIdentifier = commandLine.GetString("-bundleID=");
			}

			if (commandLine.HasValue("-appname="))
			{
				_appName = commandLine.GetString("-appname=");
			}

			// make sure only one Target writes the file
			lock (ContentOnlySettingsFile)
			{
				if (OnlyGameProject == null && !FileReference.Exists(ContentOnlySettingsFile))
				{
					DirectoryReference.CreateDirectory(ContentOnlySettingsFile.Directory);
					File.WriteAllLines(ContentOnlySettingsFile.FullName,
					[
							"// Enter the settings for your active code only project here. Note you will need to cook and stage your project before running.",
							"// Since we use the variables directly, we cannot take a single path to a uproject file, it must be split over two variables",
							"",
							"// Enter the path to the root directory of your project (use the full path - you can get it by selecting the folder in Finder and pressing Option-Command-C, then pasting here:",
							"UE_CONTENTONLY_PROJECT_DIR=",
							"",
							"// Enter the name of the project (which is your uproject filename without the extension)",
							"UE_CONTENTONLY_PROJECT_NAME=",
							"",
							"// Uncomment this line if you want the Editor to launch with your Content Only project above",
							"// UE_CONTENTONLY_EDITOR_STARTUP_PROJECT=$(UE_CONTENTONLY_PROJECT_DIR)/$(UE_CONTENTONLY_PROJECT_NAME).uproject",
							"",
							"",
							"",
							"",
							"",
							"// This is the default location for your Staged data, only change this if you know that you need to:",
							"UE_OVERRIDE_STAGE_DIR = $(UE_CONTENTONLY_PROJECT_DIR)/Saved/StagedBuilds/$(UE_TARGET_PLATFORM_NAME)",
					]);
				}
			}
		}

		/// <summary>
		/// Make a Guid string usable by Xcode (24 characters exactly). It is random unless <see cref="BeginStableXcodeGuids"/> is in effect on this thread.
		/// </summary>
		public static string MakeXcodeGuid()
		{
			if (s_stableGuidProject is (string projectKey, int count))
			{
				s_stableGuidProject = (projectKey, count + 1);
				return MakeStableXcodeGuid(projectKey, count);
			}

			string guid = "";

			byte[] randoms = new byte[12];
			lock(s_rand)
			{
#pragma warning disable CA5394 // Random Guids need to be stable so Random is fine
			s_rand.NextBytes(randoms);
#pragma warning restore CA5394
			}
			for (int index = 0; index < 12; index++)
			{
				guid += randoms[index].ToString("X2");
			}

			return guid;
		}

		/// <summary>
		/// Makes an Xcode ID (24 characters exactly) from a project and the position of the ID among the IDs made for it
		/// </summary>
		/// <param name="projectKey">Path of the project relative to the root directory</param>
		/// <param name="index">Position of the ID among the IDs made for the project</param>
		/// <returns>The ID</returns>
		internal static string MakeStableXcodeGuid(string projectKey, int index)
		{
			byte[] hash = SHA256.HashData(Encoding.UTF8.GetBytes($"{projectKey}:{index}"));
			return Convert.ToHexString(hash, 0, 12);
		}

		/// <summary>
		/// Makes <see cref="MakeXcodeGuid"/> on this thread derive each ID from the project and the order of the IDs until the returned object is disposed, so a project that has not changed gets the same IDs
		/// </summary>
		/// <param name="projectFile">Project, or project.pbxproj file, whose IDs to make</param>
		/// <returns>Object that restores the previous IDs when disposed</returns>
		internal static IDisposable BeginStableXcodeGuids(FileReference projectFile)
		{
			StableXcodeGuidScope scope = new(s_stableGuidProject);
			s_stableGuidProject = (projectFile.MakeRelativeTo(Unreal.RootDirectory).Replace('\\', '/'), 0);
			return scope;
		}

		/// <summary>
		/// Restores the IDs that were made before <see cref="BeginStableXcodeGuids"/>
		/// </summary>
		/// <param name="previous">The project whose IDs were made before, if any</param>
		private sealed class StableXcodeGuidScope((string ProjectKey, int Count)? previous) : IDisposable
		{
			/// <summary>
			/// Restores the project whose IDs were made before
			/// </summary>
			public void Dispose()
			{
				s_stableGuidProject = previous;
			}
		}

		/// File extension for project files we'll be generating (e.g. ".vcxproj")
		public override string ProjectFileExtension => ".xcodeproj";

		/// <summary>
		/// </summary>
		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesPath, ILogger logger)
		{
			foreach (DirectoryReference projectFile in DirectoryReference.EnumerateDirectories(inPrimaryProjectDirectory, $"{inPrimaryProjectName}*.xcworkspace"))
			{
				DirectoryReference.Delete(projectFile, true);
			}

			// Delete the project files folder
			if (DirectoryReference.Exists(inIntermediateProjectFilesPath))
			{
				try
				{
					DirectoryReference.Delete(inIntermediateProjectFilesPath, true);
				}
				catch (Exception ex)
				{
					logger.LogInformation("Error while trying to clean project files path {InIntermediateProjectFilesPath}. Ignored.", inIntermediateProjectFilesPath);
					logger.LogInformation("\t{Ex}", ex.Message);
				}
			}
		}

		/// <summary>
		/// Allocates a generator-specific project file object
		/// </summary>
		/// <param name="initFilePath">Path to the project file</param>
		/// <param name="baseDir">The base directory for files within this project</param>
		/// <returns>The newly allocated project file object</returns>
		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			// this may internally (later) make a Legacy project object if the unreal project wants old behavior
			// unfortunately, we can't read the project configs now because we don't have enough information to 
			// find the .uproject file for that would make this project (we could change the high level to pass it 
			// down but it would touch all project generators - not worth it if we end up removing the legacy)
			return new XcodeProjectXcconfig.XcodeProjectFile(initFilePath, baseDir, _forDistribution, _noEntitlements, _bundleIdentifier, _appName, MakeProjectPerTarget, SingleTargetName);
		}

		private static bool WriteWorkspaceSettingsFile(string path, ILogger logger)
		{
			StringBuilder workspaceSettingsContent = new();
			workspaceSettingsContent.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("<plist version=\"1.0\">" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("<dict>" + ProjectFileGenerator.NewLine);
			// @todo when we move to xcode 14, we remove these next 4 keys
			workspaceSettingsContent.Append("\t<key>BuildSystemType</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<string>Original</string>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>BuildLocationStyle</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<string>UseTargetSettings</string>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>CustomBuildLocationType</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<string>RelativeToDerivedData</string>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>DerivedDataLocationStyle</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<string>Default</string>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>IssueFilterStyle</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<string>ShowAll</string>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>LiveSourceIssuesEnabled</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<true/>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>SnapshotAutomaticallyBeforeSignificantChanges</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<true/>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>SnapshotLocationStyle</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<string>Default</string>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("</dict>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("</plist>" + ProjectFileGenerator.NewLine);
			return WriteFileIfChanged(path, workspaceSettingsContent.ToString(), logger);
		}

		private static bool WriteWorkspaceSharedSettingsFile(string path, ILogger logger)
		{
			StringBuilder workspaceSettingsContent = new();
			workspaceSettingsContent.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("<plist version=\"1.0\">" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("<dict>" + ProjectFileGenerator.NewLine);
			// @todo when we move to xcode 14, we remove these next 2 keys
			workspaceSettingsContent.Append("\t<key>DisableBuildSystemDeprecationWarning</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<true/>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>DisableBuildSystemDeprecationDiagnostic</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<true/>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<key>IDEWorkspaceSharedSettings_AutocreateContextsIfNeeded</key>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("\t<false/>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("</dict>" + ProjectFileGenerator.NewLine);
			workspaceSettingsContent.Append("</plist>" + ProjectFileGenerator.NewLine);
			return WriteFileIfChanged(path, workspaceSettingsContent.ToString(), logger);
		}

		private string PrimaryProjectNameForPlatform(UnrealTargetPlatform? platform)
		{
			string projectName = PrimaryProjectName;
			if (!String.IsNullOrEmpty(SingleTargetName))
			{
				projectName = $"{projectName}_{SingleTargetName}";
			}
			// if there are projectplatforms, then there is a platform name already in the name
			if (platform != null && ProjectPlatforms.Count == 0)
			{
				projectName = $"{projectName} ({platform})";
			}
			return projectName;
		}

		private bool WriteXcodeWorkspace(ILogger logger)
		{
			bool success = true;

			// loop opver all projects to see if at least one is modern (if not, we don't bother splitting up by platform)
			bool hasModernProjects = false;
			Action<List<PrimaryProjectFolder>>? findModern = null;
			findModern = (folderList) =>
			{
				foreach (PrimaryProjectFolder curFolder in folderList)
				{
					ProjectFile? modern = curFolder.ChildProjects.FirstOrDefault(p =>
						p.GetType() == typeof(XcodeProjectXcconfig.XcodeProjectFile) &&
						!((XcodeProjectXcconfig.XcodeProjectFile)p).HasLegacyProject);
					if (modern != null)
					{
						//Logger.LogWarning($"Project {Modern.ProjectFilePath} is modern");
						hasModernProjects = true;
					}
					if (!hasModernProjects)
					{
						findModern!(curFolder.SubFolders);
					}
				}
			};
			findModern(RootFolder.SubFolders);

			// if we want one workspace with multiple platforms, and we have at least one modern project, then process each platform individually
			// otherwise use null as Platform which means to merge all platforms
			List<UnrealTargetPlatform?> platformsToProcess = hasModernProjects ? WorkspacePlatforms : NullPlatformList;
			foreach (UnrealTargetPlatform? platform in platformsToProcess)
			{
				StringBuilder workspaceDataContent = new();
				workspaceDataContent.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>" + ProjectFileGenerator.NewLine);
				workspaceDataContent.Append("<Workspace" + ProjectFileGenerator.NewLine);
				workspaceDataContent.Append("   version = \"1.0\">" + ProjectFileGenerator.NewLine);

				List<XcodeProjectXcconfig.XcodeProjectFile> buildableProjects = [];

				System.Action<List<PrimaryProjectFolder> /* Folders */, string /* Ident */ >? addProjectsFunction = null;
				addProjectsFunction = (folderList, ident) =>
					{
						foreach (PrimaryProjectFolder curFolder in folderList)
						{
							workspaceDataContent.Append(ident + "   <Group" + ProjectFileGenerator.NewLine);
							workspaceDataContent.Append(ident + "      location = \"container:\"      name = \"" + curFolder.FolderName + "\">" + ProjectFileGenerator.NewLine);

							// add a reference to the file used for launching content only game projects (don't need the file if we are making a project for a single speciic project)
							if (hasModernProjects && OnlyGameProject == null && curFolder.FolderName == "Engine")
							{
								workspaceDataContent.Append("     <FileRef" + ProjectFileGenerator.NewLine);
								workspaceDataContent.Append("       location = \"group:" + ContentOnlySettingsFile.MakeRelativeTo(ProjectFileGenerator.PrimaryProjectPath) + "\">" + ProjectFileGenerator.NewLine);
								workspaceDataContent.Append("     </FileRef>" + ProjectFileGenerator.NewLine);
							}

							addProjectsFunction!(curFolder.SubFolders, ident + "   ");

							// Filter out anything that isn't an XC project, and that shouldn't be in the workspace
							IEnumerable<XcodeProjectXcconfig.XcodeProjectFile> supportedProjects =
									curFolder.ChildProjects.Where(p => p.GetType() == typeof(XcodeProjectXcconfig.XcodeProjectFile))
										.Select(p => (XcodeProjectXcconfig.XcodeProjectFile)p)
										.Where(p => XcodeProjectXcconfig.XcodeUtils.ShouldIncludeProjectInWorkspace(p))
										// @todo - still need to handle legacy project getting split up?
										.Where(p => p.RootProjects.Count == 0 || p.RootProjects.ContainsValue(platform))
										.OrderBy(p => p.ProjectFilePath.GetFileName());

							foreach (XcodeProjectXcconfig.XcodeProjectFile xcodeProject in supportedProjects)
							{
								// if we are only generating a single target project, skip any others now
								if (!String.IsNullOrEmpty(SingleTargetName) && xcodeProject.ProjectFilePath.GetFileNameWithoutAnyExtensions() != SingleTargetName)
								{
									continue;
								}

								// we have to re-check for each project - if it's a legacy project, even if we wanted it split, it won't be, so always point to 
								// the shared legacy project
								FileReference pathToProject = xcodeProject.ProjectFilePath;
								if (!xcodeProject.HasLegacyProject && PerPlatformMode == XcodePerPlatformMode.OneWorkspacePerPlatform)
								{
									pathToProject = xcodeProject.ProjectFilePathForPlatform(platform);
								}
								workspaceDataContent.Append(ident + "      <FileRef" + ProjectFileGenerator.NewLine);
								workspaceDataContent.Append(ident + "         location = \"group:" + pathToProject.MakeRelativeTo(ProjectFileGenerator.PrimaryProjectPath) + "\">" + ProjectFileGenerator.NewLine);
								workspaceDataContent.Append(ident + "      </FileRef>" + ProjectFileGenerator.NewLine);
							}

							buildableProjects.AddRange(supportedProjects);

							workspaceDataContent.Append(ident + "   </Group>" + ProjectFileGenerator.NewLine);
						}
					};
				addProjectsFunction(RootFolder.SubFolders, "");

				workspaceDataContent.Append("</Workspace>" + ProjectFileGenerator.NewLine);

				// Also, update project's schemes index so that the schemes are in a sensible order
				// (Game, Editor, Client, Server, Programs)
				int schemeIndex = 0;
				buildableProjects.Sort((projA, projB) =>
				{

					ProjectTarget targetA = projA.ProjectTargets.OfType<ProjectTarget>().OrderBy(t => t.TargetRules!.Type).First();
					ProjectTarget targetB = projB.ProjectTargets.OfType<ProjectTarget>().OrderBy(t => t.TargetRules!.Type).First();

					TargetType typeA = targetA.TargetRules!.Type;
					TargetType typeB = targetB.TargetRules!.Type;

					if (typeA != typeB)
					{
						return typeA.CompareTo(typeB);
					}

					return String.Compare(targetA.Name, targetB.Name, StringComparison.Ordinal);
				});

				foreach (XcodeProjectXcconfig.XcodeProjectFile xcodeProject in buildableProjects)
				{
					FileReference schemeManagementFile = xcodeProject.ProjectFilePathForPlatform(platform) + "/xcuserdata/" + Environment.UserName + ".xcuserdatad/xcschemes/xcschememanagement.plist";
					if (FileReference.Exists(schemeManagementFile))
					{
						string schemeManagementContent = FileReference.ReadAllText(schemeManagementFile);
						schemeManagementContent = schemeManagementContent.Replace(
							"<key>orderHint</key>\n\t\t\t<integer>1</integer>",
							"<key>orderHint</key>\n\t\t\t<integer>" + schemeIndex.ToString() + "</integer>",
							StringComparison.Ordinal);
						FileReference.WriteAllText(schemeManagementFile, schemeManagementContent);
						schemeIndex++;
					}
				}

				string projectName = PrimaryProjectNameForPlatform(platform);
				string workspaceDataFilePath = PrimaryProjectPath + "/" + projectName + ".xcworkspace/contents.xcworkspacedata";
				logger.LogInformation("Writing xcode workspace {WorkspaceDataPath}", Path.GetDirectoryName(workspaceDataFilePath));
				success = WriteFileIfChanged(workspaceDataFilePath, workspaceDataContent.ToString(), logger);
				if (success)
				{
					string workspaceSettingsFilePath = PrimaryProjectPath + "/" + projectName + ".xcworkspace/xcuserdata/" + Environment.UserName + ".xcuserdatad/WorkspaceSettings.xcsettings";
					success = WriteWorkspaceSettingsFile(workspaceSettingsFilePath, logger);
					string workspaceSharedSettingsFilePath = PrimaryProjectPath + "/" + projectName + ".xcworkspace/xcshareddata/WorkspaceSettings.xcsettings";
					success = WriteWorkspaceSharedSettingsFile(workspaceSharedSettingsFilePath, logger);

					// cache the location of the workspace, for users of this to know where the final workspace is
					XCWorkspace = new FileReference(workspaceDataFilePath).Directory;
				}
			}

			// delete outdated workspace files, reduce confusion (only for real workspaces, not stub ones)
			if (!GenerateRunOnlyProject)
			{
				if (hasModernProjects)
				{
					DirectoryReference outdatedWorkspaceDirectory = new(PrimaryProjectPath + "/" + PrimaryProjectNameForPlatform(null) + ".xcworkspace");
					if (DirectoryReference.Exists(outdatedWorkspaceDirectory))
					{
						DirectoryReference.Delete(outdatedWorkspaceDirectory, true);
					}
				}
				else
				{
					foreach (UnrealTargetPlatform? platform in WorkspacePlatforms)
					{
						DirectoryReference outdatedWorkspaceDirectory = new(PrimaryProjectPath + "/" + PrimaryProjectNameForPlatform(platform) + ".xcworkspace");
						if (DirectoryReference.Exists(outdatedWorkspaceDirectory))
						{
							DirectoryReference.Delete(outdatedWorkspaceDirectory, true);
						}
					}
				}
			}

			return success;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			return WriteXcodeWorkspace(logger);
		}

		/// <inheritdoc/>
		protected override void ConfigureProjectFileGeneration(string[] arguments, ref bool includeAllPlatforms, ILogger logger)
		{
			// Call parent implementation first
			base.ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);

			// reset some statics in case it runs twice
			XcodeProjectFileGenerator.XcodePlatforms.Clear();
			XcodeProjectFileGenerator.WorkspacePlatforms.Clear();
			XcodeProjectFileGenerator.RunTargetPlatforms.Clear();
			XcodeProjectFileGenerator.GenerateRunOnlyProject = false;

			if (ProjectPlatforms.Count > 0)
			{
				XcodePlatforms.AddRange(ProjectPlatforms);
			}
			else
			{
				// add platforms that have synced platform support
				foreach (UnrealTargetPlatform applePlatform in UEBuildPlatform.GetPlatformsInGroup(UnrealPlatformGroup.Apple))
				{
					if (InstalledPlatformInfo.IsValidPlatform(applePlatform, EProjectType.Code) && UEBuildPlatform.TryGetBuildPlatform(applePlatform, out _))
					{
						XcodePlatforms.Add(applePlatform);
					}
				}
			}

			if (PerPlatformMode == XcodePerPlatformMode.OneWorkspacePerPlatform)
			{
				WorkspacePlatforms = [.. XcodePlatforms.Select<UnrealTargetPlatform, UnrealTargetPlatform?>(x => x)];
			}
			else
			{
				WorkspacePlatforms = NullPlatformList;
			}

			foreach (string curArgument in arguments)
			{
				if (curArgument.Contains("-iOSDeployOnly", StringComparison.InvariantCultureIgnoreCase) ||
					curArgument.Contains("-tvOSDeployOnly", StringComparison.InvariantCultureIgnoreCase) ||
					curArgument.Contains("-DeployOnly", StringComparison.InvariantCultureIgnoreCase))
				{
					GenerateRunOnlyProject = true;
					break;
				}
			}

			if (GenerateRunOnlyProject)
			{
				IncludeConfigFiles = false;
				IncludeDocumentation = false;
				IncludeShaderSource = false;
				IncludeEngineSource = true;
				GeneratingTemporaryProjects = true;

				// generate just the engine project
				if (OnlyGameProject != null)
				{
					GeneratingGameProjectFiles = true;
				}
			}
		}

		/// <summary>
		/// Gives the project of a target the frameworks, bundles and dylibs that the modules of the target add to its .app
		/// </summary>
		/// <param name="model">The model of the created target</param>
		/// <param name="modules">The module environments that map to the project file of the target, in binary then module order</param>
		/// <param name="logger">Logger for output</param>
		protected override void AddTargetForIntellisense(TargetModel model, IReadOnlyList<TargetModuleEnvironment> modules, ILogger logger)
		{
			base.AddTargetForIntellisense(model, modules, logger);

			if (SingleTargetName != null && !model.Key.TargetName.Equals(SingleTargetName, StringComparison.OrdinalIgnoreCase))
			{
				return;
			}

			// a content only project shares the target of an engine project, and only the engine project gets the native info
			XcodeProjectXcconfig.XcodeProjectFile? projectFile = GeneratedProjectFiles.OfType<XcodeProjectXcconfig.XcodeProjectFile>().FirstOrDefault(x => !x.IsContentOnlyProject && x.ProjectTargets.OfType<ProjectTarget>().Any(target => target.UnrealProjectFilePath == model.Key.ProjectFile && target.Name.Equals(model.Key.TargetName, StringComparison.Ordinal)));
			if (projectFile == null)
			{
				return;
			}

			projectFile.ConditionalCreateLegacyProject();
			UnrealTargetPlatform platform = model.Target.Platform;
			// legacy projects do not read the native info, and the request of a content only project calls this again with the same target
			if (projectFile.HasLegacyProject || projectFile.GetNativeTargetInfo(platform) != null)
			{
				return;
			}

			try
			{
				List<UEBuildFramework> frameworks = [];
				List<UEBuildBundleResource> bundles = [];
				List<ModuleRules.RuntimeDependency> dylibs = [];
				foreach (UEBuildBinary binary in model.Binaries)
				{
					CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(model.GlobalEnvironment);
					foreach (UEBuildModuleCPP module in binary.Modules.OfType<UEBuildModuleCPP>())
					{
						CppCompileEnvironment compileEnvironment = module.CreateModuleCompileEnvironment(model.Target.Rules, binaryCompileEnvironment, logger);
						frameworks.AddRange(compileEnvironment.AdditionalFrameworks);
					}
					// walk over CPP and External modules looking for dylibs that need to be copied into the .app directly (not in a framework)
					foreach (UEBuildModule module in binary.Modules)
					{
						dylibs.AddRange(module.Rules.RuntimeDependencies.Inner.Where(x => x.Path.StartsWith("$(BinaryOutputDir)", StringComparison.Ordinal) && Path.GetExtension(x.SourcePath) == ".dylib"));
						bundles.AddRange(module.Rules.AdditionalBundleResources.Select(x => new UEBuildBundleResource(x)));
					}
				}

				projectFile.AddNativeTargetInfo(platform, new XcodeProjectXcconfig.XcodeNativeTargetInfo(frameworks.Count > 0 ? [.. frameworks.Distinct()] : null, bundles.Count > 0 ? [.. bundles.Distinct()] : null, dylibs.Count > 0 ? dylibs : null));
			}
			catch (Exception ex)
			{
				logger.LogDebug("Failed to build target {Target} for {Platform}. Skipping it for GettingNativeInfo. Exception:\n{Exception}", projectFile.ProjectFilePath.GetFileNameWithoutAnyExtensions(), platform, ex.Message);
				projectFile.AddNativeTargetInfo(platform, new XcodeProjectXcconfig.XcodeNativeTargetInfo(null, null, null));
			}
		}
	}
}
