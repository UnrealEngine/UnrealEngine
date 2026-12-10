// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using UnrealBuildBase;
using UnrealBuildTool.GDK;

namespace UnrealBuildTool
{
	/// <summary>
	/// Package debugging assistance for MSGameStore (GDK) builds on PC. After a build from Visual Studio this copies the built executable into the installed package
	/// (renamed to match MicrosoftGame.config), launches the package with wdapp using the command line from the active vcxproj configuration,
	/// then attaches the Visual Studio instance that owns the project to the launched process.
	/// 
	/// To enable, add to BuildConfiguration.xml:
	///	    <WindowsPlatform>
    ///	        <bMSGameStorePackageDebuggingAssistance>true</bMSGameStorePackageDebuggingAssistance>
    ///	    </WindowsPlatform>
	///
	/// </summary>
	internal partial class MSGamingDeploy : UEDeployWindows
	{
		/// <summary>
		/// When pressing F5 in Visual Studio, copy the built executable into the installed MSGameStore (GDK) package, launch the package with the debugger command line from the project, and attach Visual Studio to it.
		/// Allows debugging an installed package with a locally built executable.
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform", Name = "bMSGameStorePackageDebuggingAssistance")]
		public bool MSGameStorePackageDebuggingAssistance = false;

		/// <summary>
		/// Logs out additional information during package debugging assistance. Mostly useful for debugging this system
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform", Name = "bMSGameStoreVerboseVSDeployment")]
		public bool MSGameStoreVerboseVSDeployment = false;

		/// <summary>
		/// When the build is not compatible with package debugging assistance (e.g. the package is not installed, or the debugger is remote), carry on and let Visual Studio debug the loose build instead of failing the build.
		/// Beware: it is then easy to spend a long time debugging the loose build without realizing it is not the installed package.
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform", Name = "bMSGameStoreFallbackWhenIncompatible")]
		public bool MSGameStoreFallbackWhenIncompatible = false;

		// properties from the current vcproj configuration
		protected class VCProjProperties
		{
			public string? DebuggerFlavor = null;
			public string? LaunchArguments = null;
			public List<FileReference> ProjectFiles = [];  // the vcxproj files that Visual Studio may have the target open from
		};

		protected VCProjProperties VCProj = new();

		// thrown (after logging the reason) when the build cannot use package debugging assistance, as opposed to the assistance itself failing
		private sealed class IncompatibleBuildException : Exception
		{
			public IncompatibleBuildException() : base(String.Empty)
			{
			}
		}

		public MSGamingDeploy(ILogger logger)
			: base(logger)
		{
			XmlConfig.ApplyTo(this);
		}

