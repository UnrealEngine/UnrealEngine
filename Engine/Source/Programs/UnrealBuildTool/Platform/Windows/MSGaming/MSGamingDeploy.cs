// Copyright Epic Games, Inc. All Rights Reserved.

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
	partial class MSGamingDeploy : UEDeployWindows
	{
		/// <summary>
		/// When pressing F5 in Visual Studio, copy the built executable into the installed MSGameStore (GDK) package, launch the package with the debugger command line from the project, and attach Visual Studio to it.
		/// Allows debugging an installed package with a locally built executable.
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		public bool bMSGameStorePackageDebuggingAssistance = false;

		/// <summary>
		/// Logs out additional information during package debugging assistance. Mostly useful for debugging this system
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		public bool bMSGameStoreVerboseVSDeployment = false;

		/// <summary>
		/// When the build is not compatible with package debugging assistance (e.g. the package is not installed, or the debugger is remote), carry on and let Visual Studio debug the loose build instead of failing the build.
		/// Beware: it is then easy to spend a long time debugging the loose build without realizing it is not the installed package.
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		public bool bMSGameStoreFallbackWhenIncompatible = false;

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

		public MSGamingDeploy(ILogger Logger)
			: base(Logger)
		{
			XmlConfig.ApplyTo(this);
		}

		/// <summary>
		/// Whether package debugging assistance is enabled and applies to the given type of target in this build.
		/// </summary>
		public static bool IsAvailable(TargetType Type)
		{
			// only for builds from Visual Studio/MSBuild
			if (!Environment.CommandLine.Contains("-FromMsBuild", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}

			// only for targets that can be run as a packaged game
			if (Type != TargetType.Game && Type != TargetType.Client)
			{
				return false;
			}

			// only if the user has opted in
			return new MSGamingDeploy(NullLogger.Instance).bMSGameStorePackageDebuggingAssistance;
		}

		/// <summary>
		/// Prepare the target for deployment. This is done after the executable has been built, including when pressing F5 in Visual Studio.
		/// </summary>
		/// <param name="Receipt">Receipt for the target being deployed</param>
		/// <returns>True if successful, false if not</returns>
		public override bool PrepTargetForDeployment(TargetReceipt Receipt)
		{
			// Limit to only when built via visual studio/MSBuild, and only for targets that can be run as a packaged game
			if (IsAvailable(Receipt.TargetType))
			{
				string BaseDirectory = Path.GetFullPath(Path.Combine(Receipt.Launch!.Directory.FullName, "../.."));
				FileReference? ProjectFile = GDKContentOnlyProjectSupport.GetProjectFileFromTargetReceipt(Receipt, Logger);

				string CustomConfig = Receipt.AdditionalProperties.FirstOrDefault(X => X.Name == "CustomConfig")?.Value ?? String.Empty;
				PreparePackageDebuggingAssistance(Receipt, ProjectFile, CustomConfig, BaseDirectory);
			}

			return base.PrepTargetForDeployment(Receipt);
		}

		private static string GetBuildProductDestinationPath(BuildProduct BuildProduct, string BaseDirectory, string DeployDirectory, FileReference? ProjectFile)
		{
			string DstFile;
			if (BuildProduct.Path.IsUnderDirectory(Unreal.EngineDirectory))
			{
				string RelativePath = BuildProduct.Path.MakeRelativeTo(Unreal.EngineDirectory.ParentDirectory!);
				DstFile = Path.Combine(DeployDirectory, RelativePath);
			}
			else if (ProjectFile != null && BuildProduct.Path.IsUnderDirectory(ProjectFile.Directory))
			{
				string RelativePath = BuildProduct.Path.MakeRelativeTo(ProjectFile.Directory);
				DstFile = Path.Combine(DeployDirectory, ProjectFile.GetFileNameWithoutAnyExtensions(), RelativePath);
			}
			else
			{
				DirectoryReference DstRoot = DirectoryReference.FromString(BaseDirectory)!.ParentDirectory!;
				DstFile = Path.Combine(DeployDirectory, BuildProduct.Path.MakeRelativeTo(DstRoot));
			}

			return DstFile;
		}

		#region File copy helpers

		/// <summary>
		/// Helper function for copying modified files
		/// </summary>
		protected void CopyFile(string InSource, string InDest)
		{
			FileInfo SrcInfo = new FileInfo(InSource);
			if (SrcInfo.Exists)
			{
				FileInfo DstInfo = new FileInfo(InDest);
				if (DstInfo.Exists)
				{
					if (SrcInfo.Length == DstInfo.Length && SrcInfo.LastWriteTimeUtc == DstInfo.LastWriteTimeUtc)
					{
						return;
					}

					if (DstInfo.Attributes.HasFlag(FileAttributes.ReadOnly))
					{
						DstInfo.Attributes &= ~FileAttributes.ReadOnly;
					}
				}

				Directory.CreateDirectory(Path.GetDirectoryName(InDest)!);
				SrcInfo.CopyTo(InDest, true);
			}
			else
			{
				Logger.LogInformation("{This}: File didn't exist - {File}", this, InSource);
			}
		}
		#endregion

		#region Package Debugging Assistance

		private void PreparePackageDebuggingAssistance(TargetReceipt Receipt, FileReference? ProjectFile, string CustomConfig, string BaseDirectory)
		{
			try
			{
				Logger.LogInformation("------ MSGameStore Package Debugging Assistance ------\n");
				Logger.LogInformation("{HelpText}", HelpText_Disable);

				// the package is found from the project
				if (ProjectFile == null)
				{
					Logger.LogInformation("\nNo project file was found for {TargetName}. Package debugging assistance requires a project.", Receipt.TargetName);
					throw new IncompatibleBuildException();
				}

				// shipping builds do not support -WaitForDebugger, so the debugger can only attach after startup
				bool bWaitForDebugger = Receipt.Configuration != UnrealTargetConfiguration.Shipping;
				if (!bWaitForDebugger)
				{
					Logger.LogWarning("Shipping builds do not support -WaitForDebugger. The debugger will attach after startup, so the start of the log and early breakpoints will be missed.");
				}

				// read the current configuration
				ParseActiveVCXProj(Receipt);
				GDKGameConfigInfo GameConfig = new(GDKGameConfigGenerator.GetPackageFullNameFromProject(Receipt.Platform, Logger, ProjectFile.Directory, Receipt.TargetName, CustomConfig));

				// query current state
				GDKInstalledApp? InstalledApp = GetCurrentInstalledApp(GameConfig.PackageFamilyName, out List<GDKInstalledApp> AllInstalledApps);
				string AUMID = GetLaunchAUMID(Receipt, ProjectFile, CustomConfig, InstalledApp);
				VerifySettings(Receipt, InstalledApp, AUMID, GameConfig.PackageFamilyName, AllInstalledApps);

				// prepare for deployment
				CopyRemappedBuildProductsToInstallFolder(Receipt, ProjectFile, BaseDirectory, InstalledApp!, AUMID);

				// launch the package and attach the debugger
				int ProcessId = LaunchPackage(AUMID, VCProj.LaunchArguments ?? String.Empty, bWaitForDebugger);
				if (!TryAttachDebugger(ProcessId))
				{
					string RunState = bWaitForDebugger ? "is waiting for a debugger" : "is running";
					throw new Exception($"Could not attach a Visual Studio instance. {Receipt.TargetName} {RunState} - attach to process {ProcessId} manually.");
				}
			}
			catch (IncompatibleBuildException) when (bMSGameStoreFallbackWhenIncompatible)
			{
				// the reason has already been logged
				Logger.LogWarning("\n------ Package Debugging Assistance skipped ------\nThis build is not compatible with package debugging assistance (see above) and bMSGameStoreFallbackWhenIncompatible is set, so Visual Studio will launch the loose {TargetName} build. It will NOT be debugging an installed package.\nRemove bMSGameStoreFallbackWhenIncompatible from BuildConfiguration.xml to make this a build error instead.\n", Receipt.TargetName);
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
		private string GetLaunchAUMID(TargetReceipt Receipt, FileReference ProjectFile, string CustomConfig, GDKInstalledApp? InstalledApp)
		{
			string AUMID = GDKGameConfigGenerator.GetAUMIDFromProject(Receipt.Platform, Logger, ProjectFile.Directory, Receipt.Configuration, Receipt.Architectures.SingleArchitecture, Receipt.TargetName, CustomConfig);
			List<string>? InstalledAUMIDs = InstalledApp?.GameConfig.AUMIDs;
			if (InstalledAUMIDs != null && InstalledAUMIDs.Count > 0 && !InstalledAUMIDs.Contains(AUMID, StringComparer.OrdinalIgnoreCase))
			{
				Logger.LogInformation("\t{AUMID} is not installed, so the {Configuration} build will replace the first installed executable {InstalledAUMID}", AUMID, Receipt.Configuration, InstalledAUMIDs[0]);
				AUMID = InstalledAUMIDs[0];
			}

			return AUMID;
		}

		private void VerifySettings(TargetReceipt Receipt, GDKInstalledApp? InstalledApp, string AUMID, string PackageFamilyName, List<GDKInstalledApp> AllInstalledApps)
		{
			// log the current settings
			if (bMSGameStoreVerboseVSDeployment)
			{
				Logger.LogInformation("\tCurrent build");
				Logger.LogInformation("\t\tInstalled App Type={InstalledAppType}", (InstalledApp == null) ? "not installed" : InstalledApp.Type.ToString());
				Logger.LogInformation("\t\tInstall folder={InstallFolder}", InstalledApp?.DeployPath ?? "none");
				Logger.LogInformation("\n");
			}

			// only the local debugger can be assisted - remote debugging would launch and attach on another machine
			if (VCProj.DebuggerFlavor != null && !VCProj.DebuggerFlavor.Equals("WindowsLocalDebugger", StringComparison.Ordinal))
			{
				Logger.LogInformation("\nPackage debugging assistance only supports the Local Windows Debugger, but the {Platform} {Configuration} configuration is set to {DebuggerFlavor}.", Receipt.Platform, Receipt.Configuration, VCProj.DebuggerFlavor);
				Logger.LogInformation("Remote package debugging is not supported. Set 'Debugger to launch' to 'Local Windows Debugger' in the project's Debugging properties, or disable bMSGameStorePackageDebuggingAssistance.");
				throw new IncompatibleBuildException();
			}

			// the package that provides the AUMID for this target must be installed, because we overwrite its executable
			if (InstalledApp == null)
			{
				Logger.LogInformation("\n{TargetName} is not installed. Install an MSIXVC package of this project.", Receipt.TargetName);
				Logger.LogInformation("\tLooked for package family {PackageFamilyName}. Installed packages:\n\t\t{InstalledPackages}\n", PackageFamilyName, AllInstalledApps.Count == 0 ? "none" : String.Join("\n\t\t", AllInstalledApps.Select(App => $"{App.GameConfig.PackageFamilyName} ({App.Type})")));
				throw new IncompatibleBuildException();
			}

			// prevent deployment / build mismatches
			if (InstalledApp.Type != GDKInstalledApp.AppType.Packaged)
			{
				Logger.LogInformation("\n{PackageFullName} is registered as {InstalledAppType} from {DeployPath}.", InstalledApp.GameConfig.PackageFullName, InstalledApp.Type, InstalledApp.DeployPath);
				Logger.LogInformation("Package debugging assistance requires an installed (MSIXVC) package, not one registered with wdapp register.");
				throw new IncompatibleBuildException();
			}

			if (InstalledApp.GameConfig.AUMIDs == null || !InstalledApp.GameConfig.AUMIDs.Contains(AUMID, StringComparer.OrdinalIgnoreCase))
			{
				Logger.LogInformation("\n{AUMID} is not listed in installed {TargetName} : {PackageFamilyName}.", AUMID, Receipt.TargetName, InstalledApp.GameConfig.PackageFamilyName);
				Logger.LogInformation("\tInstalled AUMIDs:\n\t\t{AUMIDs}\n", String.Join("\n\t\t", InstalledApp.GameConfig.AUMIDs ?? []));
				throw new IncompatibleBuildException();
			}
		}

		private void CopyRemappedBuildProductsToInstallFolder(TargetReceipt Receipt, FileReference ProjectFile, string BaseDirectory, GDKInstalledApp InstalledApp, string AUMID)
		{
			// prepare executable remapping - the launch executable is deployed with the file name and location to match the installed MicrosoftGame.config
			// NB. wdapp's app list doesn't include executables, so read them from the installed MicrosoftGame.config
			string InstallFolder = InstalledApp.DeployPath;
			GDKGameConfigInfo InstalledConfig = new(FileReference.Combine(new DirectoryReference(InstallFolder), "MicrosoftGame.config"));
			string? RemappedExecutable = InstalledConfig.GetExecutableForAUMID(AUMID)?.Replace('/', '\\');
			if (RemappedExecutable == null)
			{
				Logger.LogInformation("\n{AUMID} is not listed in the MicrosoftGame.config of {InstallFolder}.", AUMID, InstallFolder);
				throw new IncompatibleBuildException();
			}

			// only replace executables in the project's binaries folder. Anything else is likely a bootstrap executable in the package root (which launches the real game as a child process), or an OverrideLaunchExe setting
			string BinariesFolder = Path.Combine(ProjectFile.GetFileNameWithoutAnyExtensions(), "Binaries") + Path.DirectorySeparatorChar;
			if (!RemappedExecutable.StartsWith(BinariesFolder, StringComparison.OrdinalIgnoreCase))
			{
				Logger.LogInformation("\n{AUMID} launches {Executable}, which is not under {BinariesFolder}.", AUMID, RemappedExecutable, BinariesFolder);
				Logger.LogInformation("It is probably a bootstrap executable or an OverrideLaunchExe setting. Package debugging assistance does not support these, as it would overwrite the launcher.");
				Logger.LogInformation("If it is a bootstrap executable, re-run BuildCookRun with -nobootstrapexe to package a build that launches the game executable directly.");
				throw new IncompatibleBuildException();
			}

			// an instance from a previous run may still be running (stopping the debugger detaches from it) and would lock the files we are about to replace
			TerminateRunningExecutable(InstalledApp.GameConfig.PackageFullName, InstallFolder, RemappedExecutable);

			// copy build products
			foreach (BuildProduct? BuildProduct in Receipt.BuildProducts.Where(X => X.Path.GetExtension().Equals(".exe", StringComparison.OrdinalIgnoreCase) || X.Path.GetExtension().Equals(".dll", StringComparison.OrdinalIgnoreCase) || X.Path.GetExtension().Equals(".modules", StringComparison.OrdinalIgnoreCase)))
			{
				string SrcFile = BuildProduct.Path.FullName;
				string DstFile = GetBuildProductDestinationPath(BuildProduct, BaseDirectory, InstallFolder, ProjectFile);
				if (BuildProduct.Path == Receipt.Launch!)
				{
					// the launch executable goes where the installed MicrosoftGame.config says, which may mean a different file name to the build product
					string RemappedFile = Path.Combine(InstallFolder, RemappedExecutable);
					bool bRemapped = !Path.GetFullPath(RemappedFile).Equals(Path.GetFullPath(DstFile), StringComparison.OrdinalIgnoreCase);
					DstFile = RemappedFile;
					Logger.LogInformation("\tCopying {Src} to {Dst}{RemapNote}", BuildProduct.Path.GetFileName(), Path.GetRelativePath(InstallFolder, DstFile), bRemapped ? $" (remapped to match launch AUMID {AUMID})" : String.Empty);
				}

				CopyFile(SrcFile, DstFile);
			}
		}

		// Terminates any running instance of the executable that is about to be overwritten, and waits for it to exit.
		// NB. when a packaged process is running, the image path is <WindowsApps>\<PackageFullName>\<Executable> and not the C:\XboxGames\... path
		private void TerminateRunningExecutable(string PackageFullName, string InstallFolder, string Executable)
		{
			FileReference GDKPackagePath = FileReference.Combine(new DirectoryReference(InstallFolder), Executable);
			FileReference WindowsAppsPackagePath = FileReference.Combine(new DirectoryReference(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles)), "WindowsApps", PackageFullName, Executable);

			// ProcessUtils is noisy (it logs a failed wait and a retry for each process), so only give it the real logger when verbose
			bool bTerminated = false;
			bool ShouldTerminate(FileReference ImageFile)
			{
				bool bMatch = ImageFile == GDKPackagePath || ImageFile == WindowsAppsPackagePath;
				bTerminated |= bMatch;
				return bMatch;
			}
			ProcessUtils.TerminateProcesses(ShouldTerminate, bMSGameStoreVerboseVSDeployment ? Logger : NullLogger.Instance, CancellationToken.None);

			if (bTerminated)
			{
				Logger.LogInformation("\tTerminated the running instance of {Executable}", Executable);
			}
		}

		[GeneratedRegex(@"Process Id:\s*(\d+)")]
		private static partial Regex ProcessIdRegex();

		// launches the package, suspended until a debugger attaches if supported, returning the process id
		private int LaunchPackage(string AUMID, string Arguments, bool bWaitForDebugger)
		{
			string WaitParam = bWaitForDebugger ? "-WaitForDebuggerNoBreak " : String.Empty;
			string LaunchOutput = ExecuteGDKCommand("wdapp.exe", $"launch {AUMID} {WaitParam}{Arguments}".TrimEnd(), out int ExitCode, bLog: bMSGameStoreVerboseVSDeployment);
			Match ProcessIdMatch = ProcessIdRegex().Match(LaunchOutput);
			if (ExitCode != 0 || !ProcessIdMatch.Success)
			{
				Logger.LogInformation("\nwdapp launch failure {ExitCode}\n{LaunchOutput}", ExitCode, LaunchOutput);
				throw new Exception(String.Empty);
			}

			int ProcessId = Int32.Parse(ProcessIdMatch.Groups[1].Value);
			Logger.LogInformation("\tLaunched {AUMID} as process {ProcessId}", AUMID, ProcessId);
			return ProcessId;
		}

		private GDKInstalledApp? GetCurrentInstalledApp(string AppPackageFamilyName, out List<GDKInstalledApp> AllInstalledApps)
		{
			// get the list of installed applications
			string AppListOutput = ExecuteGDKCommand("wdapp.exe", "list /d /json", out int ExitCode, bLog: false);
			if (ExitCode != 0)
			{
				Logger.LogInformation("\nwdapp failure - cannot get installed app list {ExitCode}\n{AppListOutput}", ExitCode, AppListOutput);
				throw new Exception(String.Empty);
			}
			AppListOutput = AppListOutput[AppListOutput.IndexOf('{', StringComparison.Ordinal)..];

			// see if the app is installed as a package
			AllInstalledApps = GDKInstalledApp.ParseAppList(JsonDocument.Parse(AppListOutput)).ToList();
			return AllInstalledApps.FirstOrDefault(App => App.GameConfig.PackageFamilyName.Equals(AppPackageFamilyName, StringComparison.OrdinalIgnoreCase));
		}

		#region vcproj parsing helper

		// the Visual Studio platform name for the target's vcxproj configurations. See WindowsProjectGenerator.GetVisualStudioPlatformName
		private static string GetVisualStudioPlatformName(TargetReceipt Receipt)
		{
			if (Receipt.Platform == UnrealTargetPlatform.Win64)
			{
				UnrealArch Architecture = Receipt.Architectures.SingleArchitecture;
				if (Architecture == UnrealArch.Arm64)
				{
					return "arm64";
				}
				else if (Architecture == UnrealArch.Arm64ec)
				{
					return "arm64ec";
				}
			}

			return "x64";
		}

		// ideally this function wouldn't be needed, and VS would pass $(DebuggerFlavor), $(LocalDebuggerCommandArguments) etc. on the nmake command line. However, VS only passes the system default values instead of the values set in the current configuration
		private void ParseActiveVCXProj(TargetReceipt Receipt)
		{
			// prepare the condition to search for. Platforms other than Win64 share the x64 VS platform, so their configuration names include the platform (see RequiresDistinctVisualStudioConfigurationName)
			string VCBaseConfiguration = (Receipt.Platform != UnrealTargetPlatform.Win64) ? $"{Receipt.Platform}_{Receipt.Configuration}" : $"{Receipt.Configuration}";
			string VCConfiguration = (Receipt.TargetType == TargetType.Game) ? VCBaseConfiguration : $"{VCBaseConfiguration}_{Receipt.TargetType}";
			string VCCondition = $"'$(Configuration)|$(Platform)'=='{VCConfiguration}|{GetVisualStudioPlatformName(Receipt)}'";

			// helper for reading inner text from a collection of elements
			static bool TryGetElementInnerText( IEnumerable<XElement>? XmlPropertyGroups, XNamespace XmlNs, string LocalName, ref string? InnerText )
			{
				string? Value = XmlPropertyGroups?.SelectMany( X => X.Descendants(XmlNs+LocalName) ).FirstOrDefault()?.Value;
				if (!String.IsNullOrEmpty(Value))
				{
					InnerText = Value;
					return true;
				}
				return false;
			}

			// vcxproject files can live under Engine/Intermediate/ or Project/Intermediate if minimal project generation is being used.
			// we don't have a way to detect which sln is being used right now, so we have to use properties from all of them.
			List<string> BaseDirectories = [ Unreal.EngineDirectory.FullName ];
			if (Receipt.ProjectDir != null)
			{
				BaseDirectories.Add(Receipt.ProjectDir.ToString());
			}

			// projects with their own targets (e.g. LyraGameMSG) can have a vcxproj per target with its own debugger settings, otherwise there is one named after the project
			string BaseFileName = Receipt.ProjectFile?.GetFileNameWithoutExtension() ?? "UE";
			if (BaseDirectories.Any(Dir => File.Exists(Path.Combine(Dir, "Intermediate", "ProjectFiles", Receipt.TargetName + ".vcxproj"))))
			{
				BaseFileName = Receipt.TargetName;
			}

			// helper for getting xml elements from a given file
			bool TryReadXmlPropertyGroups( string BaseDirectory, string Extension, out IEnumerable<XElement> XmlGlobalPropertyGroups, out IEnumerable<XElement> XmlTargetPropertyGroups, out XNamespace XmlNs)
			{
				string VCXProjFile = Path.Combine(BaseDirectory, "Intermediate", "ProjectFiles", BaseFileName + Extension);
				if (File.Exists(VCXProjFile))
				{
					XDocument XmlFile;
					try
					{
						XmlFile = XDocument.Load(VCXProjFile);
					}
					catch (Exception Ex)
					{
						throw new Exception($"Cannot read {VCXProjFile}: {Ex.Message}", Ex);
					}

					if (XmlFile.Root != null)
					{
						// remember the project files so we can find the Visual Studio instance that has them open
						if (Extension == ".vcxproj")
						{
							VCProj.ProjectFiles.Add(new FileReference(VCXProjFile));
						}

						XmlNs = XmlFile.Root.GetDefaultNamespace();
						IEnumerable<XElement> XmlPropertyGroups = XmlFile.Root.Descendants(XmlNs+"PropertyGroup");
						XmlGlobalPropertyGroups = XmlPropertyGroups.Where(X => X.Attribute("Condition") == null);				// select all PropertyGroups with no condition
						XmlTargetPropertyGroups = XmlPropertyGroups.Where(X => X.Attribute("Condition")?.Value == VCCondition); // select all PropertyGroups that match the condition
						return XmlGlobalPropertyGroups.Any() || XmlTargetPropertyGroups.Any();
					}
				}

				XmlNs = "";
				XmlGlobalPropertyGroups = Enumerable.Empty<XElement>();
				XmlTargetPropertyGroups = Enumerable.Empty<XElement>();
				return false;
			}

			// read the vcproj files in increasing priority order
			bool bFoundConfiguration = false;
			foreach( string Extension in new string[] { ".vcxproj", ".vcxproj.user" } )
			{
				foreach (string BaseDirectory in BaseDirectories)
				{
					if (TryReadXmlPropertyGroups(BaseDirectory, Extension, out IEnumerable<XElement>? XmlGlobalPropertyGroups, out IEnumerable<XElement>? XmlTargetPropertyGroups, out XNamespace XmlNs))
					{
						bFoundConfiguration |= XmlTargetPropertyGroups.Any();
						foreach (IEnumerable<XElement>? XmlPropertyGroup in new IEnumerable<XElement>?[] { XmlGlobalPropertyGroups, XmlTargetPropertyGroups })
						{
							TryGetElementInnerText(XmlPropertyGroup, XmlNs, "DebuggerFlavor", ref VCProj.DebuggerFlavor);
							TryGetElementInnerText(XmlPropertyGroup, XmlNs, "LocalDebuggerCommandArguments", ref VCProj.LaunchArguments);
						}
					}
				}
			}

			if (VCProj.ProjectFiles.Count == 0)
			{
				Logger.LogWarning("No {BaseFileName}.vcxproj found under Intermediate/ProjectFiles. The package will be launched without the project's debugger arguments, and the debugger type will not be checked.", BaseFileName);
			}

			// the project files must have the configuration we are building, otherwise we would be using the wrong debugger settings
			if (VCProj.ProjectFiles.Count > 0 && !bFoundConfiguration)
			{
				Logger.LogInformation("\nNone of the {BaseFileName} project files have a configuration matching {Condition}.", BaseFileName, VCCondition);
				Logger.LogInformation("Regenerate the project files, or check that the target's platform and architecture are in the solution.");
				throw new IncompatibleBuildException();
			}

			if (VCProj.LaunchArguments != null && VCProj.LaunchArguments.Contains("$(", StringComparison.Ordinal))
			{
				Logger.LogWarning("Debugger command arguments contain unexpanded MSBuild macros: {Arguments}", VCProj.LaunchArguments);
			}

			// write out the final configuration from VC
			if (bMSGameStoreVerboseVSDeployment)
			{
				Logger.LogInformation("\tCurrent VCProj Properties:");
				Logger.LogInformation("\t\tCondition={Condition}", VCCondition);
				Logger.LogInformation("\t\tDebuggerFlavor={DebuggerFlavor}", VCProj.DebuggerFlavor);
				Logger.LogInformation("\t\tLaunchArguments={LaunchArguments}", VCProj.LaunchArguments);
				Logger.LogInformation("\t\tProjectFiles={ProjectFiles}", String.Join(";", VCProj.ProjectFiles));
				Logger.LogInformation("\n");
			}
		}
		#endregion

		protected string ExecuteGDKCommand(string Command, string Args, out int ExitCode, bool bLog = true)
		{
			string SDKCommand = Path.Combine(GDKExports.GetGSDKRoot(), "bin", Command);
			return bLog
				? Utils.RunLocalProcessAndReturnStdOut(SDKCommand, Args, Logger, out ExitCode)
				: Utils.RunLocalProcessAndReturnStdOut(SDKCommand, Args, out ExitCode)
				;
		}

		#region verbose multiline help strings

		private static string HelpText_Disable => "To turn off package debugging assistance, set this in BuildConfiguration.xml:\n\n\t<WindowsPlatform>\n\t\t<bMSGameStorePackageDebuggingAssistance>false</bMSGameStorePackageDebuggingAssistance>\n\t</WindowsPlatform>\n";
		#endregion

		#region Visual Studio debugger attach

		// Attaches the Visual Studio instance that has the project open to the given process. This is delegated to a script so that a problem with Visual Studio or COM automation can only fail the attach, never UBT.
		private bool TryAttachDebugger(int ProcessId)
		{
			FileReference ScriptFile = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "MSGaming", $"AttachVisualStudio-{ProcessId}.ps1");
			try
			{
				DirectoryReference.CreateDirectory(ScriptFile.Directory);
				FileReference.WriteAllText(ScriptFile, PowerShellAttachScript);

				string PowerShell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
				string Arguments = $"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"{ScriptFile}\" -ProcessId {ProcessId} -Projects \"{String.Join(';', VCProj.ProjectFiles)}\"";
				Utils.RunLocalProcessAndReturnStdOut(PowerShell, Arguments, Logger, out int ExitCode);
				if (ExitCode != 0)
				{
					Logger.LogWarning("Visual Studio attach script failed with exit code {ExitCode}", ExitCode);
				}

				return ExitCode == 0;
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not run the Visual Studio attach script: {Message}", Ex.Message);
				return false;
			}
			finally
			{
				try
				{
					FileUtils.ForceDeleteFile(ScriptFile);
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
