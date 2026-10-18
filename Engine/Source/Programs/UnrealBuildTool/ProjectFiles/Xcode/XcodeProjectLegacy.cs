// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.XcodeProjectXcconfig;

namespace UnrealBuildTool.XcodeProjectLegacy
{
	/// <summary>
	/// Represents a group of files shown in Xcode's project navigator as a folder
	/// </summary>
	class XcodeFileGroup
	{
		public XcodeFileGroup(string inName, string inPath, bool inIsReference)
		{
			GroupName = inName;
			GroupPath = inPath;
			GroupGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			bIsReference = inIsReference;
		}

		public string GroupGuid;
		public string GroupName;
		public string GroupPath;
		public Dictionary<string, XcodeFileGroup> Children = [];
		public List<XcodeSourceFile> Files = [];
		public bool bIsReference;
	}

	class XcodeBuildConfig
	{
		public XcodeBuildConfig(string inDisplayName, string inBuildTarget, FileReference? inMacExecutablePath, FileReference? inIOSExecutablePath, FileReference? inTVOSExecutablePath,
			ProjectTarget? inProjectTarget, UnrealTargetConfiguration inBuildConfig)
		{
			DisplayName = inDisplayName;
			MacExecutablePath = inMacExecutablePath;
			IOSExecutablePath = inIOSExecutablePath;
			TVOSExecutablePath = inTVOSExecutablePath;
			BuildTarget = inBuildTarget;
			ProjectTarget = inProjectTarget;
			BuildConfig = inBuildConfig;
		}

		public string DisplayName;
		public FileReference? MacExecutablePath;
		public FileReference? IOSExecutablePath;
		public FileReference? TVOSExecutablePath;
		public string BuildTarget;
		public ProjectTarget? ProjectTarget;
		public UnrealTargetConfiguration BuildConfig;
	};

	class XcodeExtensionInfo
	{
		public XcodeExtensionInfo(string inName)
		{
			Name = inName;
			TargetDependencyGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			TargetProxyGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			TargetGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			ProductGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			ResourceBuildPhaseGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			ConfigListGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			AllConfigs = [];
		}

		public string Name;
		public string TargetDependencyGuid;
		public string TargetProxyGuid;
		public string TargetGuid;
		public string ProductGuid;
		public string ResourceBuildPhaseGuid;
		public string ConfigListGuid;
		public Dictionary<string, XcodeBuildConfig> AllConfigs;

		public string? ConfigurationContents;
	}

	class XcodeProjectFile : ProjectFile
	{
		Dictionary<string, XcodeFileGroup> _groups = [];

		/// <summary>
		/// Constructs a new project file object
		/// </summary>
		/// <param name="initFilePath">The path to the project file on disk</param>
		/// <param name="baseDir">The base directory for files within this project</param>
		/// <param name="isForDistribution">True for distribution builds</param>
		/// <param name="bundleID">Override option for bundle identifier</param>
		/// <param name="inAppName"></param>
		/// <param name="bMakeProjectPerTarget"></param>
		public XcodeProjectFile(FileReference initFilePath, DirectoryReference baseDir, bool isForDistribution, string bundleID, string inAppName, bool bMakeProjectPerTarget)
			: base(initFilePath, baseDir)
		{
			_bForDistribution = isForDistribution;
			_bundleIdentifier = bundleID;
			_appName = inAppName;
			_bMakeProjectPerTarget = bMakeProjectPerTarget;
		}

		public override string ToString()
		{
			return ProjectFilePath.GetFileNameWithoutExtension();
		}

		/// <summary>
		/// Temporary for developing this feature
		/// </summary>
		readonly bool _bMakeProjectPerTarget;

		/// <summary>
		///  Used to mark the project for distribution (some platforms require this)
		/// </summary>
		readonly bool _bForDistribution = false;

		/// <summary>
		/// Override for bundle identifier
		/// </summary>
		readonly string _bundleIdentifier = "";

		/// <summary>
		/// Override AppName
		/// </summary>
		readonly string _appName = "";

		/// <summary>
		/// Architectures supported for iOS
		/// </summary>
		readonly UnrealArch[] _supportedIOSArchitectures = [UnrealArch.Arm64];

		/// <summary>
		/// Gets Xcode file category based on its extension
		/// </summary>
		private static string GetFileCategory(string extension)
		{
			// @todo Mac: Handle more categories
			switch (extension)
			{
				case ".framework":
					return "Frameworks";
				default:
					return "Sources";
			}
		}

		/// <summary>
		/// Gets Xcode file type based on its extension
		/// </summary>
		private static string GetFileType(string extension)
		{
			// @todo Mac: Handle more file types
			switch (extension)
			{
				case ".c":
				case ".m":
					return "sourcecode.c.objc";
				case ".cc":
				case ".cpp":
				case ".cxx":
				case ".mm":
					return "sourcecode.cpp.objcpp";
				case ".h":
				case ".inl":
				case ".pch":
					return "sourcecode.c.h";
				case ".framework":
					return "wrapper.framework";
				case ".plist":
					return "text.plist.xml";
				case ".png":
					return "image.png";
				case ".icns":
					return "image.icns";
				default:
					return "file.text";
			}
		}

		/// <summary>
		/// Returns true if Extension is a known extension for files containing source code
		/// </summary>
		private static bool IsSourceCode(string extension)
		{
			return extension == ".c" || extension == ".cc" || extension == ".cxx" || extension == ".cpp" || extension == ".m" || extension == ".mm";
		}

		private static bool ShouldIncludeFileInBuildPhaseSection(XcodeSourceFile sourceFile)
		{
			string fileExtension = sourceFile.Reference.GetExtension();

			if (IsSourceCode(fileExtension))
			{
				foreach (string platformName in UnrealTargetPlatform.GetValidPlatformNames())
				{
					string altName = platformName == "Win64" ? "windows" : platformName;
					if ((sourceFile.Reference.FullName.Contains($"/{platformName}/", StringComparison.OrdinalIgnoreCase) || sourceFile.Reference.FullName.Contains($"/{altName}/", StringComparison.OrdinalIgnoreCase))
						&& platformName != "Mac" && platformName != "IOS" && platformName != "TVOS")
					{
						// Build phase is used for indexing only and indexing currently works only with files that can be compiled for Mac, so skip files for other platforms
						return false;
					}
				}

				return true;
			}

			return false;
		}

		/// <summary>
		/// Returns a project navigator group to which the file should belong based on its path.
		/// Creates a group tree if it doesn't exist yet.
		/// </summary>
		private static XcodeFileGroup? FindGroupByAbsolutePath(ref Dictionary<string, XcodeFileGroup> groups, string absolutePath)
		{
			string[] parts = absolutePath.Split(Path.DirectorySeparatorChar);
			string currentPath = "/";
			Dictionary<string, XcodeFileGroup> currentSubGroups = groups;

			for (int index = 1; index < parts.Length; ++index)
			{
				string part = parts[index];

				if (currentPath.Length > 1)
				{
					currentPath += Path.DirectorySeparatorChar;
				}

				currentPath += part;

				XcodeFileGroup currentGroup;
				if (!currentSubGroups.ContainsKey(currentPath))
				{
					currentGroup = new XcodeFileGroup(Path.GetFileName(currentPath), currentPath, currentPath.EndsWith(".xcassets", StringComparison.Ordinal));
					currentSubGroups.Add(currentPath, currentGroup);
				}
				else
				{
					currentGroup = currentSubGroups[currentPath];
				}

				if (currentPath == absolutePath)
				{
					return currentGroup;
				}

				currentSubGroups = currentGroup.Children;
			}

			return null;
		}

		/// <summary>
		/// Convert all paths to Apple/Unix format (with forward slashes)
		/// </summary>
		/// <param name="inPath">The path to convert</param>
		/// <returns>The normalized path</returns>
		private static string ConvertPath(string inPath)
		{
			return inPath.Replace("\\", "/", StringComparison.Ordinal);
		}

		/// <summary>
		/// Allocates a generator-specific source file object
		/// </summary>
		/// <param name="InitFilePath">Path to the source file on disk</param>
		/// <param name="InitProjectSubFolder">Optional sub-folder to put the file in.  If empty, this will be determined automatically from the file's path relative to the project file</param>
		/// <returns>The newly allocated source file object</returns>
		public override SourceFile? AllocSourceFile(FileReference InitFilePath, DirectoryReference? InitProjectSubFolder)
		{
			if (InitFilePath.GetFileName().StartsWith('.'))
			{
				return null;
			}
			return new XcodeSourceFile(InitFilePath, InitProjectSubFolder);
		}

		/// <summary>
		/// Generates bodies of all sections that contain a list of source files plus a dictionary of project navigator groups.
		/// </summary>
		private void GenerateSectionsWithSourceFiles(StringBuilder pbxBuildFileSection, StringBuilder pbxFileReferenceSection, StringBuilder pbxSourcesBuildPhaseSection, string targetAppGuid, string targetName, bool bIsAppBundle)
		{
			SourceFiles.Sort((x, y) => { return x.Reference.CompareTo(y.Reference); });

			foreach (XcodeSourceFile sourceFile in SourceFiles.OfType<XcodeSourceFile>())
			{
				string fileName = sourceFile.Reference.GetFileName();
				string fileExtension = Path.GetExtension(fileName);
				string filePath = sourceFile.Reference.MakeRelativeTo(ProjectFilePath.Directory);
				string filePathMac = Utils.CleanDirectorySeparators(filePath, '/');

				if (IsGeneratedProject)
				{
					pbxBuildFileSection.Append(String.Format("\t\t{0} /* {1} in {2} */ = {{isa = PBXBuildFile; fileRef = {3} /* {1} */; }};" + ProjectFileGenerator.NewLine,
						sourceFile.FileGuid,
						fileName,
						GetFileCategory(fileExtension),
						sourceFile.FileRefGuid));
				}

				pbxFileReferenceSection.Append(String.Format("\t\t{0} /* {1} */ = {{isa = PBXFileReference; explicitFileType = {2}; name = \"{1}\"; path = \"{3}\"; sourceTree = SOURCE_ROOT; }};" + ProjectFileGenerator.NewLine,
					sourceFile.FileRefGuid,
					fileName,
					GetFileType(fileExtension),
					filePathMac));

				if (ShouldIncludeFileInBuildPhaseSection(sourceFile))
				{
					pbxSourcesBuildPhaseSection.Append("\t\t\t\t" + sourceFile.FileGuid + " /* " + fileName + " in Sources */," + ProjectFileGenerator.NewLine);
				}

				XcodeFileGroup? group = FindGroupByAbsolutePath(ref _groups, sourceFile.Reference.Directory.FullName);
				group?.Files.Add(sourceFile);
			}

			pbxFileReferenceSection.Append(String.Format("\t\t{0} /* {1} */ = {{isa = PBXFileReference; explicitFileType = {2}; path = {1}; sourceTree = BUILT_PRODUCTS_DIR; }};" + ProjectFileGenerator.NewLine, targetAppGuid, targetName, bIsAppBundle ? "wrapper.application" : "\"compiled.mach-o.executable\""));
		}