		/// <summary>
		/// Whether package debugging assistance is enabled and applies to the given type of target in this build.
		/// </summary>
		public static bool IsAvailable(TargetType type)
		{
			// only for builds from Visual Studio/MSBuild
			if (!Environment.CommandLine.Contains("-FromMsBuild", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}

			// only for targets that can be run as a packaged game
			if (type != TargetType.Game && type != TargetType.Client)
			{
				return false;
			}

			// only if the user has opted in
			return new MSGamingDeploy(NullLogger.Instance).MSGameStorePackageDebuggingAssistance;
		}

		/// <summary>
		/// Prepare the target for deployment. This is done after the executable has been built, including when pressing F5 in Visual Studio.
		/// </summary>
		/// <param name="receipt">Receipt for the target being deployed</param>
		/// <returns>True if successful, false if not</returns>
		public override bool PrepTargetForDeployment(TargetReceipt receipt)
		{
			// Limit to only when built via visual studio/MSBuild, and only for targets that can be run as a packaged game
			if (IsAvailable(receipt.TargetType))
			{
				string baseDirectory = Path.GetFullPath(Path.Combine(receipt.Launch!.Directory.FullName, "../.."));
				FileReference? projectFile = GDKContentOnlyProjectSupport.GetProjectFileFromTargetReceipt(receipt, Logger);

				string customConfig = receipt.AdditionalProperties.FirstOrDefault(x => x.Name == "CustomConfig")?.Value ?? String.Empty;
				PreparePackageDebuggingAssistance(receipt, projectFile, customConfig, baseDirectory);
			}

			return base.PrepTargetForDeployment(receipt);
		}

		private static string GetBuildProductDestinationPath(BuildProduct buildProduct, string baseDirectory, string deployDirectory, FileReference? projectFile)
		{
			string dstFile;
			if (buildProduct.Path.IsUnderDirectory(Unreal.EngineDirectory))
			{
				string relativePath = buildProduct.Path.MakeRelativeTo(Unreal.EngineDirectory.ParentDirectory!);
				dstFile = Path.Combine(deployDirectory, relativePath);
			}
			else if (projectFile != null && buildProduct.Path.IsUnderDirectory(projectFile.Directory))
			{
				string relativePath = buildProduct.Path.MakeRelativeTo(projectFile.Directory);
				dstFile = Path.Combine(deployDirectory, projectFile.GetFileNameWithoutAnyExtensions(), relativePath);
			}
			else
			{
				DirectoryReference dstRoot = DirectoryReference.FromString(baseDirectory)!.ParentDirectory!;
				dstFile = Path.Combine(deployDirectory, buildProduct.Path.MakeRelativeTo(dstRoot));
			}

			return dstFile;
		}

		#region File copy helpers

		/// <summary>
		/// Helper function for copying modified files
		/// </summary>
		protected void CopyFile(string inSource, string inDest)
		{
			FileInfo srcInfo = new(inSource);
			if (srcInfo.Exists)
			{
				FileInfo dstInfo = new(inDest);
				if (dstInfo.Exists)
				{
					if (srcInfo.Length == dstInfo.Length && srcInfo.LastWriteTimeUtc == dstInfo.LastWriteTimeUtc)
					{
						return;
					}

					if (dstInfo.Attributes.HasFlag(FileAttributes.ReadOnly))
					{
						dstInfo.Attributes &= ~FileAttributes.ReadOnly;
					}
				}

				Directory.CreateDirectory(Path.GetDirectoryName(inDest)!);
				srcInfo.CopyTo(inDest, true);
			}
			else
			{
				Logger.LogInformation("{This}: File didn't exist - {File}", this, inSource);
			}
		}
		#endregion

		#region Package Debugging Assistance

		private void PreparePackageDebuggingAssistance(TargetReceipt receipt, FileReference? projectFile, string customConfig, string baseDirectory)
		{
			try
			{
				Logger.LogInformation("------ MSGameStore Package Debugging Assistance ------\n");
				Logger.LogInformation("{HelpText}", HelpText_Disable);

				// the package is found from the project
				if (projectFile == null)
				{
					Logger.LogInformation("\nNo project file was found for {TargetName}. Package debugging assistance requires a project.", receipt.TargetName);
					throw new IncompatibleBuildException();
				}

				// shipping builds do not support -WaitForDebugger, so the debugger can only attach after startup
				bool waitForDebugger = receipt.Configuration != UnrealTargetConfiguration.Shipping;
				if (!waitForDebugger)
				{
					Logger.LogWarning("Shipping builds do not support -WaitForDebugger. The debugger will attach after startup, so the start of the log and early breakpoints will be missed.");
				}

				// read the current configuration
				ParseActiveVCXProj(receipt);
				GDKGameConfigInfo gameConfig = new(GDKGameConfigGenerator.GetPackageFullNameFromProject(receipt.Platform, Logger, projectFile.Directory, receipt.TargetName, customConfig));

				// query current state
				GDKInstalledApp? installedApp = GetCurrentInstalledApp(gameConfig.PackageFamilyName, out List<GDKInstalledApp> allInstalledApps);
				string aumid = GetLaunchAUMID(receipt, projectFile, customConfig, installedApp);
				VerifySettings(receipt, installedApp, aumid, gameConfig.PackageFamilyName, allInstalledApps);

				// prepare for deployment
				CopyRemappedBuildProductsToInstallFolder(receipt, projectFile, baseDirectory, installedApp!, aumid);

				// launch the package and attach the debugger
				int processId = LaunchPackage(aumid, VCProj.LaunchArguments ?? String.Empty, waitForDebugger);
				if (!TryAttachDebugger(processId))
				{
					string runState = waitForDebugger ? "is waiting for a debugger" : "is running";
					throw new Exception($"Could not attach a Visual Studio instance. {receipt.TargetName} {runState} - attach to process {processId} manually.");
				}
			}
			catch (IncompatibleBuildException) when (MSGameStoreFallbackWhenIncompatible)
			{
				// the reason has already been logged
				Logger.LogWarning("\n------ Package Debugging Assistance skipped ------\nThis build is not compatible with package debugging assistance (see above) and bMSGameStoreFallbackWhenIncompatible is set, so Visual Studio will launch the loose {TargetName} build. It will NOT be debugging an installed package.\nRemove bMSGameStoreFallbackWhenIncompatible from BuildConfiguration.xml to make this a build error instead.\n", receipt.TargetName);
				return;
			}
			catch (Exception e)
			{
				Logger.LogError(e, "{Message}\n------ Package Debugging Assistance failed ------ \n\n", e.Message);
				throw new BuildException("Deployment aborted");
			}

			Logger.LogInformation("------ Package Debugging Assistance completed ------");

			// the package is now being debugged, so fail the deployment to stop Visual Studio launching the project's own debug target as well
			throw new BuildException("Visual Studio is now debugging the installed package. This deployment failure is intentional, to prevent Visual Studio launching a second copy of the game.");
		}

		// Use the AUMID for this configuration if it is installed. Otherwise remap onto the first executable listed for the installed package, so (for example) a Test build can be debugged in a Development package.
		private string GetLaunchAUMID(TargetReceipt receipt, FileReference projectFile, string customConfig, GDKInstalledApp? installedApp)
		{
			string aumid = GDKGameConfigGenerator.GetAUMIDFromProject(receipt.Platform, Logger, projectFile.Directory, receipt.Configuration, receipt.Architectures.SingleArchitecture, receipt.TargetName, customConfig);
			List<string>? installedAUMIDs = installedApp?.GameConfig.AUMIDs;
			if (installedAUMIDs != null && installedAUMIDs.Count > 0 && !installedAUMIDs.Contains(aumid, StringComparer.OrdinalIgnoreCase))
			{
				Logger.LogInformation("\t{AUMID} is not installed, so the {Configuration} build will replace the first installed executable {InstalledAUMID}", aumid, receipt.Configuration, installedAUMIDs[0]);
				aumid = installedAUMIDs[0];
			}

			return aumid;
		}

		private void VerifySettings(TargetReceipt receipt, GDKInstalledApp? installedApp, string aumid, string packageFamilyName, List<GDKInstalledApp> allInstalledApps)
		{
			// log the current settings
			if (MSGameStoreVerboseVSDeployment)
			{
				Logger.LogInformation("\tCurrent build");
				Logger.LogInformation("\t\tInstalled App Type={InstalledAppType}", (installedApp == null) ? "not installed" : installedApp.Type.ToString());
				Logger.LogInformation("\t\tInstall folder={InstallFolder}", installedApp?.DeployPath ?? "none");
				Logger.LogInformation("\n");
			}

			// only the local debugger can be assisted - remote debugging would launch and attach on another machine
			if (VCProj.DebuggerFlavor != null && !VCProj.DebuggerFlavor.Equals("WindowsLocalDebugger", StringComparison.Ordinal))
			{
				Logger.LogInformation("\nPackage debugging assistance only supports the Local Windows Debugger, but the {Platform} {Configuration} configuration is set to {DebuggerFlavor}.", receipt.Platform, receipt.Configuration, VCProj.DebuggerFlavor);
				Logger.LogInformation("Remote package debugging is not supported. Set 'Debugger to launch' to 'Local Windows Debugger' in the project's Debugging properties, or disable bMSGameStorePackageDebuggingAssistance.");
				throw new IncompatibleBuildException();
			}

			// the package that provides the AUMID for this target must be installed, because we overwrite its executable
			if (installedApp == null)
			{
				Logger.LogInformation("\n{TargetName} is not installed. Install an MSIXVC package of this project.", receipt.TargetName);
				Logger.LogInformation("\tLooked for package family {PackageFamilyName}. Installed packages:\n\t\t{InstalledPackages}\n", packageFamilyName, allInstalledApps.Count == 0 ? "none" : String.Join("\n\t\t", allInstalledApps.Select(app => $"{app.GameConfig.PackageFamilyName} ({app.Type})")));
				throw new IncompatibleBuildException();
			}

			// prevent deployment / build mismatches
			if (installedApp.Type != GDKInstalledApp.AppType.Packaged)
			{
				Logger.LogInformation("\n{PackageFullName} is registered as {InstalledAppType} from {DeployPath}.", installedApp.GameConfig.PackageFullName, installedApp.Type, installedApp.DeployPath);
				Logger.LogInformation("Package debugging assistance requires an installed (MSIXVC) package, not one registered with wdapp register.");
				throw new IncompatibleBuildException();
			}

			if (installedApp.GameConfig.AUMIDs == null || !installedApp.GameConfig.AUMIDs.Contains(aumid, StringComparer.OrdinalIgnoreCase))
			{
				Logger.LogInformation("\n{AUMID} is not listed in installed {TargetName} : {PackageFamilyName}.", aumid, receipt.TargetName, installedApp.GameConfig.PackageFamilyName);
				Logger.LogInformation("\tInstalled AUMIDs:\n\t\t{AUMIDs}\n", String.Join("\n\t\t", installedApp.GameConfig.AUMIDs ?? []));
				throw new IncompatibleBuildException();
			}
		}

		private void CopyRemappedBuildProductsToInstallFolder(TargetReceipt receipt, FileReference projectFile, string baseDirectory, GDKInstalledApp installedApp, string aumid)
		{
			// prepare executable remapping - the launch executable is deployed with the file name and location to match the installed MicrosoftGame.config
			// NB. wdapp's app list doesn't include executables, so read them from the installed MicrosoftGame.config
			string installFolder = installedApp.DeployPath;
			GDKGameConfigInfo installedConfig = new(FileReference.Combine(new DirectoryReference(installFolder), "MicrosoftGame.config"));
			string? remappedExecutable = installedConfig.GetExecutableForAUMID(aumid)?.Replace('/', '\\');
			if (remappedExecutable == null)
			{
				Logger.LogInformation("\n{AUMID} is not listed in the MicrosoftGame.config of {InstallFolder}.", aumid, installFolder);
				throw new IncompatibleBuildException();
			}

			// only replace executables in the project's binaries folder. Anything else is likely a bootstrap executable in the package root (which launches the real game as a child process), or an OverrideLaunchExe setting
			string binariesFolder = Path.Combine(projectFile.GetFileNameWithoutAnyExtensions(), "Binaries") + Path.DirectorySeparatorChar;
			if (!remappedExecutable.StartsWith(binariesFolder, StringComparison.OrdinalIgnoreCase))
			{
				Logger.LogInformation("\n{AUMID} launches {Executable}, which is not under {BinariesFolder}.", aumid, remappedExecutable, binariesFolder);
				Logger.LogInformation("It is probably a bootstrap executable or an OverrideLaunchExe setting. Package debugging assistance does not support these, as it would overwrite the launcher.");
				Logger.LogInformation("If it is a bootstrap executable, re-run BuildCookRun with -nobootstrapexe to package a build that launches the game executable directly.");
				throw new IncompatibleBuildException();
			}

			// an instance from a previous run may still be running (stopping the debugger detaches from it) and would lock the files we are about to replace
			TerminateRunningExecutable(installedApp.GameConfig.PackageFullName, installFolder, remappedExecutable);

			// copy build products
			foreach (BuildProduct? buildProduct in receipt.BuildProducts.Where(x => x.Path.GetExtension().Equals(".exe", StringComparison.OrdinalIgnoreCase) || x.Path.GetExtension().Equals(".dll", StringComparison.OrdinalIgnoreCase) || x.Path.GetExtension().Equals(".modules", StringComparison.OrdinalIgnoreCase)))
			{
				string srcFile = buildProduct.Path.FullName;
				string dstFile = GetBuildProductDestinationPath(buildProduct, baseDirectory, installFolder, projectFile);
				if (buildProduct.Path == receipt.Launch!)
				{
					// the launch executable goes where the installed MicrosoftGame.config says, which may mean a different file name to the build product
					string remappedFile = Path.Combine(installFolder, remappedExecutable);
					bool remapped = !Path.GetFullPath(remappedFile).Equals(Path.GetFullPath(dstFile), StringComparison.OrdinalIgnoreCase);
					dstFile = remappedFile;
					Logger.LogInformation("\tCopying {Src} to {Dst}{RemapNote}", buildProduct.Path.GetFileName(), Path.GetRelativePath(installFolder, dstFile), remapped ? $" (remapped to match launch AUMID {aumid})" : String.Empty);
				}

				CopyFile(srcFile, dstFile);
			}
		}

		// Terminates any running instance of the executable that is about to be overwritten, and waits for it to exit.
		// NB. when a packaged process is running, the image path is <WindowsApps>\<PackageFullName>\<Executable> and not the C:\XboxGames\... path
		private void TerminateRunningExecutable(string packageFullName, string installFolder, string executable)
		{
			FileReference gdkPackagePath = FileReference.Combine(new DirectoryReference(installFolder), executable);
			FileReference windowsAppsPackagePath = FileReference.Combine(new DirectoryReference(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles)), "WindowsApps", packageFullName, executable);

			// ProcessUtils is noisy (it logs a failed wait and a retry for each process), so only give it the real logger when verbose
			bool terminated = false;
			bool ShouldTerminate(FileReference imageFile)
			{
				bool match = imageFile == gdkPackagePath || imageFile == windowsAppsPackagePath;
				terminated |= match;
				return match;
			}
			ProcessUtils.TerminateProcesses(ShouldTerminate, MSGameStoreVerboseVSDeployment ? Logger : NullLogger.Instance, CancellationToken.None);

			if (terminated)
			{
				Logger.LogInformation("\tTerminated the running instance of {Executable}", executable);
			}
		}

