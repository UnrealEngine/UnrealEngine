// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class CodeLiteProject : ProjectFile
	{
		readonly FileReference? _onlyGameProject;

		public CodeLiteProject(FileReference initFilePath, DirectoryReference baseDir, FileReference? inOnlyGameProject) : base(initFilePath, baseDir)
		{
			_onlyGameProject = inOnlyGameProject;
		}

		public override bool WriteProjectFile(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			bool success = false;
			string projectNameRaw = ProjectFilePath.GetFileNameWithoutExtension();
			//string ProjectPath = ProjectFilePath.FullName;
			string projectExtension = ProjectFilePath.GetExtension();
			string projectPlatformName = BuildHostPlatform.Current.Platform.ToString();

			// Get the output directory
			string engineRootDirectory = Unreal.EngineDirectory.FullName;

			//
			// Build the working directory of the Game executable.
			//

			string gameWorkingDirectory = "";
			if (_onlyGameProject != null)
			{
				gameWorkingDirectory = Path.Combine(Path.GetDirectoryName(_onlyGameProject.FullName)!, "Binaries", projectPlatformName);
			}
			//
			// Build the working directory of the UnrealEditor executable.
			//
			string unrealEngineEditorWorkingDirectory = Path.Combine(engineRootDirectory, "Binaries", projectPlatformName);

			//
			// Create the folder where the project files goes if it does not exist
			//
			string filePath = Path.GetDirectoryName(ProjectFilePath.FullName)!;
			if ((filePath.Length > 0) && !Directory.Exists(filePath))
			{
				Directory.CreateDirectory(filePath);
			}

			string gameProjectFile = "";
			if (_onlyGameProject != null)
			{
				gameProjectFile = _onlyGameProject.FullName;
			}

			// The generator adds files from parallel tasks, so their order changes from run to run
			SourceFiles.SortBy(x => x.Reference.FullName, StringComparer.Ordinal);

			//
			// Write all targets which will be separate projects.
			//
			foreach (Project target in ProjectTargets)
			{
				string[] tmp = target.ToString()!.Split('.');
				string projectTargetFileName = Path.GetDirectoryName(ProjectFilePath.FullName) + "/" + tmp[0] + projectExtension;
				string targetName = tmp[0];
				TargetType projectTargetType = target.TargetRules!.Type;

				//
				// Create the CodeLites root element.
				//
				XElement codeLiteProject = new("CodeLite_Project");
				XAttribute codeLiteProjectAttributeName = new("Name", targetName);
				codeLiteProject.Add(codeLiteProjectAttributeName);

				//
				// Select only files we want to add.
				// TODO Maybe skipping those files directly in the following foreach loop is faster?
				//
				List<SourceFile> filterSourceFile = SourceFiles.FindAll(s => (
					s.Reference.HasExtension(".h")
					|| s.Reference.HasExtension(".cpp")
					|| s.Reference.HasExtension(".c")
					|| s.Reference.HasExtension(".cs")
					|| s.Reference.HasExtension(".uproject")
					|| s.Reference.HasExtension(".uplugin")
					|| s.Reference.HasExtension(".ini")
					|| s.Reference.HasExtension(".usf")
					|| s.Reference.HasExtension(".ush")
				));

				//
				// Find/Create the correct virtual folder and place the file into it.
				//
				foreach (SourceFile currentFile in filterSourceFile)
				{
					//
					// Try to get the correct relative folder representation for the project.
					//
					string currentFilePath = "";
					// TODO It seems that the full pathname doesn't work for some files like .ini, .usf, .ush
					if ((projectTargetType == TargetType.Client) ||
						(projectTargetType == TargetType.Editor) ||
						(projectTargetType == TargetType.Game) ||
						(projectTargetType == TargetType.Server))
					{
						if (targetName.Equals("UnrealClient", StringComparison.Ordinal) ||
							targetName.Equals("UnrealServer", StringComparison.Ordinal) ||
							targetName.Equals("UnrealGame", StringComparison.Ordinal) ||
							targetName.Equals("UnrealEditor", StringComparison.Ordinal))
						{
							int idx = Unreal.EngineDirectory.FullName.Length;
							currentFilePath = Path.GetDirectoryName(Path.GetFullPath(currentFile.Reference.FullName))!.Substring(idx);
						}
						else
						{
							int idx = Path.GetDirectoryName(currentFile.Reference.FullName)!.IndexOf(projectNameRaw, StringComparison.Ordinal) + projectNameRaw.Length;
							currentFilePath = Path.GetDirectoryName(currentFile.Reference.FullName)!.Substring(idx);
						}
					}
					else if (projectTargetType == TargetType.Program)
					{
						//
						// We do not need all the editors subfolders to show the content. Find the correct programs subfolder.
						//
						int idx = Path.GetDirectoryName(currentFile.Reference.FullName)!.IndexOf(targetName, StringComparison.Ordinal) + targetName.Length;
						currentFilePath = Path.GetDirectoryName(currentFile.Reference.FullName)!.Substring(idx);
					}

					char[] delimiters = ['/', '\\'];
					string[] splitFolders = currentFilePath.Split(delimiters, StringSplitOptions.RemoveEmptyEntries);
					//
					// Set the CodeLite root folder again.
					//
					XElement root = codeLiteProject;

					//
					// Iterate through all XElement virtual folders until we find the right place to put the file.
					// TODO this looks more like a hack to me.
					//
					foreach (string folderName in splitFolders)
					{
						if (String.IsNullOrEmpty(folderName))
						{
							continue;
						}

						//
						// Let's look if there is a virtual folder withint the current XElement.
						//
						IEnumerable<XElement> tests = root.Elements("VirtualDirectory");
						if (!tests.Any())
						{
							//
							// No, then we have to create.
							//
							XElement vf = new("VirtualDirectory");
							XAttribute vfn = new("Name", folderName);
							vf.Add(vfn);
							root.Add(vf);
							root = vf;
						}
						else
						{
							//
							// Yes, then let's find the correct sub XElement.
							//
							bool notfound = true;

							//
							// We have some virtual directories let's find the correct one.
							//
							foreach (XElement element in tests)
							{
								//
								// Look the the following folder
								XAttribute? attribute = element.Attribute("Name");
								if (attribute?.Value == folderName)
								{
									// Ok, we found the folder as subfolder, let's use it.
									root = element;
									notfound = false;
									break;
								}
							}
							//
							// If we are here we didn't find any XElement with that subfolder, then we have to create.
							//
							if (notfound)
							{
								XElement vf = new("VirtualDirectory");
								XAttribute vfn = new("Name", folderName);
								vf.Add(vfn);
								root.Add(vf);
								root = vf;
							}
						}
					}

					//
					// If we are at this point we found the correct XElement folder
					//
					XElement file = new("File");
					XAttribute fileAttribute = new("Name", currentFile.Reference.FullName);
					file.Add(fileAttribute);
					root.Add(file);
				}

				XElement codeLiteSettings = new("Settings");
				codeLiteProject.Add(codeLiteSettings);

				XElement codeLiteGlobalSettings = new("GlobalSettings");
				codeLiteProject.Add(codeLiteGlobalSettings);

				foreach (UnrealTargetConfiguration curConf in inConfigurations)
				{
					XElement codeLiteConfiguration = new("Configuration");
					XAttribute codeLiteConfigurationName = new("Name", curConf.ToString());
					codeLiteConfiguration.Add(codeLiteConfigurationName);

					//
					// Create Configuration General part. 
					//
					XElement codeLiteConfigurationGeneral = new("General");

					//
					// Create the executable filename.
					//
					string executableToRun = "";
					string platformConfiguration = "-" + projectPlatformName + "-" + curConf.ToString();
					if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
					{
						executableToRun = "./" + targetName;
						if ((projectTargetType == TargetType.Game) ||
							(projectTargetType == TargetType.Program))
						{
							if (curConf != UnrealTargetConfiguration.Development)
							{
								executableToRun += platformConfiguration;
							}
						}
						else if (projectTargetType == TargetType.Editor)
						{
							executableToRun = "./UnrealEditor";
							if ((curConf == UnrealTargetConfiguration.Debug) ||
								(curConf == UnrealTargetConfiguration.Shipping) ||
								(curConf == UnrealTargetConfiguration.Test))
							{
								executableToRun += platformConfiguration;
							}
						}
					}
					else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
					{
						executableToRun = "./" + targetName;
						if ((projectTargetType == TargetType.Game) || (projectTargetType == TargetType.Program))
						{
							if (curConf != UnrealTargetConfiguration.Development)
							{
								executableToRun += platformConfiguration;
							}
							executableToRun += ".app/Contents/MacOS/" + targetName;
							if (curConf != UnrealTargetConfiguration.Development)
							{
								executableToRun += platformConfiguration;
							}
						}
						else if (projectTargetType == TargetType.Editor)
						{
							executableToRun = "./UnrealEditor";
							if ((curConf == UnrealTargetConfiguration.Debug) ||
								(curConf == UnrealTargetConfiguration.Shipping) ||
								(curConf == UnrealTargetConfiguration.Test))
							{
								executableToRun += platformConfiguration;
							}
							executableToRun += ".app/Contents/MacOS/UnrealEditor";
							if ((curConf != UnrealTargetConfiguration.Development) && (curConf != UnrealTargetConfiguration.DebugGame))
							{
								executableToRun += platformConfiguration;
							}
						}
					}
					else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
					{
						executableToRun = targetName;
						if ((projectTargetType == TargetType.Game) || (projectTargetType == TargetType.Program))
						{
							if (curConf != UnrealTargetConfiguration.Development)
							{
								executableToRun += platformConfiguration;
							}
						}
						else if (projectTargetType == TargetType.Editor)
						{
							executableToRun = "UnrealEditor";
							if ((curConf == UnrealTargetConfiguration.Debug) ||
								(curConf == UnrealTargetConfiguration.Shipping) ||
								(curConf == UnrealTargetConfiguration.Test))
							{
								executableToRun += platformConfiguration;
							}
						}

						executableToRun += ".exe";

					}
					else
					{
						throw new BuildException("Unsupported platform.");
					}

					// Is this project a Game type?
					XAttribute generalExecutableToRun = new("Command", executableToRun);
					if (projectTargetType == TargetType.Game)
					{
						if (curConf.ToString().Contains("Debug", StringComparison.Ordinal))
						{
							string commandArguments = " -debug";
							XAttribute generalExecutableToRunArguments = new("CommandArguments", commandArguments);
							codeLiteConfigurationGeneral.Add(generalExecutableToRunArguments);
						}
						if (targetName.Equals("UnrealGame", StringComparison.Ordinal))
						{
							XAttribute generalExecutableWorkingDirectory = new("WorkingDirectory", unrealEngineEditorWorkingDirectory);
							codeLiteConfigurationGeneral.Add(generalExecutableWorkingDirectory);
						}
						else
						{
							XAttribute generalExecutableWorkingDirectory = new("WorkingDirectory", gameWorkingDirectory);
							codeLiteConfigurationGeneral.Add(generalExecutableWorkingDirectory);
						}
					}
					else if (projectTargetType == TargetType.Editor)
					{
						if (targetName != "UnrealEditor" && !String.IsNullOrEmpty(gameProjectFile))
						{
							string commandArguments = "\"" + gameProjectFile + "\"" + " -game";
							XAttribute commandArgumentsAttribute = new("CommandArguments", commandArguments);
							codeLiteConfigurationGeneral.Add(commandArgumentsAttribute);
						}
						XAttribute workingDirectory = new("WorkingDirectory", unrealEngineEditorWorkingDirectory);
						codeLiteConfigurationGeneral.Add(workingDirectory);
					}
					else if (projectTargetType == TargetType.Program)
					{
						XAttribute workingDirectory = new("WorkingDirectory", unrealEngineEditorWorkingDirectory);
						codeLiteConfigurationGeneral.Add(workingDirectory);
					}
					else if (projectTargetType == TargetType.Client)
					{
						XAttribute workingDirectory = new("WorkingDirectory", unrealEngineEditorWorkingDirectory);
						codeLiteConfigurationGeneral.Add(workingDirectory);
					}
					else if (projectTargetType == TargetType.Server)
					{
						XAttribute workingDirectory = new("WorkingDirectory", unrealEngineEditorWorkingDirectory);
						codeLiteConfigurationGeneral.Add(workingDirectory);
					}
					codeLiteConfigurationGeneral.Add(generalExecutableToRun);

					codeLiteConfiguration.Add(codeLiteConfigurationGeneral);

					//
					// End of Create Configuration General part. 
					//

					//
					// Create Configuration Custom Build part. 
					//
					XElement codeLiteConfigurationCustomBuild = new("CustomBuild");
					codeLiteConfiguration.Add(codeLiteConfigurationGeneral);
					XAttribute codeLiteConfigurationCustomBuildEnabled = new("Enabled", "yes");
					codeLiteConfigurationCustomBuild.Add(codeLiteConfigurationCustomBuildEnabled);

					//
					// Add the working directory for the custom build commands.
					//
					XElement customBuildWorkingDirectory = new("WorkingDirectory");
					XText custuomBuildWorkingDirectory = new(Unreal.UnrealBuildToolDllPath.Directory.FullName);
					customBuildWorkingDirectory.Add(custuomBuildWorkingDirectory);
					codeLiteConfigurationCustomBuild.Add(customBuildWorkingDirectory);

					//
					// End of Add the working directory for the custom build commands.
					//

					//
					// Make Build Target.
					//
					XElement customBuildCommand = new("BuildCommand");
					codeLiteConfigurationCustomBuild.Add(customBuildCommand);

					string buildTarget = BuildScriptArguments.GetTargetArguments(targetName, BuildHostPlatform.Current.Platform, curConf);
					if (BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Win64)
					{
						buildTarget = BuildScriptResolver.GetScript(BuildScriptKind.Build, BuildHostPlatform.Current.Platform).FullName + " " + buildTarget;
					}
					else
					{
						buildTarget = $"{Unreal.DotnetPath} \"{Unreal.UnrealBuildToolDllPath}\" {buildTarget}";
					}

					if (gameProjectFile.Length > 0)
					{
						buildTarget += " -project=" + "\"" + gameProjectFile + "\"";
					}

					XText commandLine = new(buildTarget);
					customBuildCommand.Add(commandLine);

					//
					// End of Make Build Target
					//

					//
					// Clean Build Target.
					//
					XElement customCleanCommand = new("CleanCommand");
					codeLiteConfigurationCustomBuild.Add(customCleanCommand);

					string cleanTarget = buildTarget + " " + BuildScriptArguments.GetFlagArguments(BuildScriptFlags.Clean);
					XText cleanCommandLine = new(cleanTarget);

					customCleanCommand.Add(cleanCommandLine);

					//
					// End of Clean Build Target.
					//

					//
					// Rebuild Build Target.
					//
					XElement customRebuildCommand = new("RebuildCommand");
					codeLiteConfigurationCustomBuild.Add(customRebuildCommand);

					string rebuildTarget = cleanTarget + "\n" + buildTarget;
					XText rebuildCommandLine = new(rebuildTarget);

					customRebuildCommand.Add(rebuildCommandLine);

					//
					// End of Clean Build Target.
					//

					//
					// Some other fun Custom Targets.
					//
					if (projectTargetType == TargetType.Game)
					{
						string cookGameCommandLine = "dotnet AutomationTool.dll BuildCookRun ";

						// Projects filename
						if (_onlyGameProject != null)
						{
							cookGameCommandLine += "-project=\"" + _onlyGameProject.FullName + "\" ";
						}

						// Disables Perforce functionality 
						cookGameCommandLine += "-noP4 ";

						// Do not kill any spawned processes on exit
						cookGameCommandLine += "-nokill ";
						cookGameCommandLine += "-clientconfig=" + curConf.ToString() + " ";
						cookGameCommandLine += "-serverconfig=" + curConf.ToString() + " ";
						cookGameCommandLine += "-platform=" + projectPlatformName + " ";
						cookGameCommandLine += "-targetplatform=" + projectPlatformName + " "; // TODO Maybe I can add all the supported one.
						cookGameCommandLine += "-nocompile ";
						cookGameCommandLine += "-compressed -stage -deploy";

						//
						// Cook Game.
						//
						XElement cookGame = new("Target");
						XAttribute cookGameName = new("Name", "Cook Game");
						XText cookGameCommand = new(cookGameCommandLine + " -cook");
						cookGame.Add(cookGameName);
						cookGame.Add(cookGameCommand);
						codeLiteConfigurationCustomBuild.Add(cookGame);

						XElement cookGameOnTheFly = new("Target");
						XAttribute cookGameNameOnTheFlyName = new("Name", "Cook Game on the fly");
						XText cookGameOnTheFlyCommand = new(cookGameCommandLine + " -cookonthefly");
						cookGameOnTheFly.Add(cookGameNameOnTheFlyName);
						cookGameOnTheFly.Add(cookGameOnTheFlyCommand);
						codeLiteConfigurationCustomBuild.Add(cookGameOnTheFly);

						XElement skipCook = new("Target");
						XAttribute skipCookName = new("Name", "Skip Cook Game");
						XText skipCookCommand = new(cookGameCommandLine + " -skipcook");
						skipCook.Add(skipCookName);
						skipCook.Add(skipCookCommand);
						codeLiteConfigurationCustomBuild.Add(skipCook);

					}
					//
					// End of Some other fun Custom Targets.
					//
					codeLiteConfiguration.Add(codeLiteConfigurationCustomBuild);

					//
					// End of Create Configuration Custom Build part. 
					//

					codeLiteSettings.Add(codeLiteConfiguration);
				}

				codeLiteSettings.Add(codeLiteGlobalSettings);

				//
				// Save the XML file.
				//
				codeLiteProject.Save(projectTargetFileName);

				success = true;
			}
			return success;
		}
	}
}
