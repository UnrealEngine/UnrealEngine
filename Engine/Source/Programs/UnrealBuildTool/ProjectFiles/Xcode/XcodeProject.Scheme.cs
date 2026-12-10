// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security;
using System.Text;
using EpicGames.Core;

namespace UnrealBuildTool.XcodeProjectXcconfig
{
	static class XcodeSchemeFile
	{
		private static FileReference GetUserSchemeManagementFilePath(DirectoryReference projectFile, UnrealTargetPlatform? platform)
		{
			return FileReference.Combine(XcodeUtils.ProjectDirPathForPlatform(projectFile, platform), $"xcuserdata/{Environment.UserName}.xcuserdatad/xcschemes/xcschememanagement.plist");
		}

		private static DirectoryReference GetProjectSchemeDirectory(DirectoryReference projectFile, UnrealTargetPlatform? platform)
		{
			return DirectoryReference.Combine(XcodeUtils.ProjectDirPathForPlatform(projectFile, platform), "xcshareddata/xcschemes");
		}

		private static FileReference GetProjectSchemeFilePathForTarget(DirectoryReference projectFile, UnrealTargetPlatform? platform, string targetName)
		{
			return FileReference.Combine(GetProjectSchemeDirectory(projectFile, platform), targetName + ".xcscheme");
		}

		/// <summary>
		/// Gets the LLDB commands that map the VFS root paths of a target's compiles to its local folders
		/// </summary>
		/// <param name="targetRules">The target rules</param>
		/// <param name="uprojectFile">The project file, or null for none</param>
		/// <param name="platform">The platform of the scheme</param>
		/// <returns>One command per root path, or none if the target does not use the VFS</returns>
		internal static List<string> GetSourceMappings(TargetRules targetRules, FileReference? uprojectFile, UnrealTargetPlatform platform)
		{
			if (!targetRules.bUseVFS)
			{
				return [];
			}
			UnrealArchitectures architectures = UnrealArchitectureConfig.ForPlatform(platform).ActiveArchitectures(targetRules.ProjectFile, targetRules.Name);
			// Xcode builds only the architecture of the run destination (ONLY_ACTIVE_ARCH), which is the host's when the project builds several
			if (platform == UnrealTargetPlatform.Mac && architectures.bIsMultiArch && architectures.Contains(UnrealArch.Host.Value))
			{
				architectures = new UnrealArchitectures(UnrealArch.Host.Value);
			}
			return [.. ProjectFileGenerator.CreateDebuggerRootPaths(targetRules, uprojectFile, platform, architectures).Select(x => $"settings append target.source-map \"{x.vfs}\" \"{x.local}\"")];
		}