		[GeneratedRegex(@"Process Id:\s*(\d+)")]
		private static partial Regex ProcessIdRegex();

		// launches the package, suspended until a debugger attaches if supported, returning the process id
		private int LaunchPackage(string aumid, string arguments, bool waitForDebugger)
		{
			string waitParam = waitForDebugger ? "-WaitForDebuggerNoBreak " : String.Empty;
			string launchOutput = ExecuteGDKCommand("wdapp.exe", $"launch {aumid} {waitParam}{arguments}".TrimEnd(), out int exitCode, log: MSGameStoreVerboseVSDeployment);
			Match processIdMatch = ProcessIdRegex().Match(launchOutput);
			if (exitCode != 0 || !processIdMatch.Success)
			{
				Logger.LogInformation("\nwdapp launch failure {ExitCode}\n{LaunchOutput}", exitCode, launchOutput);
				throw new Exception(String.Empty);
			}

			int processId = Int32.Parse(processIdMatch.Groups[1].Value);
			Logger.LogInformation("\tLaunched {AUMID} as process {ProcessId}", aumid, processId);
			return processId;
		}

		private GDKInstalledApp? GetCurrentInstalledApp(string appPackageFamilyName, out List<GDKInstalledApp> allInstalledApps)
		{
			// get the list of installed applications
			string appListOutput = ExecuteGDKCommand("wdapp.exe", "list /d /json", out int exitCode, log: false);
			if (exitCode != 0)
			{
				Logger.LogInformation("\nwdapp failure - cannot get installed app list {ExitCode}\n{AppListOutput}", exitCode, appListOutput);
				throw new Exception(String.Empty);
			}
			appListOutput = appListOutput[appListOutput.IndexOf('{', StringComparison.Ordinal)..];

			// see if the app is installed as a package
			allInstalledApps = [.. GDKInstalledApp.ParseAppList(JsonDocument.Parse(appListOutput))];
			return allInstalledApps.FirstOrDefault(app => app.GameConfig.PackageFamilyName.Equals(appPackageFamilyName, StringComparison.OrdinalIgnoreCase));
		}