		private void GenerateSectionsWithExtensions(StringBuilder pbxBuildFileSection, StringBuilder pbxFileReferenceSection, StringBuilder pbxCopyFilesBuildPhaseSection, StringBuilder pbxResourcesBuildPhaseSection,
													List<XcodeExtensionInfo> allExtensions, FileReference? uprojectPath, List<XcodeBuildConfig> buildConfigs)
		{
			if (uprojectPath != null)
			{
				string projectExtensionsDir = Path.Combine(Path.GetDirectoryName(uprojectPath.FullName)!, "Build/IOS/Extensions");
				//string ProjectIntermediateDir = Path.Combine(Path.GetDirectoryName(UProjectPath.FullName), "Intermediate/IOS/Extensions");

				if (Directory.Exists(projectExtensionsDir))
				{
					foreach (DirectoryInfo di in new System.IO.DirectoryInfo(projectExtensionsDir).EnumerateDirectories())
					{
						Console.WriteLine("  Project {0} has Extension {1}!", uprojectPath, di);

						// assume each Extension in here will create a resulting Extension.appex
						string extension = di.Name + ".appex";

						string extensionGuid = XcodeProjectFileGenerator.MakeXcodeGuid();

						// make an extension info object
						XcodeExtensionInfo extensionInfo = new(di.Name);
						allExtensions.Add(extensionInfo);

						pbxBuildFileSection.Append(String.Format("\t\t{0} /* {1} in Embed App Extensions */ = {{isa = PBXBuildFile; fileRef = {2} /* {1} */; settings = {{ATTRIBUTES = (RemoveHeadersOnCopy, ); }}; }};" + ProjectFileGenerator.NewLine,
							extensionGuid,
							extension,
							extensionInfo.ProductGuid));

						pbxFileReferenceSection.Append(String.Format("\t\t{0} /* {1} */ = {{isa = PBXFileReference; explicitFileType = wrapper.app-extension; path = \"{1}\"; sourceTree = BUILT_PRODUCTS_DIR; }};" + ProjectFileGenerator.NewLine,
							extensionInfo.ProductGuid,
							extension));

						pbxCopyFilesBuildPhaseSection.Append(String.Format("\t\t\t\t{0} /* {1} in Embed App Extensions */," + ProjectFileGenerator.NewLine,
							extensionGuid,
							extension));

						pbxResourcesBuildPhaseSection.Append("/* Begin PBXResourcesBuildPhase section */" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("\t\t" + extensionInfo.ResourceBuildPhaseGuid + " /* Resources */ = {" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("\t\t\tisa = PBXResourcesBuildPhase;" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("\t\t\tbuildActionMask = 2147483647;" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("\t\t\tfiles = (" + ProjectFileGenerator.NewLine);
						if (Directory.Exists(Path.Combine(di.FullName, "Resources")))
						{
							DirectoryInfo resourceDir = new(Path.Combine(di.FullName, "Resources"));
							foreach (FileSystemInfo fsi in resourceDir.EnumerateFileSystemInfos())
							{
								if (fsi.Name.StartsWith('.'))
								{
									continue;
								}
								// for each resource, put it into the File/FileRef section, and into the CopyResuorceBuildPhase
								string resourceGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
								string resourceRefGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
								pbxBuildFileSection.Append(String.Format("\t\t{0} /* {1} in Embed App Extensions */ = {{isa = PBXBuildFile; fileRef = {2} /* {1} */; }};" + ProjectFileGenerator.NewLine,
									resourceGuid,
									fsi.Name,
									resourceRefGuid));

								// lastKnownFileType = wrapper.app-extension; 
								pbxFileReferenceSection.Append(String.Format("\t\t{0} /* {1} */ = {{isa = PBXFileReference; lastKnownFileType = folder.assetcatalog; path = \"{2}\"; sourceTree = \"<absolute>\"; }};" + ProjectFileGenerator.NewLine,
									resourceRefGuid,
									fsi.Name,
									// @todo: make this relative path!! 
									fsi.FullName));

								pbxResourcesBuildPhaseSection.Append("\t\t\t\t" + resourceGuid + " /* " + fsi.Name + " in " + resourceDir.Name + " */," + ProjectFileGenerator.NewLine);
							}
						}
						pbxResourcesBuildPhaseSection.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("\t\t\trunOnlyForDeploymentPostprocessing = 0;" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("\t\t};" + ProjectFileGenerator.NewLine);
						pbxResourcesBuildPhaseSection.Append("/* End PBXResourcesBuildPhase section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);

						StringBuilder configSection = new();
						// copy over the configs from the general project to the extension
						foreach (XcodeBuildConfig configuration in buildConfigs)
						{
							string configGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
							string configName = configuration.DisplayName;

							configSection.Append("\t\t" + configGuid + " /* " + configName + " */ = {" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\tisa = XCBuildConfiguration;" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\tbuildSettings = {" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\t\tASSETCATALOG_COMPILER_APPICON_NAME = \"iMessage App Icon\";" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\t\tINFOPLIST_FILE = \"" + Path.Combine(di.FullName, "Info.plist") + "\";" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\t\tSKIP_INSTALL = YES;" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\t\tPRODUCT_NAME = \"$(TARGET_NAME)\";" + ProjectFileGenerator.NewLine);

							bool bSupportIOS = true;
							bool bSupportTVOS = true;
							if (bSupportIOS && InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.IOS, EProjectType.Code))
							{
								IOSPlatform iosPlatform = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.IOS));
								IOSProjectSettings projectSettings = iosPlatform.ReadProjectSettings(uprojectPath);
								configSection.Append("\t\t\t\t\"PRODUCT_BUNDLE_IDENTIFIER[sdk=iphoneos*]\" = " + projectSettings.BundleIdentifier + "." + extensionInfo.Name + ";" + ProjectFileGenerator.NewLine);
							}

							if (bSupportTVOS && InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.TVOS, EProjectType.Code))
							{
								TVOSPlatform tvosPlatform = ((TVOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.TVOS));
								TVOSProjectSettings projectSettings = tvosPlatform.ReadProjectSettings(uprojectPath);
								configSection.Append("\t\t\t\t\"PRODUCT_BUNDLE_IDENTIFIER[sdk=appletvos*]\" = " + projectSettings.BundleIdentifier + "." + extensionInfo.Name + ";" + ProjectFileGenerator.NewLine);
							}

							string? iosRuntimeVersion, tvosRuntimeVersion;
							AppendPlatformConfiguration(configSection, configuration, extensionInfo.Name, uprojectPath, false, bSupportIOS, bSupportTVOS, out iosRuntimeVersion, out tvosRuntimeVersion);

							configSection.Append("\t\t\t};" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t\tname = \"" + configName + "\";" + ProjectFileGenerator.NewLine);
							configSection.Append("\t\t};" + ProjectFileGenerator.NewLine);

							XcodeBuildConfig config = new(configName, extensionInfo.Name, null, null, null, null, configuration.BuildConfig);
							extensionInfo.AllConfigs.Add(configGuid, config);
						}

						extensionInfo.ConfigurationContents = configSection.ToString();
					}
				}
			}
		}

		private static void AppendGroup(XcodeFileGroup group, StringBuilder content)
		{
			if (!group.bIsReference)
			{
				content.Append(String.Format("\t\t{0} = {{{1}", group.GroupGuid, ProjectFileGenerator.NewLine));
				content.Append("\t\t\tisa = PBXGroup;" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\tchildren = (" + ProjectFileGenerator.NewLine);

				foreach (XcodeFileGroup childGroup in group.Children.Values)
				{
					content.Append(String.Format("\t\t\t\t{0} /* {1} */,{2}", childGroup.GroupGuid, childGroup.GroupName, ProjectFileGenerator.NewLine));
				}

				foreach (XcodeSourceFile file in group.Files)
				{
					content.Append(String.Format("\t\t\t\t{0} /* {1} */,{2}", file.FileRefGuid, file.Reference.GetFileName(), ProjectFileGenerator.NewLine));
				}

				content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\tname = \"" + group.GroupName + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\tpath = \"" + group.GroupPath + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\tsourceTree = \"<absolute>\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t};" + ProjectFileGenerator.NewLine);

				foreach (XcodeFileGroup childGroup in group.Children.Values)
				{
					AppendGroup(childGroup, content);
				}
			}
		}

		private static void AppendBuildFileSection(StringBuilder content, StringBuilder sectionContent)
		{
			content.Append("/* Begin PBXBuildFile section */" + ProjectFileGenerator.NewLine);
			content.Append(sectionContent);
			content.Append("/* End PBXBuildFile section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendFileReferenceSection(StringBuilder content, StringBuilder sectionContent)
		{
			content.Append("/* Begin PBXFileReference section */" + ProjectFileGenerator.NewLine);
			content.Append(sectionContent);
			content.Append("/* End PBXFileReference section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendSourcesBuildPhaseSection(StringBuilder content, StringBuilder sectionContent, string sourcesBuildPhaseGuid)
		{
			content.Append("/* Begin PBXSourcesBuildPhase section */" + ProjectFileGenerator.NewLine);
			content.Append(String.Format("\t\t{0} = {{{1}", sourcesBuildPhaseGuid, ProjectFileGenerator.NewLine));
			content.Append("\t\t\tisa = PBXSourcesBuildPhase;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildActionMask = 2147483647;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tfiles = (" + ProjectFileGenerator.NewLine);
			content.Append(sectionContent);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\trunOnlyForDeploymentPostprocessing = 0;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("/* End PBXSourcesBuildPhase section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static XcodeFileGroup? FindRootFileGroup(Dictionary<string, XcodeFileGroup> groupsDict)
		{
			foreach (XcodeFileGroup group in groupsDict.Values)
			{
				if (group.Children.Count > 1 || group.Files.Count > 0)
				{
					return group;
				}
				else
				{
					XcodeFileGroup? found = FindRootFileGroup(group.Children);
					if (found != null)
					{
						return found;
					}
				}
			}
			return null;
		}

		private static void AppendCopyExtensionsBuildPhaseSection(StringBuilder content, StringBuilder sectionContent, string copyFilesBuildPhaseGuid)
		{
			content.Append("/* Begin PBXCopyFilesBuildPhase section */" + ProjectFileGenerator.NewLine);
			content.Append(String.Format("\t{0} /* Embed App Extensions */ = {{{1}", copyFilesBuildPhaseGuid, ProjectFileGenerator.NewLine));
			content.Append("\t\tisa = PBXCopyFilesBuildPhase;" + ProjectFileGenerator.NewLine);
			content.Append("\t\tbuildActionMask = 2147483647;" + ProjectFileGenerator.NewLine);
			content.Append("\t\tdstPath = \"\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\tdstSubfolderSpec = 13;" + ProjectFileGenerator.NewLine);
			content.Append("\t\tfiles = (" + ProjectFileGenerator.NewLine);
			content.Append(sectionContent);
			content.Append("\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\tname = \"Embed App Extensions\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\trunOnlyForDeploymentPostprocessing = 0;" + ProjectFileGenerator.NewLine);
			content.Append("\t};" + ProjectFileGenerator.NewLine);
			content.Append("/* End PBXCopyFilesBuildPhase section */" + ProjectFileGenerator.NewLine);
		}

		private void AppendGroupSection(StringBuilder content, string mainGroupGuid, string productRefGroupGuid, string targetAppGuid, string targetName, List<XcodeExtensionInfo> allExtensions)
		{
			XcodeFileGroup? rootGroup = FindRootFileGroup(_groups);
			if (rootGroup == null)
			{
				return;
			}

			content.Append("/* Begin PBXGroup section */" + ProjectFileGenerator.NewLine);

			// Main group
			content.Append(String.Format("\t\t{0} = {{{1}", mainGroupGuid, ProjectFileGenerator.NewLine));
			content.Append("\t\t\tisa = PBXGroup;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tchildren = (" + ProjectFileGenerator.NewLine);

			foreach (XcodeFileGroup group in rootGroup.Children.Values)
			{
				content.Append(String.Format("\t\t\t\t{0} /* {1} */,{2}", group.GroupGuid, group.GroupName, ProjectFileGenerator.NewLine));
			}

			foreach (XcodeSourceFile file in rootGroup.Files)
			{
				content.Append(String.Format("\t\t\t\t{0} /* {1} */,{2}", file.FileRefGuid, file.Reference.GetFileName(), ProjectFileGenerator.NewLine));
			}

			content.Append(String.Format("\t\t\t\t{0} /* Products */,{1}", productRefGroupGuid, ProjectFileGenerator.NewLine));
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tsourceTree = \"<group>\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);

			// Sources groups
			foreach (XcodeFileGroup group in rootGroup.Children.Values)
			{
				AppendGroup(group, content);
			}

			// Products group
			content.Append(String.Format("\t\t{0} /* Products */ = {{{1}", productRefGroupGuid, ProjectFileGenerator.NewLine));
			content.Append("\t\t\tisa = PBXGroup;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tchildren = (" + ProjectFileGenerator.NewLine);
			content.Append(String.Format("\t\t\t\t{0} /* {1} */,{2}", targetAppGuid, targetName, ProjectFileGenerator.NewLine));
			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				content.Append(String.Format("\t\t\t\t{0} /* {1} */,{2}", ei.ProductGuid, ei.Name, ProjectFileGenerator.NewLine));
			}
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = Products;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tsourceTree = \"<group>\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);

			content.Append("/* End PBXGroup section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendLegacyTargetSection(StringBuilder content, string targetName, string targetGuid, string targetBuildConfigGuid, FileReference? uprojectPath)
		{
			string ueDir = ConvertPath(Path.GetFullPath(Directory.GetCurrentDirectory() + "../../.."));
			string buildToolPath = ueDir + "/Engine/Build/BatchFiles/Mac/XcodeBuild.sh";

			content.Append("/* Begin PBXLegacyTarget section */" + ProjectFileGenerator.NewLine);

			content.Append("\t\t" + targetGuid + " /* " + targetName + " */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = PBXLegacyTarget;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildArgumentsString = \"$(ACTION) $(UE_BUILD_TARGET_NAME) $(PLATFORM_NAME) $(UE_BUILD_TARGET_CONFIG)"
				+ (uprojectPath == null ? "" : " \\\"" + uprojectPath.FullName + "\\\"")
				+ "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildConfigurationList = " + targetBuildConfigGuid + " /* Build configuration list for PBXLegacyTarget \"" + targetName + "\" */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildPhases = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildToolPath = \"" + buildToolPath + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildWorkingDirectory = \"" + ueDir + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tdependencies = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tpassBuildSettingsInEnvironment = 1;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductName = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);

			content.Append("/* End PBXLegacyTarget section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendRunTargetSection(StringBuilder content, string targetName, string targetGuid, string targetBuildConfigGuid, string targetDependencyGuid,
				string targetAppGuid, string copyExtensionsBuildPhaseGuid, string shellScriptSectionGuid, List<XcodeExtensionInfo> allExtensions, bool bIsAppBundle)
		{
			List<string> dependencyGuids = [];
			// depends on the Run target if we want one
			if (!XcodeProjectFileGenerator.bGenerateRunOnlyProject)
			{
				dependencyGuids.Add(targetDependencyGuid);
			}
			// make sure extensions get built
			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				dependencyGuids.Add(ei.TargetDependencyGuid);
			}

			Dictionary<string, string> buildPhases = [];
			// add optional build phases
			if (!String.IsNullOrEmpty(copyExtensionsBuildPhaseGuid))
			{
				buildPhases.Add(copyExtensionsBuildPhaseGuid, "Embed App Extensions");
			}
			if (!String.IsNullOrEmpty(shellScriptSectionGuid))
			{
				buildPhases.Add(shellScriptSectionGuid, "Shell Script");
			}

			// use generica target section function for an application type
			AppendGenericTargetSection(content, targetName, targetGuid, bIsAppBundle ? "com.apple.product-type.application" : "com.apple.product-type.tool", targetBuildConfigGuid, targetAppGuid, dependencyGuids, buildPhases);
		}

		private static void AppendGenericTargetSection(StringBuilder content, string targetName, string targetGuid, string targetType, string targetBuildConfigGuid, string targetAppGuid, IEnumerable<string>? targetDependencyGuids, Dictionary<string, string> buildPhases)
		{
			content.Append("/* Begin PBXNativeTarget section */" + ProjectFileGenerator.NewLine);

			content.Append("\t\t" + targetGuid + " /* " + targetName + " */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = PBXNativeTarget;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildConfigurationList = " + targetBuildConfigGuid + " /* Build configuration list for PBXNativeTarget \"" + targetName + "\" */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildPhases = (" + ProjectFileGenerator.NewLine);
			if (buildPhases != null)
			{
				foreach (KeyValuePair<string, string> buildPhasePair in buildPhases)
				{
					content.Append("\t\t\t\t" + buildPhasePair.Key + " /* " + buildPhasePair.Value + " */, " + ProjectFileGenerator.NewLine);
				}
			}
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tdependencies = (" + ProjectFileGenerator.NewLine);
			if (targetDependencyGuids != null)
			{
				foreach (string dependencyGuid in targetDependencyGuids)
				{
					content.Append("\t\t\t\t" + dependencyGuid + " /* PBXTargetDependency */," + ProjectFileGenerator.NewLine);
				}
			}
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tpassBuildSettingsInEnvironment = 1;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductName = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductReference = \"" + targetAppGuid + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductType = \"" + targetType + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);

			content.Append("/* End PBXNativeTarget section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendIndexTargetSection(StringBuilder content, string targetName, string targetGuid, string targetBuildConfigGuid, string sourcesBuildPhaseGuid)
		{
			content.Append("/* Begin PBXNativeTarget section */" + ProjectFileGenerator.NewLine);

			content.Append("\t\t" + targetGuid + " /* " + targetName + " */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = PBXNativeTarget;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildConfigurationList = " + targetBuildConfigGuid + " /* Build configuration list for PBXNativeTarget \"" + targetName + "\" */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildPhases = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\t" + sourcesBuildPhaseGuid + " /* Sources */," + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tdependencies = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tpassBuildSettingsInEnvironment = 1;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductName = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductType = \"com.apple.product-type.library.static\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);

			content.Append("/* End PBXNativeTarget section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendShellScriptSection(StringBuilder content, string shellScriptGuid, FileReference? uprojectPath)
		{
			StringBuilder frameworkScript = new();

			if (uprojectPath != null)
			{

				// @todo: look also in Project/Build/Frameworks directory!
				ProjectDescriptor project = ProjectDescriptor.FromFile(uprojectPath);
				List<PluginInfo> availablePlugins = Plugins.ReadAvailablePlugins(Unreal.EngineDirectory, DirectoryReference.FromFile(uprojectPath), project.AdditionalPluginDirectories);

				// look in each plugin for frameworks
				// @todo: Cache this kind of things since every target will re-do this work!
				foreach (PluginInfo pi in availablePlugins)
				{
					if (!Plugins.IsPluginEnabledForTarget(pi, project, UnrealTargetPlatform.IOS, UnrealTargetConfiguration.Development, TargetRules.TargetType.Game))
					{
						continue;
					}

					// for now, we copy and code sign all *.framework.zip, even if the have no code (non-code frameworks are assumed to be *.embeddedframework.zip
					DirectoryReference frameworkDir = DirectoryReference.Combine(pi.Directory, "Source/Frameworks");
					if (!DirectoryReference.Exists(frameworkDir))
					{
						frameworkDir = DirectoryReference.Combine(pi.Directory, "Frameworks");
					}
					if (DirectoryReference.Exists(frameworkDir))
					{
						// look at each zip
						foreach (FileInfo fi in new System.IO.DirectoryInfo(frameworkDir.FullName).EnumerateFiles("*.framework.zip"))
						{
							//string Guid = XcodeProjectFileGenerator.MakeXcodeGuid();
							//string RefGuid = XcodeProjectFileGenerator.MakeXcodeGuid();

							// for FI of foo.framework.zip, this will give us foo.framework
							//string Framework = Path.GetFileNameWithoutExtension(FI.FullName);

							// unzip the framework right into the .app
							frameworkScript.AppendFormat("\\techo Unzipping {0}...\\n", fi.FullName);
							frameworkScript.AppendFormat("\\tunzip -o -q {0} -d ${{FRAMEWORK_DIR}} -x \\\"__MACOSX/*\\\" \\\"*/.DS_Store\\\"\\n", fi.FullName);
						}
					}
				}
			}

			string shellScript = "set -e\\n\\nIFS=$'\\\\n'\\n\\n" +
				"if [ $PLATFORM_NAME = iphoneos ] || [ $PLATFORM_NAME = tvos ]; then \\n" +
				"\\tFRAMEWORK_DIR=$TARGET_BUILD_DIR/$EXECUTABLE_FOLDER_PATH/Frameworks\\n" +
				frameworkScript.ToString() +
				// and now code sign anything that has been unzipped above
				"\\tfor FRAMEWORK in ${FRAMEWORK_DIR}/*.framework; do\\n" +
					"\\t\\t[ -d \\\"${FRAMEWORK}\\\" ] || continue\\n" +
					"\\t\\techo Codesigning ${FRAMEWORK}\\n" +
					"\\t\\tcodesign --force --sign ${EXPANDED_CODE_SIGN_IDENTITY} --generate-entitlement-der --verbose --preserve-metadata=identifier,entitlements,flags --timestamp=none \\\"${FRAMEWORK}\\\"\\n" +
				"\\tdone\\n" +
				"fi\\n";

			content.Append("/* Begin PBXShellScriptBuildPhase section */" + ProjectFileGenerator.NewLine);
			content.Append(String.Format("\t\t{0} /* Sign Frameworks */ = {{" + ProjectFileGenerator.NewLine, shellScriptGuid));
			content.Append("\t\t\tisa = PBXShellScriptBuildPhase;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildActionMask = 2147483647;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tfiles = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tinputPaths = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\toutputPaths = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\t/dev/null" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"Sign Manual Frameworks\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\trunOnlyForDeploymentPostprocessing = 0;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tshellPath = /bin/sh;" + ProjectFileGenerator.NewLine);
			content.Append(String.Format("\t\t\tshellScript = \"{0}\";" + ProjectFileGenerator.NewLine, shellScript));
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("/* End PBXShellScriptBuildPhase section */" + ProjectFileGenerator.NewLine);
		}

		private static void AppendExtensionTargetSections(StringBuilder projectFileContent, List<XcodeExtensionInfo> allExtensions)
		{
			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				Dictionary<string, string> buildPhases = [];
				buildPhases.Add(ei.ResourceBuildPhaseGuid, "Resources");

				AppendGenericTargetSection(projectFileContent, ei.Name, ei.TargetGuid, "com.apple.product-type.app-extension.messages-sticker-pack", ei.ConfigListGuid, ei.ProductGuid, null, buildPhases);
			}
		}

		private static void AppendProjectSection(StringBuilder content, string targetName, string targetGuid, string buildTargetName, string buildTargetGuid, string indexTargetName, string indexTargetGuid, string mainGroupGuid, string productRefGroupGuid, string projectGuid, string projectBuildConfigGuid, FileReference? projectFile, List<XcodeExtensionInfo> allExtensions)
		{
			content.Append("/* Begin PBXProject section */" + ProjectFileGenerator.NewLine);

			content.Append("\t\t" + projectGuid + " /* Project object */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = PBXProject;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tattributes = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tLastUpgradeCheck = 2000;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tORGANIZATIONNAME = \"Epic Games, Inc.\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tTargetAttributes = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\t\t" + targetGuid + " = {" + ProjectFileGenerator.NewLine);

			bool bAutomaticSigning = false;
			if (InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.IOS, EProjectType.Code))
			{
				IOSPlatform iosPlatform = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.IOS));
				IOSProjectSettings projectSettings = iosPlatform.ReadProjectSettings(projectFile);
				bAutomaticSigning = projectSettings.bAutomaticSigning;
			}

			if (InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.TVOS, EProjectType.Code))
			{
				TVOSPlatform tvosPlatform = ((TVOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.TVOS));
				TVOSProjectSettings projectSettings = tvosPlatform.ReadProjectSettings(projectFile);
				//TVOSProvisioningData ProvisioningData = TVOSPlatform.ReadProvisioningData(ProjectSettings, bForDistribution);
				bAutomaticSigning = projectSettings.bAutomaticSigning;
			}

			if (bAutomaticSigning)
			{
				content.Append("\t\t\t\t\t\tProvisioningStyle = Automatic;" + ProjectFileGenerator.NewLine);
			}
			else
			{
				content.Append("\t\t\t\t\t\tProvisioningStyle = Manual;" + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildConfigurationList = " + projectBuildConfigGuid + " /* Build configuration list for PBXProject \"" + targetName + "\" */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tcompatibilityVersion = \"Xcode 8.0\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tdevelopmentRegion = English;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\thasScannedForEncodings = 0;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tknownRegions = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\ten" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tmainGroup = " + mainGroupGuid + ";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproductRefGroup = " + productRefGroupGuid + ";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tprojectDirPath = \"\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tprojectRoot = \"\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\ttargets = (" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t" + targetGuid + " /* " + targetName + " */," + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t" + buildTargetGuid + " /* " + buildTargetName + " */," + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t" + indexTargetGuid + " /* " + indexTargetName + " */," + ProjectFileGenerator.NewLine);
			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				content.Append("\t\t\t" + ei.TargetGuid + " /* " + ei.Name + " */," + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);

			content.Append("/* End PBXProject section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendContainerItemProxySection(StringBuilder content, string targetName, string targetGuid, string targetProxyGuid, string projectGuid)
		{
			content.Append("/* Begin PBXContainerItemProxy section */" + ProjectFileGenerator.NewLine);
			content.Append("\t\t" + targetProxyGuid + " /* PBXContainerItemProxy */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = PBXContainerItemProxy;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tcontainerPortal = " + projectGuid + " /* Project object */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tproxyType = 1;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tremoteGlobalIDString = " + targetGuid + ";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tremoteInfo = \"" + targetName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("/* End PBXContainerItemProxy section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendTargetDependencySection(StringBuilder content, string targetName, string targetGuid, string targetDependencyGuid, string targetProxyGuid)
		{
			content.Append("/* Begin PBXTargetDependency section */" + ProjectFileGenerator.NewLine);
			content.Append("\t\t" + targetDependencyGuid + " /* PBXTargetDependency */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = PBXTargetDependency;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\ttarget = " + targetGuid + " /* " + targetName + " */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\ttargetProxy = " + targetProxyGuid + " /* PBXContainerItemProxy */;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("/* End PBXTargetDependency section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private void AppendProjectBuildConfiguration(StringBuilder content, string configName, string configGuid)
		{
			content.Append("\t\t" + configGuid + " /* \"" + configName + "\" */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = XCBuildConfiguration;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildSettings = {" + ProjectFileGenerator.NewLine);

			content.Append("\t\t\t\tGCC_PREPROCESSOR_DEFINITIONS = (" + ProjectFileGenerator.NewLine);
			foreach (string definition in IntelliSensePreprocessorDefinitions)
			{
				content.Append("\t\t\t\t\t\"" + definition.Replace("\"", "", StringComparison.Ordinal).Replace("\\", "", StringComparison.Ordinal) + "\"," + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\t\t\"__INTELLISENSE__\"," + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\t\t\"MONOLITHIC_BUILD=1\"," + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\t);" + ProjectFileGenerator.NewLine);

			content.Append("\t\t\t\tHEADER_SEARCH_PATHS = (" + ProjectFileGenerator.NewLine);
			foreach (string searchPath in IntelliSenseSystemIncludeSearchPaths)
			{
				string path = searchPath.Contains(' ', StringComparison.Ordinal) ? "\\\"" + searchPath + "\\\"" : searchPath;
				content.Append("\t\t\t\t\t\"" + path + "\"," + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\t);" + ProjectFileGenerator.NewLine);

			content.Append("\t\t\t\tUSER_HEADER_SEARCH_PATHS = (" + ProjectFileGenerator.NewLine);
			foreach (string searchPath in IntelliSenseIncludeSearchPaths)
			{
				string path = searchPath.Contains(' ', StringComparison.Ordinal) ? "\\\"" + searchPath + "\\\"" : searchPath;
				content.Append("\t\t\t\t\t\"" + path + "\"," + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tONLY_ACTIVE_ARCH = YES;" + ProjectFileGenerator.NewLine);
			if (configName == "Debug")
			{
				content.Append("\t\t\t\tENABLE_TESTABILITY = YES;" + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\tALWAYS_SEARCH_USER_PATHS = NO;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tCLANG_CXX_LANGUAGE_STANDARD = \"c++14\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tGCC_ENABLE_CPP_RTTI = NO;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tGCC_WARN_CHECK_SWITCH_STATEMENTS = NO;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tUSE_HEADERMAP = NO;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"" + configName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
		}

		// cache for the below function
		readonly Dictionary<string, UnrealArchitectures> _cachedMacProjectArcitectures = [];

		/// <summary>
		/// Returns the Mac architectures that should be configured for the provided target. If the target has a project we'll adhere
		/// to whether it's set as Intel/Universal/Apple unless the type is denied (pretty much just Editor)
		/// 
		/// If the target has no project we'll support allow-listed targets for installed builds and all non-editor architectures 
		/// for source builds. Not all programs are going to compile for Apple Silicon, but being able to build and fail is useful...
		/// </summary>
		/// <param name="config">Build config for the target we're generating</param>
		/// <param name="inProjectFile">Path to the project file, or null if the target has no project</param>
		/// <returns></returns>
		UnrealArchitectures GetSupportedMacArchitectures(XcodeBuildConfig config, FileReference? inProjectFile)
		{
			// All architectures supported
			UnrealArchitectures allArchitectures = new([UnrealArch.Arm64, UnrealArch.X64]);

			// Add a way on the command line of forcing a project file with all architectures (there isn't a good way to let this be
			// set and checked where we can access it).
			bool forceAllArchitectures = Environment.GetCommandLineArgs().Contains("AllArchitectures", StringComparer.OrdinalIgnoreCase);

			if (forceAllArchitectures)
			{
				return allArchitectures;
			}

			string targetName = config.BuildTarget;

			// First time seeing this target?
			if (!_cachedMacProjectArcitectures.ContainsKey(targetName))
			{
				_cachedMacProjectArcitectures[targetName] = UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.Mac).ProjectSupportedArchitectures(inProjectFile, targetName);
			}

			return _cachedMacProjectArcitectures[targetName];
		}

		private void AppendPlatformConfiguration(StringBuilder content, XcodeBuildConfig config, string targetName, FileReference? projectFile, bool bSupportMac, bool bSupportIOS, bool bSupportTVOS, out string? iosRunTimeVersion, out string? tvosRunTimeVersion, string binariesSubDir = "/Payload")
		{
			FileReference macExecutablePath = config.MacExecutablePath!;

			string ueDir = ConvertPath(Path.GetFullPath(Directory.GetCurrentDirectory() + "../../.."));
			string macExecutableDir = bSupportMac ? ConvertPath(macExecutablePath.Directory.FullName) : "";
			string macExecutableFileName = bSupportMac ? macExecutablePath.GetFileName() : "";

			// Get Mac architectures supported by this project
			UnrealArchitectures supportedMacArchitectures = GetSupportedMacArchitectures(config, projectFile);

			iosRunTimeVersion = null;
			tvosRunTimeVersion = null;

			bool bIsUnrealGame = targetName.Equals("UnrealGame", StringComparison.OrdinalIgnoreCase);
			bool bIsUnrealClient = targetName.Equals("UnrealClient", StringComparison.OrdinalIgnoreCase);
			DirectoryReference? gameDir = projectFile?.Directory;
			string? gamePath = gameDir != null ? ConvertPath(gameDir.FullName) : null;

			string? iosRunTimeDevices = null;
			string? tvosRunTimeDevices = null;
			string supportedPlatforms = bSupportMac ? "macosx" : "";

			bool bAutomaticSigning = false;
			string? uuidIOS = "";
			string? uuidTVOS = "";
			string? teamIOS = "";
			string? teamTVOS = "";
			string? iosCert = "iPhone Developer";
			string? tvosCert = "iPhone Developer";
			string iosBundle = "";
			string tvosBundle = "";
			if (bSupportIOS && InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.IOS, EProjectType.Code))
			{
				IOSPlatform iosPlatform = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.IOS));
				IOSProjectSettings projectSettings = iosPlatform.ReadProjectSettings(projectFile);
				IOSProvisioningData provisioningData = iosPlatform.ReadProvisioningData(projectSettings, _bForDistribution);
				iosRunTimeVersion = projectSettings.RuntimeVersion;
				iosRunTimeDevices = projectSettings.RuntimeDevices;
				supportedPlatforms += " iphoneos";
				bAutomaticSigning = projectSettings.bAutomaticSigning;
				if (!bAutomaticSigning)
				{
					uuidIOS = provisioningData.MobileProvisionUUID;
					iosCert = provisioningData.SigningCertificate;
				}
				teamIOS = provisioningData.TeamUUID;
				iosBundle = projectSettings.BundleIdentifier;
			}

			if (bSupportTVOS && InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.TVOS, EProjectType.Code))
			{
				TVOSPlatform tvosPlatform = ((TVOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.TVOS));
				TVOSProjectSettings projectSettings = tvosPlatform.ReadProjectSettings(projectFile);
				TVOSProvisioningData provisioningData = tvosPlatform.ReadProvisioningData(projectSettings, _bForDistribution);
				tvosRunTimeVersion = projectSettings.RuntimeVersion;
				tvosRunTimeDevices = projectSettings.RuntimeDevices;
				supportedPlatforms += " appletvos";
				if (!bAutomaticSigning)
				{
					uuidTVOS = provisioningData.MobileProvisionUUID;
					tvosCert = provisioningData.SigningCertificate;
				}
				teamTVOS = provisioningData.TeamUUID;
				tvosBundle = projectSettings.BundleIdentifier;
			}

			content.Append("\t\t\t\tSUPPORTED_PLATFORMS = \"" + supportedPlatforms.Trim() + "\";" + ProjectFileGenerator.NewLine);
			if (bAutomaticSigning)
			{
				content.Append("\t\t\t\tCODE_SIGN_STYLE = Automatic;" + ProjectFileGenerator.NewLine);
			}
			if (iosRunTimeVersion != null)
			{
				content.Append("\t\t\t\t\"VALID_ARCHS[sdk=iphoneos*]\" = \"" + String.Join(" ", _supportedIOSArchitectures) + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\tIPHONEOS_DEPLOYMENT_TARGET = " + iosRunTimeVersion + ";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\t\"PRODUCT_NAME[sdk=iphoneos*]\" = \"" + targetName + "\";" + ProjectFileGenerator.NewLine); // @todo: change to Path.GetFileName(Config.IOSExecutablePath) when we stop using payload
				content.Append("\t\t\t\t\"TARGETED_DEVICE_FAMILY[sdk=iphoneos*]\" = \"" + iosRunTimeDevices + "\";" + ProjectFileGenerator.NewLine);
				if (!String.IsNullOrEmpty(teamIOS))
				{
					content.Append("\t\t\t\t\"DEVELOPMENT_TEAM[sdk=iphoneos*]\" = " + teamIOS + ";" + ProjectFileGenerator.NewLine);
				}
				content.Append("\t\t\t\t\"CODE_SIGN_IDENTITY[sdk=iphoneos*]\" = \"" + iosCert + "\";" + ProjectFileGenerator.NewLine);
				if (!bAutomaticSigning && !String.IsNullOrEmpty(uuidIOS))
				{
					content.Append("\t\t\t\t\"PROVISIONING_PROFILE_SPECIFIER[sdk=iphoneos*]\" = \"" + uuidIOS + "\";" + ProjectFileGenerator.NewLine);
				}
				if (projectFile != null)
				{
					content.Append("\t\t\t\t\"PRODUCT_BUNDLE_IDENTIFIER[sdk=iphoneos*]\" = " + iosBundle + ";" + ProjectFileGenerator.NewLine);
				}
			}
			if (tvosRunTimeVersion != null)
			{
				content.Append("\t\t\t\t\"VALID_ARCHS[sdk=appletvos*]\" = \"" + String.Join(" ", _supportedIOSArchitectures) + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\tTVOS_DEPLOYMENT_TARGET = " + tvosRunTimeVersion + ";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\t\"PRODUCT_NAME[sdk=appletvos*]\" = \"" + targetName + "\";" + ProjectFileGenerator.NewLine); // @todo: change to Path.GetFileName(Config.TVOSExecutablePath) when we stop using payload
				content.Append("\t\t\t\t\"TARGETED_DEVICE_FAMILY[sdk=appletvos*]\" = \"" + tvosRunTimeDevices + "\";" + ProjectFileGenerator.NewLine);
				if (!String.IsNullOrEmpty(teamTVOS))
				{
					content.Append("\t\t\t\t\"DEVELOPMENT_TEAM[sdk=appletvos*]\" = " + teamTVOS + ";" + ProjectFileGenerator.NewLine);
				}
				content.Append("\t\t\t\t\"CODE_SIGN_IDENTITY[sdk=appletvos*]\" = \"" + tvosCert + "\";" + ProjectFileGenerator.NewLine);
				if (!bAutomaticSigning && !String.IsNullOrEmpty(uuidTVOS))
				{
					content.Append("\t\t\t\t\"PROVISIONING_PROFILE_SPECIFIER[sdk=appletvos*]\" = \"" + uuidTVOS + "\";" + ProjectFileGenerator.NewLine);
				}
				if (projectFile != null)
				{
					content.Append("\t\t\t\t\"PRODUCT_BUNDLE_IDENTIFIER[sdk=appletvos*]\" = " + tvosBundle + ";" + ProjectFileGenerator.NewLine);
				}
			}
			if (bSupportMac)
			{
				content.Append("\t\t\t\t\"VALID_ARCHS[sdk=macosx*]\" = \"" + String.Join(" ", supportedMacArchitectures.Architectures.Select(x => x.AppleName)) + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\t\"PRODUCT_NAME[sdk=macosx*]\" = \"" + macExecutableFileName + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\t\"CONFIGURATION_BUILD_DIR[sdk=macosx*]\" = \"" + macExecutableDir + "\";" + ProjectFileGenerator.NewLine);

				// MacToolchain uses the IOS bundle identifier
				ConfigHierarchy iosIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectFile?.Directory, UnrealTargetPlatform.IOS);
				string iosBundleIdentifier;
				iosIni.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier", out iosBundleIdentifier!);

				// we are going to load/sign the UnrealEditor.app when doing modular editor builds, so reuse the shared identifier
				bool bBuildingEditor = config.ProjectTarget!.TargetRules!.Type == TargetType.Editor && config.ProjectTarget!.TargetRules!.LinkType == TargetLinkType.Modular;
				string macBundleIdentifier = bBuildingEditor ? ("com.epicgames.UnrealEditor") : (iosBundleIdentifier.Replace("[PROJECT_NAME]", targetName, StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal));
				// Xcode 14 wants this to match what is in the final plist
				content.Append("\t\t\t\t\"PRODUCT_BUNDLE_IDENTIFIER[sdk=macosx*]\" = " + macBundleIdentifier + ";" + ProjectFileGenerator.NewLine);
			}

			if (iosRunTimeVersion != null)
			{
				content.Append("\t\t\t\t\"CONFIGURATION_BUILD_DIR[sdk=iphoneos*]\" = \"" + config.IOSExecutablePath!.Directory!.FullName + binariesSubDir + "\";" + ProjectFileGenerator.NewLine);
			}
			if (tvosRunTimeVersion != null)
			{
				content.Append("\t\t\t\t\"CONFIGURATION_BUILD_DIR[sdk=appletvos*]\" = \"" + config.TVOSExecutablePath!.Directory!.FullName + binariesSubDir + "\";" + ProjectFileGenerator.NewLine);
			}
		}

		private void AppendNativeTargetBuildConfiguration(StringBuilder content, XcodeBuildConfig config, string configGuid, FileReference? projectFile, ILogger logger)
		{
			bool bMacOnly = true;
			if (config.ProjectTarget!.TargetRules != null)
			{
				if (XcodeProjectFileGenerator.XcodePlatforms.Contains(UnrealTargetPlatform.IOS) && config.ProjectTarget.SupportedPlatforms.Contains(UnrealTargetPlatform.IOS))
				{
					bMacOnly = false;
				}
				if (XcodeProjectFileGenerator.XcodePlatforms.Contains(UnrealTargetPlatform.TVOS) && config.ProjectTarget.SupportedPlatforms.Contains(UnrealTargetPlatform.TVOS))
				{
					bMacOnly = false;
				}
			}

			content.Append("\t\t" + configGuid + " /* \"" + config.DisplayName + "\" */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = XCBuildConfiguration;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildSettings = {" + ProjectFileGenerator.NewLine);

			string ueDir = ConvertPath(Path.GetFullPath(Directory.GetCurrentDirectory() + "../../.."));
			//string MacExecutableDir = ConvertPath(Config.MacExecutablePath.Directory.FullName);
			string macExecutableFileName = config.MacExecutablePath!.GetFileName();

			string? iosRunTimeVersion, tvosRunTimeVersion;
			AppendPlatformConfiguration(content, config, config.BuildTarget, projectFile, true, !bMacOnly, !bMacOnly, out iosRunTimeVersion, out tvosRunTimeVersion);

			bool bIsUnrealGame = config.BuildTarget.Equals("UnrealGame", StringComparison.OrdinalIgnoreCase);
			bool bIsUnrealClient = config.BuildTarget.Equals("UnrealClient", StringComparison.OrdinalIgnoreCase);

			DirectoryReference? gameDir = projectFile?.Directory;
			string? gamePath = gameDir != null ? ConvertPath(gameDir.FullName) : null;

			string iosInfoPlistPath;
			string tvosInfoPlistPath;
			string macInfoPlistPath;
			string? iosEntitlementPath = null;
			string? tvosEntitlementPath = null;
			if (bIsUnrealGame)
			{
				iosInfoPlistPath = ueDir + "/Engine/Intermediate/IOS/" + config.BuildTarget + "-Info.plist";
				tvosInfoPlistPath = ueDir + "/Engine/Intermediate/TVOS/" + config.BuildTarget + "-Info.plist";
				macInfoPlistPath = ueDir + "/Engine/Intermediate/Mac/" + macExecutableFileName + "-Info.plist";
				iosEntitlementPath = "";
				tvosEntitlementPath = "";
			}
			else if (bIsUnrealClient)
			{
				iosInfoPlistPath = ueDir + "/Engine/Intermediate/IOS/UnrealGame-Info.plist";
				tvosInfoPlistPath = ueDir + "/Engine/Intermediate/TVOS/UnrealGame-Info.plist";
				macInfoPlistPath = ueDir + "/Engine/Intermediate/Mac/" + macExecutableFileName + "-Info.plist";
				iosEntitlementPath = "";
				tvosEntitlementPath = "";
			}
			else if (projectFile != null)
			{
				iosInfoPlistPath = gamePath + "/Intermediate/IOS/" + config.BuildTarget + "-Info.plist";
				tvosInfoPlistPath = gamePath + "/Intermediate/TVOS/" + config.BuildTarget + "-Info.plist";
				macInfoPlistPath = gamePath + "/Intermediate/Mac/" + macExecutableFileName + "-Info.plist";
				iosEntitlementPath = gamePath + "/Intermediate/IOS/" + config.BuildTarget + ".entitlements";
				tvosEntitlementPath = gamePath + "/Intermediate/TVOS/" + config.BuildTarget + ".entitlements";
			}
			else
			{
				if (gamePath == null)
				{
					iosInfoPlistPath = ueDir + "/Engine/Intermediate/IOS/" + config.BuildTarget + "-Info.plist";
					tvosInfoPlistPath = ueDir + "/Engine/Intermediate/TVOS/" + config.BuildTarget + "-Info.plist";
					macInfoPlistPath = ueDir + "/Engine/Intermediate/Mac/" + macExecutableFileName + "-Info.plist";
				}
				else
				{
					iosInfoPlistPath = gamePath + "/Intermediate/IOS/" + config.BuildTarget + "-Info.plist";
					tvosInfoPlistPath = gamePath + "/Intermediate/TVOS/" + config.BuildTarget + "-Info.plist";
					macInfoPlistPath = gamePath + "/Intermediate/Mac/" + macExecutableFileName + "-Info.plist";
				}
			}

			if (XcodeProjectFileGenerator.bGenerateRunOnlyProject)
			{
				if (XcodeProjectFileGenerator.XcodePlatforms.Contains(UnrealTargetPlatform.IOS))
				{
					content.Append("\t\t\t\tINFOPLIST_FILE = \"" + iosInfoPlistPath + "\";" + ProjectFileGenerator.NewLine);
					content.Append("\t\t\t\tCODE_SIGN_ENTITLEMENTS = \"" + iosEntitlementPath + "\";" + ProjectFileGenerator.NewLine);
				}
				else
				{
					content.Append("\t\t\t\tINFOPLIST_FILE = \"" + tvosInfoPlistPath + "\";" + ProjectFileGenerator.NewLine);
					content.Append("\t\t\t\tCODE_SIGN_ENTITLEMENTS = \"" + tvosEntitlementPath + "\";" + ProjectFileGenerator.NewLine);
				}
			}
			else
			{
				content.Append("\t\t\t\t\"INFOPLIST_FILE[sdk=macosx*]\" = \"" + macInfoPlistPath + "\";" + ProjectFileGenerator.NewLine);
				if (iosRunTimeVersion != null)
				{
					content.Append("\t\t\t\t\"INFOPLIST_FILE[sdk=iphoneos*]\" = \"" + iosInfoPlistPath + "\";" + ProjectFileGenerator.NewLine);
					content.Append("\t\t\t\t\"CODE_SIGN_ENTITLEMENTS[sdk=iphoneos*]\" = \"" + iosEntitlementPath + "\";" + ProjectFileGenerator.NewLine);
				}
				if (tvosRunTimeVersion != null)
				{
					content.Append("\t\t\t\t\"INFOPLIST_FILE[sdk=appletvos*]\" = \"" + tvosInfoPlistPath + "\";" + ProjectFileGenerator.NewLine);
					content.Append("\t\t\t\t\"CODE_SIGN_ENTITLEMENTS[sdk=appletvos*]\" = \"" + tvosEntitlementPath + "\";" + ProjectFileGenerator.NewLine);
				}
			}

			// Prepare a temp Info.plist file so Xcode has some basic info about the target immediately after opening the project.
			// This is needed for the target to pass the settings validation before code signing. UBT will overwrite this plist file later, with proper contents.
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				bool bCreateMacInfoPlist = !File.Exists(macInfoPlistPath);
				bool bCreateIOSInfoPlist = !File.Exists(iosInfoPlistPath) && iosRunTimeVersion != null;
				bool bCreateTVOSInfoPlist = !File.Exists(tvosInfoPlistPath) && tvosRunTimeVersion != null;
				if (bCreateMacInfoPlist || bCreateIOSInfoPlist || bCreateTVOSInfoPlist)
				{
					DirectoryReference? projectPath = gameDir;
					DirectoryReference engineDir = DirectoryReference.Combine(new DirectoryReference(ueDir), "Engine");
					string gameName = config.BuildTarget;
					bool bIsClient = false;
					if (projectPath == null)
					{
						projectPath = engineDir;
					}
					if (bIsUnrealGame)
					{
						projectPath = engineDir;
						gameName = "UnrealGame";
						bIsClient = (_appName == "UnrealClient");
					}

					if (bCreateMacInfoPlist)
					{
						Directory.CreateDirectory(Path.GetDirectoryName(macInfoPlistPath)!);
						UEDeployMac.GeneratePList(projectPath.FullName, bIsUnrealGame, gameName, config.BuildTarget, engineDir.FullName, macExecutableFileName, config.ProjectTarget!.TargetRules!.Type);
					}
					if (bCreateIOSInfoPlist)
					{
						// get the receipt
						FileReference receiptFilename;
						UnrealArchitectures architectures = UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.IOS).ActiveArchitectures(projectFile, gameName);
						if (bIsUnrealGame)
						{
							receiptFilename = TargetReceipt.GetDefaultPath(Unreal.EngineDirectory, "UnrealGame", UnrealTargetPlatform.IOS, config.BuildConfig, architectures);
						}
						else
						{
							receiptFilename = TargetReceipt.GetDefaultPath(projectPath, gameName, UnrealTargetPlatform.IOS, config.BuildConfig, architectures);
						}
						Directory.CreateDirectory(Path.GetDirectoryName(iosInfoPlistPath)!);
						TargetReceipt? receipt;
						TargetReceipt.TryRead(receiptFilename, out receipt);
						bool bBuildAsFramework = UEDeployIOS.GetCompileAsDll(receipt);
						UEDeployIOS.GenerateIOSPList(projectFile, config.BuildConfig, projectPath.FullName, bIsUnrealGame, gameName, bIsClient, config.BuildTarget, engineDir.FullName, projectPath + "/Binaries/IOS/Payload", null, _bundleIdentifier, bBuildAsFramework, logger);
					}
					if (bCreateTVOSInfoPlist)
					{
						Directory.CreateDirectory(Path.GetDirectoryName(tvosInfoPlistPath)!);
						AppleOnWindowsAppMaker.GenerateTVOSPList(projectPath.FullName, bIsUnrealGame, gameName, bIsClient, config.BuildTarget, engineDir.FullName, projectPath + "/Binaries/TVOS/Payload", _bundleIdentifier);
					}
				}
			}

			// #jira UE-143619: Pre Monterey macOS requires this option for a packaged app to run on iOS15 due to new code signature format. Could be removed once Monterey is minimum OS.
			content.Append("\t\t\t\tOTHER_CODE_SIGN_FLAGS = \"--generate-entitlement-der --deep\";" + ProjectFileGenerator.NewLine);

			content.Append("\t\t\t\tMACOSX_DEPLOYMENT_TARGET = " + MacToolChainSettings.MinMacDeploymentVersion(config.ProjectTarget!.TargetRules!.Type) + ";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tINFOPLIST_OUTPUT_FORMAT = xml;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tCOMBINE_HIDPI_IMAGES = YES;" + ProjectFileGenerator.NewLine);

			//#jira UE-50382 Xcode Address Sanitizer feature does not work on iOS
			// address sanitizer dylib loader depends on the SDKROOT parameter. For macosx or default (missing, translated as macosx), the path is incorrect for iphone/appletv
			if (XcodeProjectFileGenerator.bGenerateRunOnlyProject)
			{
				if (XcodeProjectFileGenerator.XcodePlatforms.Contains(UnrealTargetPlatform.IOS))
				{
					content.Append("\t\t\t\tSDKROOT = iphoneos;" + ProjectFileGenerator.NewLine);
				}
				else
				{
					content.Append("\t\t\t\tSDKROOT = appletvos;" + ProjectFileGenerator.NewLine);
				}
			}
			else
			{
				content.Append("\t\t\t\tSDKROOT = macosx;" + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\tGCC_PRECOMPILE_PREFIX_HEADER = YES;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tGCC_PREFIX_HEADER = \"" + ueDir + "/Engine/Source/Editor/UnrealEd/Public/UnrealEd.h\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"" + config.DisplayName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
		}

		private void AppendLegacyTargetBuildConfiguration(StringBuilder content, XcodeBuildConfig config, string configGuid)
		{
			bool bMacOnly = true;
			if (config.ProjectTarget!.TargetRules != null)
			{
				if (XcodeProjectFileGenerator.XcodePlatforms.Contains(UnrealTargetPlatform.IOS) && config.ProjectTarget.SupportedPlatforms.Contains(UnrealTargetPlatform.IOS))
				{
					bMacOnly = false;
				}
				if (XcodeProjectFileGenerator.XcodePlatforms.Contains(UnrealTargetPlatform.TVOS) && config.ProjectTarget.SupportedPlatforms.Contains(UnrealTargetPlatform.TVOS))
				{
					bMacOnly = false;
				}
			}

			// Get Mac architectures supported by this project
			UnrealArchitectures supportedMacArchitectures = GetSupportedMacArchitectures(config, ProjectFilePath);

			content.Append("\t\t" + configGuid + " /* \"" + config.DisplayName + "\" */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = XCBuildConfiguration;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildSettings = {" + ProjectFileGenerator.NewLine);
			if (bMacOnly)
			{
				content.Append("\t\t\t\tVALID_ARCHS = \"" + String.Join(" ", supportedMacArchitectures.Architectures.Select(x => x.AppleName)) + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\tSUPPORTED_PLATFORMS = \"macosx\";" + ProjectFileGenerator.NewLine);
			}
			else
			{
				IEnumerable<UnrealArch> validArchs = supportedMacArchitectures.Architectures;
				string supportedPlatforms = "macosx";
				if (InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.IOS, EProjectType.Code))
				{
					validArchs = validArchs.Union(_supportedIOSArchitectures);
					supportedPlatforms += " iphoneos";
				}
				if (InstalledPlatformInfo.IsValidPlatform(UnrealTargetPlatform.TVOS, EProjectType.Code))
				{
					validArchs = validArchs.Union(_supportedIOSArchitectures);
					supportedPlatforms += " appletvos";
				}
				content.Append("\t\t\t\tVALID_ARCHS = \"" + String.Join(" ", validArchs.Select(x => x.AppleName)) + "\";" + ProjectFileGenerator.NewLine);
				content.Append("\t\t\t\tSUPPORTED_PLATFORMS = \"" + supportedPlatforms + "\";" + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t\tGCC_PREPROCESSOR_DEFINITIONS = ();" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tHEADER_SEARCH_PATHS = ();" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tUSER_HEADER_SEARCH_PATHS = ();" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tUE_BUILD_TARGET_NAME = \"" + config.BuildTarget + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t\tUE_BUILD_TARGET_CONFIG = \"" + config.BuildConfig + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t};" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tname = \"" + config.DisplayName + "\";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
		}

		private void AppendXCBuildConfigurationSection(StringBuilder content, Dictionary<string, XcodeBuildConfig> projectBuildConfigs, Dictionary<string, XcodeBuildConfig> targetBuildConfigs,
				Dictionary<string, XcodeBuildConfig> buildTargetBuildConfigs, Dictionary<string, XcodeBuildConfig> indexTargetBuildConfigs, FileReference? gameProjectPath,
				List<XcodeExtensionInfo> allExtensions, ILogger logger)
		{
			content.Append("/* Begin XCBuildConfiguration section */" + ProjectFileGenerator.NewLine);

			foreach (KeyValuePair<string, XcodeBuildConfig> config in projectBuildConfigs)
			{
				AppendProjectBuildConfiguration(content, config.Value.DisplayName, config.Key);
			}

			foreach (KeyValuePair<string, XcodeBuildConfig> config in targetBuildConfigs)
			{
				AppendNativeTargetBuildConfiguration(content, config.Value, config.Key, gameProjectPath, logger);
			}

			foreach (KeyValuePair<string, XcodeBuildConfig> config in buildTargetBuildConfigs)
			{
				AppendLegacyTargetBuildConfiguration(content, config.Value, config.Key);
			}

			foreach (KeyValuePair<string, XcodeBuildConfig> config in indexTargetBuildConfigs)
			{
				AppendNativeTargetBuildConfiguration(content, config.Value, config.Key, gameProjectPath, logger);
			}

			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				content.Append(ei.ConfigurationContents);
			}

			content.Append("/* End XCBuildConfiguration section */" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);
		}

		private static void AppendXCConfigurationList(StringBuilder content, string typeName, string targetName, string configListGuid, Dictionary<string, XcodeBuildConfig> buildConfigs, string Default = "Development")
		{
			content.Append("\t\t" + configListGuid + " /* Build configuration list for " + typeName + " \"" + targetName + "\" */ = {" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tisa = XCConfigurationList;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tbuildConfigurations = (" + ProjectFileGenerator.NewLine);
			foreach (KeyValuePair<string, XcodeBuildConfig> config in buildConfigs)
			{
				content.Append("\t\t\t\t" + config.Key + " /* \"" + config.Value.DisplayName + "\" */," + ProjectFileGenerator.NewLine);
			}
			content.Append("\t\t\t);" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tdefaultConfigurationIsVisible = 0;" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\tdefaultConfigurationName = " + Default + ";" + ProjectFileGenerator.NewLine);
			content.Append("\t\t};" + ProjectFileGenerator.NewLine);
		}

		private static void AppendXCConfigurationListSection(StringBuilder content, string targetName, string buildTargetName, string indexTargetName, string projectConfigListGuid,
			Dictionary<string, XcodeBuildConfig> projectBuildConfigs, string targetConfigListGuid, Dictionary<string, XcodeBuildConfig> targetBuildConfigs,
			string buildTargetConfigListGuid, Dictionary<string, XcodeBuildConfig> buildTargetBuildConfigs,
			string indexTargetConfigListGuid, Dictionary<string, XcodeBuildConfig> indexTargetBuildConfigs,
			List<XcodeExtensionInfo> allExtensions)
		{
			content.Append("/* Begin XCConfigurationList section */" + ProjectFileGenerator.NewLine);

			AppendXCConfigurationList(content, "PBXProject", targetName, projectConfigListGuid, projectBuildConfigs);
			AppendXCConfigurationList(content, "PBXLegacyTarget", buildTargetName, buildTargetConfigListGuid, buildTargetBuildConfigs);
			AppendXCConfigurationList(content, "PBXNativeTarget", targetName, targetConfigListGuid, targetBuildConfigs);
			AppendXCConfigurationList(content, "PBXNativeTarget", indexTargetName, indexTargetConfigListGuid, indexTargetBuildConfigs);

			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				AppendXCConfigurationList(content, "PBXNativeTarget", ei.Name, ei.ConfigListGuid, ei.AllConfigs);
			}

			content.Append("/* End XCConfigurationList section */" + ProjectFileGenerator.NewLine);
		}

		private List<XcodeBuildConfig> GetSupportedBuildConfigs(List<UnrealTargetPlatform> platforms, List<UnrealTargetConfiguration> configurations)
		{
			List<XcodeBuildConfig> buildConfigs = [];

			//string ProjectName = ProjectFilePath.GetFileNameWithoutExtension();

			foreach (UnrealTargetConfiguration configuration in configurations)
			{
				if (InstalledPlatformInfo.IsValidConfiguration(configuration, EProjectType.Code))
				{
					foreach (UnrealTargetPlatform platform in platforms)
					{
						if (InstalledPlatformInfo.IsValidPlatform(platform, EProjectType.Code) && (platform == UnrealTargetPlatform.Mac || platform == UnrealTargetPlatform.IOS || platform == UnrealTargetPlatform.TVOS)) // @todo support other platforms
						{
							UEBuildPlatform? buildPlatform;
							if (UEBuildPlatform.TryGetBuildPlatform(platform, out buildPlatform) && (buildPlatform.HasRequiredSDKsInstalled() == SDKStatus.Valid))
							{
								// Check we have targets (Expected to be no Engine targets when generating for a single .uproject)
								if (ProjectTargets.Count == 0 && BaseDir != Unreal.EngineDirectory)
								{
									throw new BuildException("Expecting at least one ProjectTarget to be associated with project '{0}' in the TargetProjects list ", ProjectFilePath);
								}

								// Now go through all of the target types for this project
								foreach (ProjectTarget projectTarget in ProjectTargets.OfType<ProjectTarget>())
								{
									if (MSBuildProjectFile.IsValidProjectPlatformAndConfiguration(projectTarget, platform, configuration))
									{
										// Figure out if this is a monolithic build
										bool bShouldCompileMonolithic = buildPlatform.ShouldCompileMonolithicBinary(platform);
										try
										{
											bShouldCompileMonolithic |= (projectTarget.CreateRulesDelegate(platform, configuration).LinkType == TargetLinkType.Monolithic);
										}
										catch (BuildException)
										{
										}

										string configName = configuration.ToString();
										if (!_bMakeProjectPerTarget && projectTarget.TargetRules!.Type != TargetType.Game && projectTarget.TargetRules.Type != TargetType.Program)
										{
											configName += " " + projectTarget.TargetRules.Type.ToString();
										}

										if (buildConfigs.Where(config => config.DisplayName == configName).ToList().Count == 0)
										{
											string targetName = projectTarget.TargetFilePath.GetFileNameWithoutAnyExtensions();
											// Get the .uproject directory
											DirectoryReference? uprojectDirectory = DirectoryReference.FromFile(projectTarget.UnrealProjectFilePath);

											bool bOutputExecutableToEngineBinaries = UEBuildTarget.ShouldOutputExecutableToEngineBinaries(new ReadOnlyTargetRules(projectTarget.TargetRules!), bShouldCompileMonolithic);

											// Get the output directory
											DirectoryReference rootDirectory;
											if (uprojectDirectory != null &&
												(bShouldCompileMonolithic || projectTarget.TargetRules!.BuildEnvironment == TargetBuildEnvironment.Unique) &&
												projectTarget.TargetRules!.File!.IsUnderDirectory(uprojectDirectory))
											{
												rootDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(uprojectDirectory, projectTarget.TargetRules.File!);
											}
											else if (bOutputExecutableToEngineBinaries)
											{
												rootDirectory = Unreal.EngineDirectory;
											}
											else
											{
												rootDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, projectTarget.TargetRules!.File!);
											}

											string exeName = targetName;
											if (!bShouldCompileMonolithic && projectTarget.TargetRules!.Type != TargetType.Program && !bOutputExecutableToEngineBinaries)
											{
												// Figure out what the compiled binary will be called so that we can point the IDE to the correct file
												if (projectTarget.TargetRules.Type != TargetType.Game)
												{
													// Only if shared - unique retains the Target Name
													if (projectTarget.TargetRules.BuildEnvironment == TargetBuildEnvironment.Shared)
													{
														exeName = "Unreal" + projectTarget.TargetRules.Type.ToString();
													}
												}
											}

											// Get the output directory
											DirectoryReference outputDirectory = DirectoryReference.Combine(rootDirectory, "Binaries");
											DirectoryReference macBinaryDir = DirectoryReference.Combine(outputDirectory, "Mac");
											DirectoryReference iosBinaryDir = DirectoryReference.Combine(outputDirectory, "IOS");
											DirectoryReference tvosBinaryDir = DirectoryReference.Combine(outputDirectory, "TVOS");
											if (!String.IsNullOrEmpty(projectTarget.TargetRules!.ExeBinariesSubFolder))
											{
												macBinaryDir = DirectoryReference.Combine(macBinaryDir, projectTarget.TargetRules.ExeBinariesSubFolder);
												iosBinaryDir = DirectoryReference.Combine(iosBinaryDir, projectTarget.TargetRules.ExeBinariesSubFolder);
												tvosBinaryDir = DirectoryReference.Combine(tvosBinaryDir, projectTarget.TargetRules.ExeBinariesSubFolder);
											}

											if (buildPlatform.Platform == UnrealTargetPlatform.Mac)
											{
												string macExecutableName = MakeExecutableFileName(exeName, UnrealTargetPlatform.Mac, configuration, projectTarget.TargetRules.Architectures, projectTarget.TargetRules.UndecoratedConfiguration);
												string iosExecutableName = macExecutableName.Replace("-Mac-", "-IOS-", StringComparison.Ordinal);
												string tvosExecutableName = macExecutableName.Replace("-Mac-", "-TVOS-", StringComparison.Ordinal);
												buildConfigs.Add(new XcodeBuildConfig(configName, targetName, FileReference.Combine(macBinaryDir, macExecutableName), FileReference.Combine(iosBinaryDir, iosExecutableName), FileReference.Combine(tvosBinaryDir, tvosExecutableName), projectTarget, configuration));
											}
											else if (buildPlatform.Platform == UnrealTargetPlatform.IOS || buildPlatform.Platform == UnrealTargetPlatform.TVOS)
											{
												string iosExecutableName = MakeExecutableFileName(exeName, UnrealTargetPlatform.IOS, configuration, projectTarget.TargetRules.Architectures, projectTarget.TargetRules.UndecoratedConfiguration);
												string tvosExecutableName = iosExecutableName.Replace("-IOS-", "-TVOS-", StringComparison.Ordinal);
												//string MacExecutableName = IOSExecutableName.Replace("-IOS-", "-Mac-", StringComparison.Ordinal);
												buildConfigs.Add(new XcodeBuildConfig(configName, targetName, FileReference.Combine(macBinaryDir, iosExecutableName), FileReference.Combine(iosBinaryDir, iosExecutableName), FileReference.Combine(tvosBinaryDir, tvosExecutableName), projectTarget, configuration));
											}
										}
									}
								}
							}
						}
					}
				}
			}

			return buildConfigs;
		}

		private static string MakeExecutableFileName(string binaryName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures architectures, UnrealTargetConfiguration undecoratedConfiguration)
		{
			StringBuilder result = new();

			result.Append(binaryName);

			if (configuration != undecoratedConfiguration)
			{
				result.AppendFormat("-{0}-{1}", platform.ToString(), configuration.ToString());
			}

			if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(architectures))
			{
				result.Append(architectures.ToString());
			}

			return result.ToString();
		}

		private FileReference GetUserSchemeManagementFilePath()
		{
			return new FileReference(ProjectFilePath.FullName + "/xcuserdata/" + Environment.UserName + ".xcuserdatad/xcschemes/xcschememanagement.plist");
		}

		private DirectoryReference GetProjectSchemeDirectory()
		{
			return new DirectoryReference(ProjectFilePath.FullName + "/xcshareddata/xcschemes");
		}

		private FileReference GetProjectSchemeFilePathForTarget(string targetName)
		{
			return FileReference.Combine(GetProjectSchemeDirectory(), targetName + ".xcscheme");
		}

		private void WriteSchemeFile(string targetName, string targetGuid, string buildTargetGuid, string indexTargetGuid, bool bHasEditorConfiguration, string gameProjectPath)
		{

			FileReference schemeFilePath = GetProjectSchemeFilePathForTarget(targetName);

			DirectoryReference.CreateDirectory(schemeFilePath.Directory);

			string? oldCommandLineArguments = null;
			if (FileReference.Exists(schemeFilePath))
			{
				string oldContents = File.ReadAllText(schemeFilePath.FullName);
				int oldCommandLineArgumentsStart = oldContents.IndexOf("<CommandLineArguments>", StringComparison.Ordinal) + "<CommandLineArguments>".Length;
				int oldCommandLineArgumentsEnd = oldContents.IndexOf("</CommandLineArguments>", StringComparison.Ordinal);
				if (oldCommandLineArgumentsStart != -1 && oldCommandLineArgumentsEnd != -1)
				{
					oldCommandLineArguments = oldContents.Substring(oldCommandLineArgumentsStart, oldCommandLineArgumentsEnd - oldCommandLineArgumentsStart);
				}
			}

			string defaultConfiguration = _bMakeProjectPerTarget && bHasEditorConfiguration && !XcodeProjectFileGenerator.bGenerateRunOnlyProject ? "Development Editor" : "Development";

			StringBuilder content = new();

			content.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>" + ProjectFileGenerator.NewLine);
			content.Append("<Scheme" + ProjectFileGenerator.NewLine);
			content.Append("   LastUpgradeVersion = \"2000\"" + ProjectFileGenerator.NewLine);
			content.Append("   version = \"1.3\">" + ProjectFileGenerator.NewLine);
			content.Append("   <BuildAction" + ProjectFileGenerator.NewLine);
			content.Append("      parallelizeBuildables = \"YES\"" + ProjectFileGenerator.NewLine);
			content.Append("      buildImplicitDependencies = \"YES\">" + ProjectFileGenerator.NewLine);
			content.Append("      <BuildActionEntries>" + ProjectFileGenerator.NewLine);
			content.Append("         <BuildActionEntry" + ProjectFileGenerator.NewLine);
			content.Append("            buildForTesting = \"YES\"" + ProjectFileGenerator.NewLine);
			content.Append("            buildForRunning = \"YES\"" + ProjectFileGenerator.NewLine);
			content.Append("            buildForProfiling = \"YES\"" + ProjectFileGenerator.NewLine);
			content.Append("            buildForArchiving = \"YES\"" + ProjectFileGenerator.NewLine);
			content.Append("            buildForAnalyzing = \"YES\">" + ProjectFileGenerator.NewLine);
			content.Append("            <BuildableReference" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableIdentifier = \"primary\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintIdentifier = \"" + targetGuid + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableName = \"" + targetName + ".app\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintName = \"" + targetName + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               ReferencedContainer = \"container:" + targetName + ".xcodeproj\">" + ProjectFileGenerator.NewLine);
			content.Append("            </BuildableReference>" + ProjectFileGenerator.NewLine);
			content.Append("         </BuildActionEntry>" + ProjectFileGenerator.NewLine);
			content.Append("      </BuildActionEntries>" + ProjectFileGenerator.NewLine);
			content.Append("   </BuildAction>" + ProjectFileGenerator.NewLine);
			content.Append("   <TestAction" + ProjectFileGenerator.NewLine);
			content.Append("      buildConfiguration = \"" + defaultConfiguration + "\"" + ProjectFileGenerator.NewLine);
			content.Append("      selectedDebuggerIdentifier = \"Xcode.DebuggerFoundation.Debugger.LLDB\"" + ProjectFileGenerator.NewLine);
			content.Append("      selectedLauncherIdentifier = \"Xcode.DebuggerFoundation.Launcher.LLDB\"" + ProjectFileGenerator.NewLine);
			content.Append("      shouldUseLaunchSchemeArgsEnv = \"YES\">" + ProjectFileGenerator.NewLine);
			content.Append("      <Testables>" + ProjectFileGenerator.NewLine);
			content.Append("      </Testables>" + ProjectFileGenerator.NewLine);
			content.Append("      <MacroExpansion>" + ProjectFileGenerator.NewLine);
			content.Append("            <BuildableReference" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableIdentifier = \"primary\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintIdentifier = \"" + targetGuid + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableName = \"" + targetName + ".app\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintName = \"" + targetName + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               ReferencedContainer = \"container:" + targetName + ".xcodeproj\">" + ProjectFileGenerator.NewLine);
			content.Append("            </BuildableReference>" + ProjectFileGenerator.NewLine);
			content.Append("      </MacroExpansion>" + ProjectFileGenerator.NewLine);
			content.Append("      <AdditionalOptions>" + ProjectFileGenerator.NewLine);
			content.Append("      </AdditionalOptions>" + ProjectFileGenerator.NewLine);
			content.Append("   </TestAction>" + ProjectFileGenerator.NewLine);
			content.Append("   <LaunchAction" + ProjectFileGenerator.NewLine);
			content.Append("      buildConfiguration = \"" + defaultConfiguration + "\"" + ProjectFileGenerator.NewLine);
			content.Append("      selectedDebuggerIdentifier = \"Xcode.DebuggerFoundation.Debugger.LLDB\"" + ProjectFileGenerator.NewLine);
			content.Append("      selectedLauncherIdentifier = \"Xcode.DebuggerFoundation.Launcher.LLDB\"" + ProjectFileGenerator.NewLine);
			content.Append("      launchStyle = \"0\"" + ProjectFileGenerator.NewLine);
			content.Append("      useCustomWorkingDirectory = \"NO\"" + ProjectFileGenerator.NewLine);
			content.Append("      ignoresPersistentStateOnLaunch = \"NO\"" + ProjectFileGenerator.NewLine);
			content.Append("      debugDocumentVersioning = \"NO\"" + ProjectFileGenerator.NewLine);
			content.Append("      debugServiceExtension = \"internal\"" + ProjectFileGenerator.NewLine);
			content.Append("      allowLocationSimulation = \"YES\">" + ProjectFileGenerator.NewLine);
			content.Append("      <BuildableProductRunnable" + ProjectFileGenerator.NewLine);
			content.Append("         runnableDebuggingMode = \"0\">" + ProjectFileGenerator.NewLine);
			content.Append("            <BuildableReference" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableIdentifier = \"primary\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintIdentifier = \"" + targetGuid + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableName = \"" + targetName + ".app\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintName = \"" + targetName + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               ReferencedContainer = \"container:" + targetName + ".xcodeproj\">" + ProjectFileGenerator.NewLine);
			content.Append("            </BuildableReference>" + ProjectFileGenerator.NewLine);
			content.Append("      </BuildableProductRunnable>" + ProjectFileGenerator.NewLine);
			if (String.IsNullOrEmpty(oldCommandLineArguments))
			{
				if (bHasEditorConfiguration && !String.IsNullOrEmpty(gameProjectPath))
				{
					content.Append("      <CommandLineArguments>" + ProjectFileGenerator.NewLine);
					if (IsForeignProject)
					{
						content.Append("         <CommandLineArgument" + ProjectFileGenerator.NewLine);
						content.Append("            argument = \"&quot;" + gameProjectPath + "&quot;\"" + ProjectFileGenerator.NewLine);
						content.Append("            isEnabled = \"YES\">" + ProjectFileGenerator.NewLine);
						content.Append("         </CommandLineArgument>" + ProjectFileGenerator.NewLine);
					}
					else
					{
						content.Append("         <CommandLineArgument" + ProjectFileGenerator.NewLine);
						content.Append("            argument = \"" + Path.GetFileNameWithoutExtension(gameProjectPath) + "\"" + ProjectFileGenerator.NewLine);
						content.Append("            isEnabled = \"YES\">" + ProjectFileGenerator.NewLine);
						content.Append("         </CommandLineArgument>" + ProjectFileGenerator.NewLine);
					}
					// Always add a configuration argument
					content.Append("         <CommandLineArgument" + ProjectFileGenerator.NewLine);
					content.Append("            argument = \"-RunConfig=$(Configuration)\"" + ProjectFileGenerator.NewLine);
					content.Append("            isEnabled = \"YES\">" + ProjectFileGenerator.NewLine);
					content.Append("         </CommandLineArgument>" + ProjectFileGenerator.NewLine);
					content.Append("      </CommandLineArguments>" + ProjectFileGenerator.NewLine);
				}
			}
			else
			{
				content.Append("      <CommandLineArguments>" + oldCommandLineArguments + "</CommandLineArguments>");
			}
			content.Append("      <AdditionalOptions>" + ProjectFileGenerator.NewLine);
			content.Append("      </AdditionalOptions>" + ProjectFileGenerator.NewLine);
			content.Append("   </LaunchAction>" + ProjectFileGenerator.NewLine);
			content.Append("   <ProfileAction" + ProjectFileGenerator.NewLine);
			content.Append("      buildConfiguration = \"" + defaultConfiguration + "\"" + ProjectFileGenerator.NewLine);
			content.Append("      shouldUseLaunchSchemeArgsEnv = \"YES\"" + ProjectFileGenerator.NewLine);
			content.Append("      savedToolIdentifier = \"\"" + ProjectFileGenerator.NewLine);
			content.Append("      useCustomWorkingDirectory = \"NO\"" + ProjectFileGenerator.NewLine);
			content.Append("      debugDocumentVersioning = \"NO\">" + ProjectFileGenerator.NewLine);
			content.Append("      <BuildableProductRunnable" + ProjectFileGenerator.NewLine);
			content.Append("         runnableDebuggingMode = \"0\">" + ProjectFileGenerator.NewLine);
			content.Append("            <BuildableReference" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableIdentifier = \"primary\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintIdentifier = \"" + targetGuid + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               BuildableName = \"" + targetName + ".app\"" + ProjectFileGenerator.NewLine);
			content.Append("               BlueprintName = \"" + targetName + "\"" + ProjectFileGenerator.NewLine);
			content.Append("               ReferencedContainer = \"container:" + targetName + ".xcodeproj\">" + ProjectFileGenerator.NewLine);
			content.Append("            </BuildableReference>" + ProjectFileGenerator.NewLine);
			content.Append("      </BuildableProductRunnable>" + ProjectFileGenerator.NewLine);
			content.Append("   </ProfileAction>" + ProjectFileGenerator.NewLine);
			content.Append("   <AnalyzeAction" + ProjectFileGenerator.NewLine);
			content.Append("      buildConfiguration = \"" + defaultConfiguration + "\">" + ProjectFileGenerator.NewLine);
			content.Append("   </AnalyzeAction>" + ProjectFileGenerator.NewLine);
			content.Append("   <ArchiveAction" + ProjectFileGenerator.NewLine);
			content.Append("      buildConfiguration = \"" + defaultConfiguration + "\"" + ProjectFileGenerator.NewLine);
			content.Append("      revealArchiveInOrganizer = \"YES\">" + ProjectFileGenerator.NewLine);
			content.Append("   </ArchiveAction>" + ProjectFileGenerator.NewLine);
			content.Append("</Scheme>" + ProjectFileGenerator.NewLine);

			File.WriteAllText(schemeFilePath.FullName, content.ToString());

			content.Clear();

			content.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>" + ProjectFileGenerator.NewLine);
			content.Append("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">" + ProjectFileGenerator.NewLine);
			content.Append("<plist version=\"1.0\">" + ProjectFileGenerator.NewLine);
			content.Append("<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t<key>SchemeUserState</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<key>" + targetName + ".xcscheme_^#shared#^_</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<key>orderHint</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<integer>1</integer>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t</dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t</dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t<key>SuppressBuildableAutocreation</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<key>" + targetGuid + "</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<key>primary</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<true/>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t</dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<key>" + buildTargetGuid + "</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<key>primary</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<true/>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t</dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<key>" + indexTargetGuid + "</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t<dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<key>primary</key>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t\t<true/>" + ProjectFileGenerator.NewLine);
			content.Append("\t\t</dict>" + ProjectFileGenerator.NewLine);
			content.Append("\t</dict>" + ProjectFileGenerator.NewLine);
			content.Append("</dict>" + ProjectFileGenerator.NewLine);
			content.Append("</plist>" + ProjectFileGenerator.NewLine);

			FileReference managementFile = GetUserSchemeManagementFilePath();
			if (!DirectoryReference.Exists(managementFile.Directory))
			{
				DirectoryReference.CreateDirectory(managementFile.Directory);
			}

			File.WriteAllText(managementFile.FullName, content.ToString());
		}

		public static IEnumerable<UnrealTargetConfiguration> GetSupportedConfigurations()
		{
			return [
				UnrealTargetConfiguration.Debug,
				UnrealTargetConfiguration.DebugGame,
				UnrealTargetConfiguration.Development,
				UnrealTargetConfiguration.Test,
				UnrealTargetConfiguration.Shipping
			];
		}

		public bool CanBuildProjectLocally()
		{
			foreach (Project projectTarget in ProjectTargets)
			{
				foreach (UnrealTargetPlatform platform in XcodeProjectFileGenerator.XcodePlatforms)
				{
					foreach (UnrealTargetConfiguration config in GetSupportedConfigurations())
					{
						if (MSBuildProjectFile.IsValidProjectPlatformAndConfiguration(projectTarget, platform, config))
						{
							return true;
						}
					}
				}
			}

			return false;
		}

		/// Implements Project interface
		public override bool WriteProjectFile(List<UnrealTargetPlatform> InPlatforms, List<UnrealTargetConfiguration> InConfigurations, PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			bool bSuccess = true;

			string targetName = ProjectFilePath.GetFileNameWithoutExtension();
			string targetGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string targetConfigListGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string targetDependencyGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string targetProxyGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string targetAppGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string buildTargetName = targetName + "_Build";
			string buildTargetGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string buildTargetConfigListGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string indexTargetName = targetName + "_Index";
			string indexTargetGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string indexTargetConfigListGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string projectGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string projectConfigListGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string mainGroupGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string productRefGroupGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string sourcesBuildPhaseGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string copyExtensionsBuildPhaseGuid = XcodeProjectFileGenerator.MakeXcodeGuid();
			string shellScriptSectionGuid = XcodeProjectFileGenerator.MakeXcodeGuid();

			// Figure out all the desired configurations
			List<XcodeBuildConfig> buildConfigs = GetSupportedBuildConfigs(InPlatforms, InConfigurations);
			if (buildConfigs.Count == 0)
			{
				return true;
			}

			// if a single project was specified then start with that, this will allow content-only projects to have
			// their BundleID set in the stub xcode project when codesigning, which Xcode needs to have now)
			// note that usually SingleGameProject is null
			FileReference? gameProjectPath = XcodeProjectFileGenerator.SingleGameProject;
			foreach (Project target in ProjectTargets)
			{
				if (target.UnrealProjectFilePath != null)
				{
					gameProjectPath = target.UnrealProjectFilePath;
					break;
				}
			}

			bool bHasEditorConfiguration = false;
			bool bIsAppBundle = true;

			Dictionary<string, XcodeBuildConfig> projectBuildConfigs = [];
			Dictionary<string, XcodeBuildConfig> targetBuildConfigs = [];
			Dictionary<string, XcodeBuildConfig> buildTargetBuildConfigs = [];
			Dictionary<string, XcodeBuildConfig> indexTargetBuildConfigs = [];
			foreach (XcodeBuildConfig config in buildConfigs)
			{
				projectBuildConfigs[XcodeProjectFileGenerator.MakeXcodeGuid()] = config;
				targetBuildConfigs[XcodeProjectFileGenerator.MakeXcodeGuid()] = config;
				buildTargetBuildConfigs[XcodeProjectFileGenerator.MakeXcodeGuid()] = config;
				indexTargetBuildConfigs[XcodeProjectFileGenerator.MakeXcodeGuid()] = config;

				if (config.ProjectTarget!.TargetRules!.Type == TargetType.Editor)
				{
					bHasEditorConfiguration = true;
				}
				else if (config.ProjectTarget.TargetRules.bIsBuildingConsoleApplication || config.ProjectTarget.TargetRules.bShouldCompileAsDLL)
				{
					bIsAppBundle = false;
				}
			}

			StringBuilder pbxBuildFileSection = new();
			StringBuilder pbxFileReferenceSection = new();
			StringBuilder pbxSourcesBuildPhaseSection = new();
			StringBuilder pbxCopyExtensionsBuildPhaseSection = new();
			StringBuilder pbxResourcesBuildPhaseSection = new();
			List<XcodeExtensionInfo> allExtensions = [];
			GenerateSectionsWithSourceFiles(pbxBuildFileSection, pbxFileReferenceSection, pbxSourcesBuildPhaseSection, targetAppGuid, targetName, bIsAppBundle);
			GenerateSectionsWithExtensions(pbxBuildFileSection, pbxFileReferenceSection, pbxCopyExtensionsBuildPhaseSection, pbxResourcesBuildPhaseSection, allExtensions, gameProjectPath, buildConfigs);

			StringBuilder projectFileContent = new();

			projectFileContent.Append("// !$*UTF8*$!" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("{" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("\tarchiveVersion = 1;" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("\tclasses = {" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("\t};" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("\tobjectVersion = 46;" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("\tobjects = {" + ProjectFileGenerator.NewLine + ProjectFileGenerator.NewLine);

			AppendBuildFileSection(projectFileContent, pbxBuildFileSection);
			AppendFileReferenceSection(projectFileContent, pbxFileReferenceSection);
			AppendSourcesBuildPhaseSection(projectFileContent, pbxSourcesBuildPhaseSection, sourcesBuildPhaseGuid);
			AppendCopyExtensionsBuildPhaseSection(projectFileContent, pbxCopyExtensionsBuildPhaseSection, copyExtensionsBuildPhaseGuid);
			projectFileContent.Append(pbxResourcesBuildPhaseSection);
			AppendContainerItemProxySection(projectFileContent, buildTargetName, buildTargetGuid, targetProxyGuid, projectGuid);
			if (!XcodeProjectFileGenerator.bGenerateRunOnlyProject)
			{
				AppendTargetDependencySection(projectFileContent, buildTargetName, buildTargetGuid, targetDependencyGuid, targetProxyGuid);
			}
			foreach (XcodeExtensionInfo ei in allExtensions)
			{
				AppendContainerItemProxySection(projectFileContent, ei.Name, ei.TargetGuid, ei.TargetProxyGuid, projectGuid);
				AppendTargetDependencySection(projectFileContent, ei.Name, ei.TargetGuid, ei.TargetDependencyGuid, ei.TargetProxyGuid);
			}
			AppendGroupSection(projectFileContent, mainGroupGuid, productRefGroupGuid, targetAppGuid, targetName, allExtensions);
			AppendLegacyTargetSection(projectFileContent, buildTargetName, buildTargetGuid, buildTargetConfigListGuid, gameProjectPath);
			AppendRunTargetSection(projectFileContent, targetName, targetGuid, targetConfigListGuid, targetDependencyGuid, targetAppGuid, copyExtensionsBuildPhaseGuid, shellScriptSectionGuid, allExtensions, bIsAppBundle);
			AppendIndexTargetSection(projectFileContent, indexTargetName, indexTargetGuid, indexTargetConfigListGuid, sourcesBuildPhaseGuid);
			AppendExtensionTargetSections(projectFileContent, allExtensions);
			AppendProjectSection(projectFileContent, targetName, targetGuid, buildTargetName, buildTargetGuid, indexTargetName, indexTargetGuid, mainGroupGuid, productRefGroupGuid, projectGuid, projectConfigListGuid, gameProjectPath, allExtensions);
			AppendXCBuildConfigurationSection(projectFileContent, projectBuildConfigs, targetBuildConfigs, buildTargetBuildConfigs, indexTargetBuildConfigs, gameProjectPath, allExtensions, Logger);
			AppendXCConfigurationListSection(projectFileContent, targetName, buildTargetName, indexTargetName, projectConfigListGuid, projectBuildConfigs,
				targetConfigListGuid, targetBuildConfigs, buildTargetConfigListGuid, buildTargetBuildConfigs, indexTargetConfigListGuid, indexTargetBuildConfigs, allExtensions);
			AppendShellScriptSection(projectFileContent, shellScriptSectionGuid, gameProjectPath);

			projectFileContent.Append("\t};" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("\trootObject = " + projectGuid + " /* Project object */;" + ProjectFileGenerator.NewLine);
			projectFileContent.Append("}" + ProjectFileGenerator.NewLine);

			if (bSuccess)
			{
				FileReference pbxProjFilePath = ProjectFilePath + "/project.pbxproj";
				bSuccess = ProjectFileGenerator.WriteFileIfChanged(pbxProjFilePath.FullName, projectFileContent.ToString(), Logger);
			}

			bool bNeedScheme = CanBuildProjectLocally();

			if (bNeedScheme)
			{
				if (bSuccess)
				{
					WriteSchemeFile(targetName, targetGuid, buildTargetGuid, indexTargetGuid, bHasEditorConfiguration, gameProjectPath != null ? gameProjectPath.FullName : "");
				}
			}
			else
			{
				// clean this up because we don't want it persisting if we narrow our project list
				DirectoryReference schemeDir = GetProjectSchemeDirectory();

				if (DirectoryReference.Exists(schemeDir))
				{
					DirectoryReference.Delete(schemeDir, true);
				}
			}

			return bSuccess;
		}
	}
}