		public static void WriteSchemeFile(UnrealData unrealData, UnrealTargetPlatform? platform, string projectName, List<XcodeRunTarget> runTargets, string? buildTargetGuid, string? indexTargetGuid)
		{
			StringBuilder content = new();

			string productName = unrealData.ProductName;
			string gameProjectPath = unrealData.UProjectFileLocation != null ? unrealData.UProjectFileLocation.FullName : "";

			foreach (XcodeRunTarget runTarget in runTargets)
			{
				string targetName = runTarget.Name;
				string targetGuid = runTarget.Guid;

				bool hasEditorConfiguration = runTarget.BuildConfigList!.BuildConfigs.Any(x => x.Info.ProjectTarget!.TargetRules!.Type == TargetType.Editor);
				bool useEditorConfiguration = hasEditorConfiguration && !unrealData.MakeProjectPerTarget && !XcodeProjectFileGenerator.GenerateRunOnlyProject;
				string defaultConfiguration = useEditorConfiguration ? "Development Editor" : "Development";

				FileReference schemeFilePath = GetProjectSchemeFilePathForTarget(unrealData.XcodeProjectFileLocation, platform, targetName);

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

				FileReference lldbInitFile = schemeFilePath.ChangeExtension(".lldbinit");

				List<string> sourceMappings = GetSourceMappings(unrealData.TargetRules, unrealData.UProjectFileLocation, runTarget.Platform);
				if (sourceMappings.Count > 0)
				{
					FileReference.WriteAllLines(lldbInitFile, sourceMappings);
				}

				IEnumerable<string> scriptLines =
				[
					"# if a UBTGenerated plist doesn&apos;t exist, create it now for Xcode&apos;s dependency needs",
					"if [ ! -f &quot;${PROJECT_DIR}/${INFOPLIST_FILE}&quot; ]",
					"then",
					"  echo Creating ${PROJECT_DIR}/${INFOPLIST_FILE}...",
					"  touch &quot;${PROJECT_DIR}/${INFOPLIST_FILE}&quot;",
					"fi",
					"",
					"# if we had previously archived the build, then Xcode would have made a soft-link, but it will fail when building normally, so delete a soft-link",
					"if [ -L &quot;${CONFIGURATION_BUILD_DIR}/${PRODUCT_NAME}.app&quot; ]",
					"then",
					"  rm &quot;${CONFIGURATION_BUILD_DIR}/${PRODUCT_NAME}.app&quot;",
					"fi",
					"",
					"# make sure we have a cookeddata directory if needed",
					"if [[ &quot;${PLATFORM_NAME}&quot; == &quot;iphoneos&quot; || &quot;${PLATFORM_NAME}&quot; == &quot;appletvos&quot; ]]",
					"then",
					"  mkdir -p &quot;${CONFIGURATION_BUILD_DIR}/../../../Saved/StagedBuilds/${UE_TARGET_PLATFORM_NAME}/cookeddata&quot;",
					"fi",
					"",
				];

				if (!XcodeProjectFileGenerator.GenerateRunOnlyProject)
				{
					scriptLines = scriptLines.Concat(
					[
						"# Sometimes Xcode won't redo code sign iOS.app, leads to deployment fails",
						"# Force Xcode to redo code sign during each build",
						"if [ &quot;${UE_PLATFORM_NAME}&quot; != &quot;Mac&quot; ]",
						"then",
						"  rm -f &quot;${UE_BINARIES_DIR}/${PRODUCT_NAME}.app/Info.plist&quot;",
						"fi",
						"",
					]);
				}

				// convert special characters to be xml happy
				IEnumerable<string> lines = scriptLines.Concat(unrealData.ExtraPreBuildScriptLines);
				lines = lines.Select(x => x.Replace("\"", "&quot;", StringComparison.Ordinal).Replace("&&", "&amp;&amp;", StringComparison.Ordinal));

				content.WriteLine("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
				content.WriteLine("<Scheme");
				content.WriteLine("   LastUpgradeVersion = \"2000\"");
				content.WriteLine("   version = \"1.3\">");
				content.WriteLine("   <BuildAction");
				content.WriteLine("      parallelizeBuildables = \"YES\"");
				content.WriteLine("      buildImplicitDependencies = \"YES\">");
				content.WriteLine("      <PreActions>");
				content.WriteLine("	        <ExecutionAction");
				content.WriteLine("            ActionType = \"Xcode.IDEStandardExecutionActionsCore.ExecutionActionType.ShellScriptAction\">");
				content.WriteLine("            <ActionContent");
				content.WriteLine("               title = \"Touch UBT generated tiles\"");
				content.WriteLine("               scriptText = \"" + String.Join("&#10;", lines) + "\">");
				content.WriteLine("               <EnvironmentBuildable>");
				content.WriteLine("                  <BuildableReference");
				content.WriteLine("                     BuildableIdentifier = \"primary\"");
				content.WriteLine("                     BlueprintIdentifier = \"" + targetGuid + "\"");
				content.WriteLine("                     BuildableName = \"" + productName + ".app\"");
				content.WriteLine("                     BlueprintName = \"" + targetName + "\"");
				content.WriteLine("                     ReferencedContainer = \"container:" + projectName + ".xcodeproj\">");
				content.WriteLine("                  </BuildableReference>");
				content.WriteLine("               </EnvironmentBuildable>");
				content.WriteLine("            </ActionContent>");
				content.WriteLine("         </ExecutionAction>");
				content.WriteLine("      </PreActions>");
				content.WriteLine("      <BuildActionEntries>");
				content.WriteLine("         <BuildActionEntry");
				content.WriteLine("            buildForTesting = \"YES\"");
				content.WriteLine("            buildForRunning = \"YES\"");
				content.WriteLine("            buildForProfiling = \"YES\"");
				content.WriteLine("            buildForArchiving = \"YES\"");
				content.WriteLine("            buildForAnalyzing = \"YES\">");
				content.WriteLine("            <BuildableReference");
				content.WriteLine("               BuildableIdentifier = \"primary\"");
				content.WriteLine("               BlueprintIdentifier = \"" + targetGuid + "\"");
				content.WriteLine("               BuildableName = \"" + productName + ".app\"");
				content.WriteLine("               BlueprintName = \"" + targetName + "\"");
				content.WriteLine("               ReferencedContainer = \"container:" + projectName + ".xcodeproj\">");
				content.WriteLine("            </BuildableReference>");
				content.WriteLine("         </BuildActionEntry>");
				content.WriteLine("      </BuildActionEntries>");
				content.WriteLine("   </BuildAction>");
				content.WriteLine("   <TestAction");
				content.WriteLine("      buildConfiguration = \"" + defaultConfiguration + "\"");
				content.WriteLine("      selectedDebuggerIdentifier = \"Xcode.DebuggerFoundation.Debugger.LLDB\"");
				content.WriteLine("      selectedLauncherIdentifier = \"Xcode.DebuggerFoundation.Launcher.LLDB\"");
				content.WriteLine("      shouldUseLaunchSchemeArgsEnv = \"YES\">");
				content.WriteLine("      <MacroExpansion>");
				content.WriteLine("         <BuildableReference");
				content.WriteLine("            BuildableIdentifier = \"primary\"");
				content.WriteLine("            BlueprintIdentifier = \"" + targetGuid + "\"");
				content.WriteLine("            BuildableName = \"" + productName + ".app\"");
				content.WriteLine("            BlueprintName = \"" + targetName + "\"");
				content.WriteLine("            ReferencedContainer = \"container:" + projectName + ".xcodeproj\">");
				content.WriteLine("         </BuildableReference>");
				content.WriteLine("      </MacroExpansion>");
				content.WriteLine("      <Testables>");
				content.WriteLine("      </Testables>");
				content.WriteLine("   </TestAction>");
				content.WriteLine("   <LaunchAction");
				content.WriteLine("      buildConfiguration = \"" + defaultConfiguration + "\"");
				if (sourceMappings.Count > 0)
				{
					content.WriteLine($"      customLLDBInitFile = \"{SecurityElement.Escape(lldbInitFile.FullName)}\"");
				}
				content.WriteLine("      selectedDebuggerIdentifier = \"Xcode.DebuggerFoundation.Debugger.LLDB\"");
				content.WriteLine("      selectedLauncherIdentifier = \"Xcode.DebuggerFoundation.Launcher.LLDB\"");
				content.WriteLine("      launchStyle = \"0\"");
				content.WriteLine("      useCustomWorkingDirectory = \"NO\"");
				content.WriteLine("      ignoresPersistentStateOnLaunch = \"NO\"");
				content.WriteLine("      debugDocumentVersioning = \"NO\"");
				content.WriteLine("      debugServiceExtension = \"internal\"");
				content.WriteLine("      allowLocationSimulation = \"YES\">");
				content.WriteLine("      <BuildableProductRunnable");
				content.WriteLine("         runnableDebuggingMode = \"0\">");
				content.WriteLine("         <BuildableReference");
				content.WriteLine("            BuildableIdentifier = \"primary\"");
				content.WriteLine("            BlueprintIdentifier = \"" + targetGuid + "\"");
				content.WriteLine("            BuildableName = \"" + productName + ".app\"");
				content.WriteLine("            BlueprintName = \"" + targetName + "\"");
				content.WriteLine("            ReferencedContainer = \"container:" + projectName + ".xcodeproj\">");
				content.WriteLine("         </BuildableReference>");
				content.WriteLine("      </BuildableProductRunnable>");
				content.WriteLine("      <AdditionalOptions>");
				content.WriteLine("        <AdditionalOption");
				content.WriteLine("          key = \"APP_DISTRIBUTOR_ID_OVERRIDE\"");
				content.WriteLine("          value = \"com.apple.AppStore\"");
				content.WriteLine("          isEnabled = \"YES\">");
				content.WriteLine("        </AdditionalOption>");
				content.WriteLine(".     </AdditionalOptions>");
				if (String.IsNullOrEmpty(oldCommandLineArguments))
				{
					if (hasEditorConfiguration && !String.IsNullOrEmpty(gameProjectPath))
					{
						content.WriteLine("      <CommandLineArguments>");
						if (unrealData.IsForeignProject)
						{
							content.WriteLine("         <CommandLineArgument");
							content.WriteLine("            argument = \"&quot;" + gameProjectPath + "&quot;\"");
							content.WriteLine("            isEnabled = \"YES\">");
							content.WriteLine("         </CommandLineArgument>");
						}
						else
						{
							content.WriteLine("         <CommandLineArgument");
							content.WriteLine("            argument = \"" + Path.GetFileNameWithoutExtension(gameProjectPath) + "\"");
							content.WriteLine("            isEnabled = \"YES\">");
							content.WriteLine("         </CommandLineArgument>");
						}
						content.WriteLine("      </CommandLineArguments>");
					}
					else if (unrealData.TargetRules.Type == TargetType.Editor && unrealData.UProjectFileLocation == null)
					{
						content.WriteLine("      <CommandLineArguments>");
						content.WriteLine("         <CommandLineArgument");
						content.WriteLine("            argument = \"$(UE_CONTENTONLY_EDITOR_STARTUP_PROJECT)\"");
						content.WriteLine("            isEnabled = \"YES\">");
						content.WriteLine("         </CommandLineArgument>");
						content.WriteLine("      </CommandLineArguments>");
					}
					else if (unrealData.TargetRules.Type == TargetType.Editor && unrealData.TargetRules.Type != TargetType.Program && unrealData.UProjectFileLocation == null)
					{
						content.WriteLine("      <CommandLineArguments>");
						content.WriteLine("         <CommandLineArgument");
						content.WriteLine("            argument = \"../../../$(UE_CONTENTONLY_PROJECT_NAME)/$(UE_CONTENTONLY_PROJECT_NAME).uproject\"");
						content.WriteLine("            isEnabled = \"YES\">");
						content.WriteLine("         </CommandLineArgument>");
						content.WriteLine("      </CommandLineArguments>");
					}
				}
				else
				{
					content.WriteLine("      <CommandLineArguments>" + oldCommandLineArguments + "</CommandLineArguments>");
				}
				content.WriteLine("   </LaunchAction>");
				content.WriteLine("   <ProfileAction");
				content.WriteLine("      buildConfiguration = \"" + defaultConfiguration + "\"");
				content.WriteLine("      shouldUseLaunchSchemeArgsEnv = \"YES\"");
				content.WriteLine("      savedToolIdentifier = \"\"");
				content.WriteLine("      useCustomWorkingDirectory = \"NO\"");
				content.WriteLine("      debugDocumentVersioning = \"NO\">");
				content.WriteLine("      <BuildableProductRunnable");
				content.WriteLine("         runnableDebuggingMode = \"0\">");
				content.WriteLine("         <BuildableReference");
				content.WriteLine("            BuildableIdentifier = \"primary\"");
				content.WriteLine("            BlueprintIdentifier = \"" + targetGuid + "\"");
				content.WriteLine("            BuildableName = \"" + productName + ".app\"");
				content.WriteLine("            BlueprintName = \"" + targetName + "\"");
				content.WriteLine("            ReferencedContainer = \"container:" + projectName + ".xcodeproj\">");
				content.WriteLine("         </BuildableReference>");
				content.WriteLine("      </BuildableProductRunnable>");
				content.WriteLine("   </ProfileAction>");
				content.WriteLine("   <AnalyzeAction");
				content.WriteLine("      buildConfiguration = \"" + defaultConfiguration + "\">");
				content.WriteLine("   </AnalyzeAction>");
				content.WriteLine("   <ArchiveAction");
				content.WriteLine("      buildConfiguration = \"Shipping\"");
				content.WriteLine("      revealArchiveInOrganizer = \"YES\">");
				content.WriteLine("   </ArchiveAction>");
				content.WriteLine("</Scheme>");

				File.WriteAllText(schemeFilePath.FullName, content.ToString());
				content.Clear();
			}

			content.WriteLine("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
			content.WriteLine("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">");
			content.WriteLine("<plist version=\"1.0\">");
			content.WriteLine("<dict>");
			content.WriteLine("\t<key>SchemeUserState</key>");
			content.WriteLine("\t<dict>");
			foreach (XcodeRunTarget runTarget in runTargets)
			{
				content.WriteLine("\t\t<key>" + runTarget.Name + ".xcscheme_^#shared#^_</key>");
				content.WriteLine("\t\t<dict>");
				content.WriteLine("\t\t\t<key>orderHint</key>");
				content.WriteLine("\t\t\t<integer>1</integer>");
				content.WriteLine("\t\t</dict>");
			}
			content.WriteLine("\t</dict>");
			content.WriteLine("\t<key>SuppressBuildableAutocreation</key>");
			content.WriteLine("\t<dict>");
			foreach (XcodeRunTarget runTarget in runTargets)
			{
				content.WriteLine("\t\t<key>" + runTarget.Guid + "</key>");
				content.WriteLine("\t\t<dict>");
				content.WriteLine("\t\t\t<key>primary</key>");
				content.WriteLine("\t\t\t<true/>");
				content.WriteLine("\t\t</dict>");
			}
			if (buildTargetGuid != null)
			{
				content.WriteLine("\t\t<key>" + buildTargetGuid + "</key>");
				content.WriteLine("\t\t<dict>");
				content.WriteLine("\t\t\t<key>primary</key>");
				content.WriteLine("\t\t\t<true/>");
				content.WriteLine("\t\t</dict>");
			}
			if (indexTargetGuid != null)
			{
				content.WriteLine("\t\t<key>" + indexTargetGuid + "</key>");
				content.WriteLine("\t\t<dict>");
				content.WriteLine("\t\t\t<key>primary</key>");
				content.WriteLine("\t\t\t<true/>");
				content.WriteLine("\t\t</dict>");
			}
			content.WriteLine("\t</dict>");
			content.WriteLine("</dict>");
			content.WriteLine("</plist>");

			FileReference managementFile = GetUserSchemeManagementFilePath(unrealData.XcodeProjectFileLocation, platform);
			if (!DirectoryReference.Exists(managementFile.Directory))
			{
				DirectoryReference.CreateDirectory(managementFile.Directory);
			}

			File.WriteAllText(managementFile.FullName, content.ToString());
		}

		public static void CleanSchemeFile(UnrealData unrealData, UnrealTargetPlatform? platform)
		{
			// clean this up because we don't want it persisting if we narrow our project list
			DirectoryReference schemeDir = GetProjectSchemeDirectory(unrealData.XcodeProjectFileLocation, platform);

			if (DirectoryReference.Exists(schemeDir))
			{
				DirectoryReference.Delete(schemeDir, true);
			}
		}
	}
}