		#region vcproj parsing helper

		// the Visual Studio platform name for the target's vcxproj configurations. See WindowsProjectGenerator.GetVisualStudioPlatformName
		private static string GetVisualStudioPlatformName(TargetReceipt receipt)
		{
			if (receipt.Platform == UnrealTargetPlatform.Win64)
			{
				UnrealArch architecture = receipt.Architectures.SingleArchitecture;
				if (architecture == UnrealArch.Arm64)
				{
					return "arm64";
				}
				else if (architecture == UnrealArch.Arm64ec)
				{
					return "arm64ec";
				}
			}

			return "x64";
		}

		// ideally this function wouldn't be needed, and VS would pass $(DebuggerFlavor), $(LocalDebuggerCommandArguments) etc. on the nmake command line. However, VS only passes the system default values instead of the values set in the current configuration
		private void ParseActiveVCXProj(TargetReceipt receipt)
		{
			// prepare the condition to search for. Platforms other than Win64 share the x64 VS platform, so their configuration names include the platform (see RequiresDistinctVisualStudioConfigurationName)
			string vcBaseConfiguration = (receipt.Platform != UnrealTargetPlatform.Win64) ? $"{receipt.Platform}_{receipt.Configuration}" : $"{receipt.Configuration}";
			string vcConfiguration = (receipt.TargetType == TargetType.Game) ? vcBaseConfiguration : $"{vcBaseConfiguration}_{receipt.TargetType}";
			string vcCondition = $"'$(Configuration)|$(Platform)'=='{vcConfiguration}|{GetVisualStudioPlatformName(receipt)}'";

			// helper for reading inner text from a collection of elements
			static bool TryGetElementInnerText( IEnumerable<XElement>? xmlPropertyGroups, XNamespace xmlNs, string localName, ref string? innerText )
			{
				string? value = xmlPropertyGroups?.SelectMany( x => x.Descendants(xmlNs+localName) ).FirstOrDefault()?.Value;
				if (!String.IsNullOrEmpty(value))
				{
					innerText = value;
					return true;
				}
				return false;
			}

			// vcxproject files can live under Engine/Intermediate/ or Project/Intermediate if minimal project generation is being used.
			// we don't have a way to detect which sln is being used right now, so we have to use properties from all of them.
			List<string> baseDirectories = [ Unreal.EngineDirectory.FullName ];
			if (receipt.ProjectDir != null)
			{
				baseDirectories.Add(receipt.ProjectDir.ToString());
			}

			// projects with their own targets (e.g. LyraGameMSG) can have a vcxproj per target with its own debugger settings, otherwise there is one named after the project
			string baseFileName = receipt.ProjectFile?.GetFileNameWithoutExtension() ?? "UE";
			if (baseDirectories.Any(dir => File.Exists(Path.Combine(dir, "Intermediate", "ProjectFiles", receipt.TargetName + ".vcxproj"))))
			{
				baseFileName = receipt.TargetName;
			}

			// helper for getting xml elements from a given file
			bool TryReadXmlPropertyGroups( string baseDirectory, string extension, out IEnumerable<XElement> xmlGlobalPropertyGroups, out IEnumerable<XElement> xmlTargetPropertyGroups, out XNamespace xmlNs)
			{
				string vcxProjFile = Path.Combine(baseDirectory, "Intermediate", "ProjectFiles", baseFileName + extension);
				if (File.Exists(vcxProjFile))
				{
					XDocument xmlFile;
					try
					{
						xmlFile = XDocument.Load(vcxProjFile);
					}
					catch (Exception ex)
					{
						throw new Exception($"Cannot read {vcxProjFile}: {ex.Message}", ex);
					}

					if (xmlFile.Root != null)
					{
						// remember the project files so we can find the Visual Studio instance that has them open
						if (extension == ".vcxproj")
						{
							VCProj.ProjectFiles.Add(new FileReference(vcxProjFile));
						}

						xmlNs = xmlFile.Root.GetDefaultNamespace();
						IEnumerable<XElement> xmlPropertyGroups = xmlFile.Root.Descendants(xmlNs+"PropertyGroup");
						xmlGlobalPropertyGroups = xmlPropertyGroups.Where(x => x.Attribute("Condition") == null);				// select all PropertyGroups with no condition
						xmlTargetPropertyGroups = xmlPropertyGroups.Where(x => x.Attribute("Condition")?.Value == vcCondition); // select all PropertyGroups that match the condition
						return xmlGlobalPropertyGroups.Any() || xmlTargetPropertyGroups.Any();
					}
				}

				xmlNs = "";
				xmlGlobalPropertyGroups = [];
				xmlTargetPropertyGroups = [];
				return false;
			}

			// read the vcproj files in increasing priority order
			bool foundConfiguration = false;
			foreach( string extension in new string[] { ".vcxproj", ".vcxproj.user" } )
			{
				foreach (string baseDirectory in baseDirectories)
				{
					if (TryReadXmlPropertyGroups(baseDirectory, extension, out IEnumerable<XElement>? xmlGlobalPropertyGroups, out IEnumerable<XElement>? xmlTargetPropertyGroups, out XNamespace xmlNs))
					{
						foundConfiguration |= xmlTargetPropertyGroups.Any();
						foreach (IEnumerable<XElement>? xmlPropertyGroup in new IEnumerable<XElement>?[] { xmlGlobalPropertyGroups, xmlTargetPropertyGroups })
						{
							TryGetElementInnerText(xmlPropertyGroup, xmlNs, "DebuggerFlavor", ref VCProj.DebuggerFlavor);
							TryGetElementInnerText(xmlPropertyGroup, xmlNs, "LocalDebuggerCommandArguments", ref VCProj.LaunchArguments);
						}
					}
				}
			}

			if (VCProj.ProjectFiles.Count == 0)
			{
				Logger.LogWarning("No {BaseFileName}.vcxproj found under Intermediate/ProjectFiles. The package will be launched without the project's debugger arguments, and the debugger type will not be checked.", baseFileName);
			}

			// the project files must have the configuration we are building, otherwise we would be using the wrong debugger settings
			if (VCProj.ProjectFiles.Count > 0 && !foundConfiguration)
			{
				Logger.LogInformation("\nNone of the {BaseFileName} project files have a configuration matching {Condition}.", baseFileName, vcCondition);
				Logger.LogInformation("Regenerate the project files, or check that the target's platform and architecture are in the solution.");
				throw new IncompatibleBuildException();
			}

			if (VCProj.LaunchArguments != null && VCProj.LaunchArguments.Contains("$(", StringComparison.Ordinal))
			{
				Logger.LogWarning("Debugger command arguments contain unexpanded MSBuild macros: {Arguments}", VCProj.LaunchArguments);
			}

			// write out the final configuration from VC
			if (MSGameStoreVerboseVSDeployment)
			{
				Logger.LogInformation("\tCurrent VCProj Properties:");
				Logger.LogInformation("\t\tCondition={Condition}", vcCondition);
				Logger.LogInformation("\t\tDebuggerFlavor={DebuggerFlavor}", VCProj.DebuggerFlavor);
				Logger.LogInformation("\t\tLaunchArguments={LaunchArguments}", VCProj.LaunchArguments);
				Logger.LogInformation("\t\tProjectFiles={ProjectFiles}", String.Join(";", VCProj.ProjectFiles));
				Logger.LogInformation("\n");
			}
		}
		#endregion

		protected string ExecuteGDKCommand(string command, string args, out int exitCode, bool log = true)
		{
			string sdkCommand = Path.Combine(GDKExports.GetGSDKRoot(), "bin", command);
			return log
				? Utils.RunLocalProcessAndReturnStdOut(sdkCommand, args, Logger, out exitCode)
				: Utils.RunLocalProcessAndReturnStdOut(sdkCommand, args, out exitCode)
				;
		}

		#region verbose multiline help strings

		private static string HelpText_Disable => "To turn off package debugging assistance, set this in BuildConfiguration.xml:\n\n\t<WindowsPlatform>\n\t\t<bMSGameStorePackageDebuggingAssistance>false</bMSGameStorePackageDebuggingAssistance>\n\t</WindowsPlatform>\n";
		#endregion

		#region Visual Studio debugger attach

		// Attaches the Visual Studio instance that has the project open to the given process. This is delegated to a script so that a problem with Visual Studio or COM automation can only fail the attach, never UBT.
		private bool TryAttachDebugger(int processId)
		{
			FileReference scriptFile = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "MSGaming", $"AttachVisualStudio-{processId}.ps1");
			try
			{
				DirectoryReference.CreateDirectory(scriptFile.Directory);
				FileReference.WriteAllText(scriptFile, PowerShellAttachScript);

				string powerShell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
				string arguments = $"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"{scriptFile}\" -ProcessId {processId} -Projects \"{String.Join(';', VCProj.ProjectFiles)}\"";
				Utils.RunLocalProcessAndReturnStdOut(powerShell, arguments, Logger, out int exitCode);
				if (exitCode != 0)
				{
					Logger.LogWarning("Visual Studio attach script failed with exit code {ExitCode}", exitCode);
				}

				return exitCode == 0;
			}
			catch (Exception ex)
			{
				Logger.LogWarning("Could not run the Visual Studio attach script: {Message}", ex.Message);
				return false;
			}
			finally
			{
				try
				{
					FileUtils.ForceDeleteFile(scriptFile);
				}
				catch (Exception)
				{
					// cleanup is best-effort, and failing to clean up must not turn a successful attach into a build failure
				}
			}
		}

		// Finds the Visual Studio instance whose solution lists one of the given projects (or the only instance, if there is just one) through the running object table, and attaches it to the process.
		// Exit codes: 0=attached, 2=no Visual Studio instance, 3=no instance has the project in its solution, 4=process not found
		// NB. Doing this via powershell to avoid pulling DTE assemblies or using dynamic binding in UnrealBuildTool
		private const string PowerShellAttachScript = """
			param([int]$ProcessId, [string]$Projects = '')

			Add-Type -TypeDefinition @"
			using System;
			using System.Collections.Generic;
			using System.Runtime.InteropServices;
			using System.Runtime.InteropServices.ComTypes;
			public static class UERunningObjects
			{
				[DllImport("ole32.dll")] static extern int GetRunningObjectTable(int Reserved, out IRunningObjectTable Table);
				[DllImport("ole32.dll")] static extern int CreateBindCtx(int Reserved, out IBindCtx Context);
				public static List<object> GetVisualStudioInstances()
				{
					List<object> Instances = new List<object>();
					IRunningObjectTable Table;
					IBindCtx Context;
					if (GetRunningObjectTable(0, out Table) != 0 || CreateBindCtx(0, out Context) != 0)
					{
						return Instances;
					}
					IEnumMoniker Monikers;
					Table.EnumRunning(out Monikers);
					IMoniker[] Moniker = new IMoniker[1];
					while (Monikers.Next(1, Moniker, IntPtr.Zero) == 0)
					{
						string DisplayName;
						Moniker[0].GetDisplayName(Context, null, out DisplayName);
						object Instance;
						if (DisplayName.StartsWith("!VisualStudio.DTE") && Table.GetObject(Moniker[0], out Instance) == 0)
						{
							Instances.Add(Instance);
						}
					}
					return Instances;
				}
			}
			"@

			$Paths = @($Projects -split ';' | Where-Object { $_ })
			$Instances = @([UERunningObjects]::GetVisualStudioInstances())
			if ($Instances.Count -eq 0)
			{
				Write-Output 'No running Visual Studio instance found.'
				exit 2
			}

			# prefer the instance whose solution file lists the project. Reading the solution file is much cheaper than walking its projects through COM
			$Dte = $null
			foreach ($Instance in $Instances)
			{
				try
				{
					$SolutionFile = $Instance.Solution.FullName
					$SolutionDir = Split-Path -Parent $SolutionFile
					$SolutionText = [IO.File]::ReadAllText($SolutionFile)
					foreach ($Path in $Paths)
					{
						if ($Path.StartsWith($SolutionDir + '\', [StringComparison]::OrdinalIgnoreCase))
						{
							$Relative = $Path.Substring($SolutionDir.Length + 1)
							if ($SolutionText.IndexOf($Relative, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or $SolutionText.IndexOf($Relative.Replace('\', '/'), [StringComparison]::OrdinalIgnoreCase) -ge 0)
							{
								$Dte = $Instance
							}
						}
					}
				}
				catch
				{
				}
				if ($Dte)
				{
					break
				}
			}

			# if there is only one instance running then assume it is the right one
			if (-not $Dte -and $Instances.Count -eq 1)
			{
				$Dte = $Instances[0]
			}
			if (-not $Dte)
			{
				Write-Output "Found $($Instances.Count) running Visual Studio instances, none with the project in its solution."
				exit 3
			}

			# the process may not be listed immediately, and VS rejects calls while it is busy. Each pass over the process list is slow, so limit by time
			$Deadline = (Get-Date).AddSeconds(20)
			while ((Get-Date) -lt $Deadline)
			{
				try
				{
					$Processes = $Dte.Debugger.LocalProcesses
					for ($Index = 1; $Index -le $Processes.Count; $Index++)
					{
						$Process = $Processes.Item($Index)
						if ($Process.ProcessID -eq $ProcessId)
						{
							$Process.Attach()
							Write-Output "Attached $($Dte.Solution.FullName) to process $ProcessId"
							exit 0
						}
					}
				}
				catch [System.Runtime.InteropServices.COMException]
				{
				}
				Start-Sleep -Milliseconds 250
			}
			Write-Output "Process $ProcessId was not found in Visual Studio."
			exit 4
			""";

		#endregion
		#endregion
	}
}
