// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores information about how a local directory maps to a remote directory
	/// </summary>
	[DebuggerDisplay("{LocalDirectory}")]
	class RemoteMapping
	{
		public DirectoryReference LocalDirectory;
		public string RemoteDirectory;

		public RemoteMapping(DirectoryReference localDirectory, string remoteDirectory)
		{
			LocalDirectory = localDirectory;
			RemoteDirectory = remoteDirectory;
		}
	}

	/// <summary>
	/// Handles uploading and building on a remote Mac
	/// </summary>
	class RemoteMac
	{
#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by XML configuration.
		/// <summary>
		/// These two variables will be loaded from the XML config file in XmlConfigLoader.Init().
		/// </summary>
		[XmlConfigFile(Name = "ServerName")]
		private string? _serverName;

		/// <summary>
		/// The remote username.
		/// </summary>
		[XmlConfigFile(Name = "UserName")]
		private string? _userName;

		/// <summary>
		/// If set, instead of looking for RemoteToolChainPrivate.key in the usual places (Documents/Unreal, Engine/UnrealBuildTool/SSHKeys or Engine/Build/SSHKeys), this private key will be used.
		/// </summary>
		[XmlConfigFile(Name = "SshPrivateKey")]
		private FileReference? _sshPrivateKey;

		/// <summary>
		/// The authentication used for Rsync (for the -e rsync flag).
		/// </summary>
		[XmlConfigFile(Name = "RsyncAuthentication")]
		private string _rsyncAuthentication = "./ssh -i '${CYGWIN_SSH_PRIVATE_KEY}'";

		/// <summary>
		/// The authentication used for SSH (probably similar to RsyncAuthentication).
		/// </summary>
		[XmlConfigFile(Name = "SshAuthentication")]
		private string _sshAuthentication = "-i '${CYGWIN_SSH_PRIVATE_KEY}'";
#pragma warning restore IDE0044

		/// <summary>
		/// Save the specified port so that RemoteServerName is the machine address only
		/// </summary>
		private readonly int _serverPort = 22;   // Default ssh port

		/// <summary>
		/// Path to Rsync
		/// </summary>
		private readonly FileReference _rsyncExe;

		/// <summary>
		/// Path to SSH
		/// </summary>
		private readonly FileReference _sshExe;

		/// <summary>
		/// The project being built. Settings will be read from config files in this project.
		/// </summary>
		private readonly FileReference? _projectFile;

		/// <summary>
		/// The project descriptor for the project being built.
		/// </summary>
		private readonly ProjectDescriptor? _projectDescriptor;

		/// <summary>
		/// A set of directories containing additional paths to be built.
		/// </summary>
		private readonly List<DirectoryReference>? _additionalPaths;

		/// <summary>
		/// The base directory on the remote machine
		/// </summary>
		private readonly string _remoteBaseDir;

		/// <summary>
		/// Mappings from local directories to remote directories
		/// </summary>
		private readonly List<RemoteMapping> _mappings;

		/// <summary>
		/// Arguments that are used by every Ssh call
		/// </summary>
		private readonly List<string> _commonSshArguments;

		/// <summary>
		/// Arguments that are used by every Rsync call
		/// </summary>
		private readonly List<string> _basicRsyncArguments;

		/// <summary>
		/// Arguments that are used by directory Rsync call
		/// </summary>
		private readonly List<string> _commonRsyncArguments;

		private List<string> RsyncArgumentsForDownload(List<string> baseArguments)
		{
			List<string> arguments = [.. baseArguments, String.Format("--rsync-path=\"{0}/rsync\"", _remoteBaseDir)];
			return arguments;
		}

		private List<string> RsyncArgumentsForUpload(List<string> baseArguments, string remoteDirectory)
		{
			List<string> arguments = [.. baseArguments, String.Format("--rsync-path=\"mkdir -p {0} && {1}/rsync\"", remoteDirectory, _remoteBaseDir)];
			return arguments;
		}

		private readonly string? _iniBundleIdentifier = "";

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="projectFile">Project to read settings from</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="remoteIniPath">Remote ini path, or null to use UnrealBuildTool.GetRemoteIniPath()</param>
		/// <param name="isPrimary">Is the primary Remote Mac or not. True by default.</param>
		/// <param name="prepareForSecondaryMac">Added arguments when preparing a secondary Mac for debug. False by default.</param>
		public RemoteMac(FileReference? projectFile, ILogger logger, string? remoteIniPath = null, bool isPrimary = true, bool prepareForSecondaryMac = false)
		{
			DirectoryReference cwrsync = DirectoryReference.Combine(Unreal.EngineDirectory, "Extras", "ThirdPartyNotUE", "cwrsync");
			_rsyncExe = FileReference.Combine(cwrsync, "bin", "rsync.exe");
			_sshExe = FileReference.Combine(cwrsync, "bin", "ssh.exe");
			_projectFile = projectFile;
			if (projectFile != null)
			{
				_projectDescriptor = ProjectDescriptor.FromFile(projectFile);
				_additionalPaths = [];
				_projectDescriptor.AddAdditionalPaths(_additionalPaths, projectFile.Directory);
				if (_additionalPaths.Count == 0)
				{
					_additionalPaths = null;
				}
			}

			// Apply settings from the XML file
			XmlConfig.ApplyTo(this);

			// Get the project config file path
			DirectoryReference? engineIniPath = projectFile?.Directory;
			remoteIniPath ??= UnrealBuildTool.GetRemoteIniPath();
			if (engineIniPath == null && remoteIniPath != null)
			{
				engineIniPath = new DirectoryReference(remoteIniPath!);
			}
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, engineIniPath, UnrealTargetPlatform.IOS);

			// Read the project settings if we don't have anything in the build configuration settings
			if (String.IsNullOrEmpty(_serverName))
			{
				// Read the server name
				string iniServerName;

				if ((isPrimary ? ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "RemoteServerName", out iniServerName) : ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "SecondaryRemoteServerName", out iniServerName)) && !String.IsNullOrEmpty(iniServerName))
				{
					_serverName = iniServerName;
				}
				else
				{
					throw new BuildException("Remote compiling requires a server name. Use the editor (Project Settings > IOS) to set up your remote compilation settings.");
				}

				// Parse the username
				string iniUserName;
				if ((isPrimary ? ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "RSyncUsername", out iniUserName) : ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "SecondaryRSyncUsername", out iniUserName)) && !String.IsNullOrEmpty(iniUserName))
				{
					_userName = iniUserName;
				}
			}

			// Split port out from the server name
			int portIdx = _serverName.LastIndexOf(':');
			if (portIdx != -1)
			{
				string port = _serverName[(portIdx + 1)..];
				if (!Int32.TryParse(port, out _serverPort))
				{
					throw new BuildException("Unable to parse port number from '{0}'", _serverName);
				}
				_serverName = _serverName[..portIdx];
			}

			// If a user name is not set, use the current user
			if (String.IsNullOrEmpty(_userName))
			{
				_userName = Environment.UserName;
			}

			// Print out the server info
			logger.LogInformation("[Remote] Using remote server '{ServerName}' on port {ServerPort} (user '{UserName}')", _serverName, _serverPort, _userName);

			// Get the path to the SSH private key
			string overrideSshPrivateKeyPath;
			if ((isPrimary ? ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "SSHPrivateKeyOverridePath", out overrideSshPrivateKeyPath) : ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "SecondarySSHPrivateKeyOverridePath", out overrideSshPrivateKeyPath)) && !String.IsNullOrEmpty(overrideSshPrivateKeyPath))
			{
				_sshPrivateKey = new FileReference(overrideSshPrivateKeyPath);
				if (!FileReference.Exists(_sshPrivateKey))
				{
					throw new BuildException("SSH private key specified in config file ({0}) does not exist.", _sshPrivateKey);
				}
			}

			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier", out _iniBundleIdentifier);

			// If it's not set, look in the standard locations. If that fails, spawn the batch file to generate one.
			if (_sshPrivateKey == null && !TryGetSshPrivateKey(out _sshPrivateKey))
			{
				logger.LogWarning("No SSH private key found for {UserName}@{ServerName}. Launching SSH to generate one.", _userName, _serverName);

				StringBuilder commandLine = new();
				commandLine.AppendFormat("/C \"\"{0}\"", FileReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles", "MakeAndInstallSSHKey.bat"));
				commandLine.AppendFormat(" \"{0}\"", _sshExe);
				commandLine.AppendFormat(" \"{0}\"", _serverPort);
				commandLine.AppendFormat(" \"{0}\"", _rsyncExe);
				commandLine.AppendFormat(" \"{0}\"", _userName);
				commandLine.AppendFormat(" \"{0}\"", _serverName);
				commandLine.AppendFormat(" \"{0}\"", DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.MyDocuments));
				commandLine.AppendFormat(" \"{0}\"", GetLocalCygwinPath(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.MyDocuments)!));
				commandLine.AppendFormat(" \"{0}\"", Unreal.EngineDirectory);
				commandLine.Append('"');

				using (Process childProcess = Process.Start(BuildHostPlatform.Current.Shell.FullName, commandLine.ToString()))
				{
					childProcess.WaitForExit();
				}

				if (!TryGetSshPrivateKey(out _sshPrivateKey))
				{
					throw new BuildException("Failed to generate SSH private key for {0}@{1}.", _userName, _serverName);
				}
			}

			// Print the path to the private key
			logger.LogInformation("[Remote] Using private key at {SshPrivateKey}", _sshPrivateKey);

			// resolve the rest of the strings
			_rsyncAuthentication = ExpandVariables(_rsyncAuthentication);
			_sshAuthentication = ExpandVariables(_sshAuthentication);

			// Build a list of arguments for SSH
			_commonSshArguments =
			[
				"-o BatchMode=yes",
				_sshAuthentication,
				String.Format("-p {0}", _serverPort),
				String.Format("\"{0}@{1}\"", _userName, _serverName),
			];

			// Build a list of arguments for Rsync
			_basicRsyncArguments =
			[
				"--compress",
				"--verbose",
				String.Format("--rsh=\"{0} -p {1}\"", _rsyncAuthentication, _serverPort),
				"--chmod=ugo=rwx",
			];

			// Build a list of arguments for Rsync filters
			_commonRsyncArguments = [.. _basicRsyncArguments, "--copy-links", "--recursive"];
			if (!prepareForSecondaryMac)
			{
				_commonRsyncArguments.Add("--delete"); // Delete anything not in the source directory
				_commonRsyncArguments.Add("--delete-excluded"); // Delete anything not in the source directory
			}
			_commonRsyncArguments.Add("--times"); // Preserve modification times
			_commonRsyncArguments.Add("--omit-dir-times"); // Ignore modification times for directories
			_commonRsyncArguments.Add("--prune-empty-dirs"); // Remove empty directories from the file list

			// Get the remote base directory
			string remoteServerOverrideBuildPath;
			if ((isPrimary ? ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "RemoteServerOverrideBuildPath", out remoteServerOverrideBuildPath) : ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "SecondaryRemoteServerOverrideBuildPath", out remoteServerOverrideBuildPath)) && !String.IsNullOrEmpty(remoteServerOverrideBuildPath))
			{
				_remoteBaseDir = String.Format("{0}/{1}", remoteServerOverrideBuildPath.Trim().TrimEnd('/'), Unreal.MachineName);
			}
			else
			{
				StringBuilder output;
				if (ExecuteAndCaptureOutput("'echo ~'", logger, out output) != 0)
				{
					throw new BuildException("Unable to determine home directory for remote user. SSH output:\n{0}", StringUtils.Indent(output.ToString(), "  "));
				}
				_remoteBaseDir = String.Format("{0}/UE5/Builds/{1}", output.ToString().Trim().TrimEnd('/'), Unreal.MachineName);
			}

			logger.LogInformation("[Remote] Using base directory '{RemoteBaseDir}'", _remoteBaseDir);

			// Build the list of directory mappings between the local and remote machines
			_mappings = [new RemoteMapping(Unreal.EngineDirectory, GetRemotePath(Unreal.EngineDirectory))];
			if (projectFile != null && !projectFile.IsUnderDirectory(Unreal.EngineDirectory))
			{
				_mappings.Add(new RemoteMapping(projectFile.Directory, GetRemotePath(projectFile.Directory)));
			}
			if (_additionalPaths != null && projectFile != null)
			{
				foreach (DirectoryReference additionalPath in _additionalPaths)
				{
					if (!additionalPath.IsUnderDirectory(Unreal.EngineDirectory) &&
						!additionalPath.IsUnderDirectory(projectFile.Directory))
					{
						_mappings.Add(new RemoteMapping(additionalPath, GetRemotePath(additionalPath)));
					}
				}
			}

			string remoteFile = GetRemotePath("rsync");

			List<string> arguments =
			[
				.. _commonRsyncArguments,
				// use MacOS default system rsync for the upload of the 2.6.9 rsync binary
				String.Format("--rsync-path=\"mkdir -p {0} && rsync\"", _remoteBaseDir),
				String.Format("\"{0}\"", GetLocalCygwinPath(FileReference.Combine(cwrsync, "mac", "rsync"))),
				String.Format("\"{0}@{1}\":'{2}'", _userName, _serverName, remoteFile),
				"-q",
			];

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Error while running Rsync (exit code {0})", result);
			}
			// Remove quaratine extended attribute if remote machine set it.
			Execute(_remoteBaseDir, "if xattr -p com.apple.quarantine rsync > /dev/null 2>&1; then xattr -d com.apple.quarantine rsync; fi", logger);
		}

		/// <summary>
		/// Attempts to get the SSH private key from the standard locations
		/// </summary>
		/// <param name="outPrivateKey">If successful, receives the location of the private key that was found</param>
		/// <returns>True if a private key was found, false otherwise</returns>
		private bool TryGetSshPrivateKey(out FileReference? outPrivateKey)
		{
			// Build a list of all the places to look for a private key
			List<DirectoryReference> locations =
			[
				DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.ApplicationData)!, "Unreal Engine", "UnrealBuildTool"),
				DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.Personal)!, "Unreal Engine", "UnrealBuildTool"),
			];
			if (_projectFile != null)
			{
				locations.Add(DirectoryReference.Combine(_projectFile.Directory, "Restricted", "NotForLicensees", "Build"));
				locations.Add(DirectoryReference.Combine(_projectFile.Directory, "Restricted", "NoRedist", "Build"));
				locations.Add(DirectoryReference.Combine(_projectFile.Directory, "Build"));
			}
			locations.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted", "NotForLicensees", "Build"));
			locations.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted", "NoRedist", "Build"));
			locations.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Build"));

			// Find the first that exists
			foreach (DirectoryReference location in locations)
			{
				FileReference keyFile = FileReference.Combine(location, "SSHKeys", _serverName!, _userName!, "RemoteToolChainPrivate.key");
				if (FileReference.Exists(keyFile))
				{
					// MacOS Mojave includes a new version of SSH that generates keys that are incompatible with our version of SSH. Make sure the detected keys have the right signature.
					string text = FileReference.ReadAllText(keyFile);
					if (text.Contains("---BEGIN RSA PRIVATE KEY---", StringComparison.Ordinal))
					{
						outPrivateKey = keyFile;
						return true;
					}
				}
			}

			// Nothing found
			outPrivateKey = null;
			return false;
		}

		/// <summary>
		/// Expand all the variables in the given string
		/// </summary>
		/// <param name="input">The input string</param>
		/// <returns>String with any variables expanded</returns>
		private string ExpandVariables(string input)
		{
			string result = input;
			result = result.Replace("${SSH_PRIVATE_KEY}", _sshPrivateKey!.FullName, StringComparison.Ordinal);
			result = result.Replace("${CYGWIN_SSH_PRIVATE_KEY}", GetLocalCygwinPath(_sshPrivateKey), StringComparison.Ordinal);
			return result;
		}

		/// <summary>
		/// Flush the remote machine, removing all existing files
		/// </summary>
		public void FlushRemote(ILogger logger)
		{
			logger.LogInformation("[Remote] Deleting all files under {RemoteBaseDir}...", _remoteBaseDir);
			Execute("/", String.Format("rm -rf \"{0}\"", _remoteBaseDir), logger);
		}

		/// <summary>
		/// Returns true if the remote executor supports this target platform
		/// </summary>
		/// <param name="platform">The platform to check</param>
		/// <returns>True if the remote mac handles this target platform</returns>
		public static bool HandlesTargetPlatform(UnrealTargetPlatform platform)
		{
			return BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64 && (platform == UnrealTargetPlatform.Mac || platform == UnrealTargetPlatform.IOS || platform == UnrealTargetPlatform.TVOS);
		}

		/// <summary>
		/// Clean a target remotely
		/// </summary>
		/// <param name="targetDesc">Descriptor for the target to build</param>
		/// <param name="logger">Logger for diagnostic output</param>
		/// <returns>True if the build succeeded, false otherwise</returns>
		public bool Clean(TargetDescriptor targetDesc, ILogger logger)
		{
			// Translate all the arguments for the remote
			List<string> remoteArguments = GetRemoteArgumentsForTarget(targetDesc, null);
			remoteArguments.Add("-Clean");

			// Upload the workspace
			DirectoryReference tempDir = CreateTempDirectory(targetDesc);
			UploadWorkspace(tempDir, logger);

			// Execute the compile
			logger.LogInformation("[Remote] Executing clean...");

			StringBuilder buildCommandLine = new("Engine/Build/BatchFiles/Mac/Build.sh");
			foreach (string remoteArgument in remoteArguments)
			{
				buildCommandLine.AppendFormat(" {0}", EscapeShellArgument(remoteArgument));
			}

			int result = Execute(GetRemotePath(Unreal.RootDirectory), buildCommandLine.ToString(), logger);
			return result == 0;
		}

		/// <summary>
		/// Build a target remotely
		/// </summary>
		/// <param name="targetDesc">Descriptor for the target to build</param>
		/// <param name="remoteLogFile">Path to store the remote log file</param>
		/// <param name="skipPreBuildTargets">If true then any PreBuildTargets will be skipped</param>
		/// <param name="logger">Logger for diagnostic output</param>
		/// <returns>True if the build succeeded, false otherwise</returns>
		public bool Build(TargetDescriptor targetDesc, FileReference remoteLogFile, bool skipPreBuildTargets, ILogger logger)
		{
			// Compile the rules assembly
			RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(targetDesc.ProjectFile, targetDesc.Name, false, false, false, targetDesc.ForeignPlugin, targetDesc.BuildPluginAsLocal, logger);

			// Create the target rules
			TargetRules rules = rulesAssembly.CreateTargetRules(targetDesc.Name, targetDesc.Platform, targetDesc.Configuration, targetDesc.Architectures, targetDesc.ProjectFile, targetDesc.AdditionalArguments, logger);
			if (!skipPreBuildTargets)
			{
				foreach (TargetInfo preBuildTargetInfo in rules.PreBuildTargets)
				{
					RemoteMac preBuildTargetRemoteMac = new(_projectFile, logger);
					TargetDescriptor preBuildTargetDesc = new(preBuildTargetInfo.ProjectFile, preBuildTargetInfo.Name, preBuildTargetInfo.Platform, preBuildTargetInfo.Configuration, preBuildTargetInfo.Architectures, preBuildTargetInfo.Arguments);

					logger.LogInformation("[Remote] Building pre target [{PreTarget}] for [{Target}] ", preBuildTargetDesc.ToString(), targetDesc.ToString());
					if (!preBuildTargetRemoteMac.Build(preBuildTargetDesc, remoteLogFile, false, logger))
					{
						return false;
					}
				}
			}

			// Get the directory for working files
			DirectoryReference tempDir = CreateTempDirectory(targetDesc);

			// Map the path containing the remote log file
			bool logIsMapped = false;
			foreach (RemoteMapping mapping in _mappings)
			{
				if (remoteLogFile.Directory.FullName.Equals(mapping.LocalDirectory.FullName, StringComparison.OrdinalIgnoreCase))
				{
					logIsMapped = true;
					break;
				}
			}
			if (!logIsMapped)
			{
				_mappings.Add(new RemoteMapping(remoteLogFile.Directory, GetRemotePath(remoteLogFile.Directory)));
			}

			// Path to the local manifest file. This has to be translated from the remote format after the build is complete.
			List<FileReference> localManifestFiles = [];

			// Path to the remote manifest file
			FileReference remoteManifestFile = FileReference.Combine(tempDir, "Manifest.xml");

			// Prepare the arguments we will pass to the remote build
			List<string> remoteArguments = GetRemoteArgumentsForTarget(targetDesc, localManifestFiles);
			remoteArguments.Add(String.Format("-Log={0}", GetRemotePath(remoteLogFile)));
			remoteArguments.Add(String.Format("-Manifest={0}", GetRemotePath(remoteManifestFile)));
			remoteArguments.Add(String.Format("-SkipPreBuildTargets"));
			// Compilation has been observed to fail without forcing a UHT run.
			remoteArguments.Add("-ForceHeaderGeneration");

			// Handle any per-platform setup that is required
			if (targetDesc.Platform == UnrealTargetPlatform.IOS || targetDesc.Platform == UnrealTargetPlatform.TVOS)
			{
				// Always generate a .stub
				remoteArguments.Add("-CreateStub");

				// Cannot use makefiles, since we need PostBuildSync() to generate the IPA (and that requires a TargetRules instance)
				remoteArguments.Add("-NoUBTMakefiles");

				// Get the provisioning data for this project
				IOSProvisioningData provisioningData = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(targetDesc.Platform)).ReadProvisioningData(targetDesc.ProjectFile, targetDesc.AdditionalArguments.IsSwitchOn("-distribution"), _iniBundleIdentifier);
				if (provisioningData == null || provisioningData.MobileProvisionFile == null)
				{
					throw new BuildException("Unable to find mobile provision for {0}. See log for more information.", targetDesc.Name);
				}

				// Create a local copy of the provision
				FileReference mobileProvisionFile = FileReference.Combine(tempDir, provisioningData.MobileProvisionFile.GetFileName());
				if (FileReference.Exists(mobileProvisionFile))
				{
					FileReference.SetAttributes(mobileProvisionFile, FileAttributes.Normal);
				}
				FileReference.Copy(provisioningData.MobileProvisionFile, mobileProvisionFile, true);
				logger.LogInformation("[Remote] Uploading {MobileProvisionFile}", mobileProvisionFile);
				UploadFile(mobileProvisionFile, logger);

				// Extract the certificate for the project. Try to avoid calling IPP if we already have it.
				FileReference certificateFile = FileReference.Combine(tempDir, "Certificate.p12");

				FileReference certificateInfoFile = FileReference.Combine(tempDir, "Certificate.txt");
				string certificateInfoContents = String.Format("{0}\n{1}", provisioningData.MobileProvisionFile, FileReference.GetLastWriteTimeUtc(provisioningData.MobileProvisionFile).Ticks);

				if (!FileReference.Exists(certificateFile) || !FileReference.Exists(certificateInfoFile) || FileReference.ReadAllText(certificateInfoFile) != certificateInfoContents)
				{
					logger.LogInformation("[Remote] Exporting certificate for {ProvisioningDataMobileProvisionFile}...", provisioningData.MobileProvisionFile);

					string ippDll = FileReference.Combine(Unreal.EngineDirectory, "Binaries", "DotNET", "IOS", "IPhonePackager.dll").FullName;
					StringBuilder arguments = new("\"" + ippDll + "\" ExportCertificate");
					if (targetDesc.ProjectFile == null)
					{
						arguments.AppendFormat(" \"{0}\"", Unreal.EngineSourceDirectory);
					}
					else
					{
						arguments.AppendFormat(" \"{0}\"", targetDesc.ProjectFile.Directory);
					}
					arguments.AppendFormat(" -provisionfile \"{0}\"", provisioningData.MobileProvisionFile);
					arguments.AppendFormat(" -outputcertificate \"{0}\"", certificateFile);
					if (targetDesc.Platform == UnrealTargetPlatform.TVOS)
					{
						arguments.Append(" -tvos");
					}

					ProcessStartInfo startInfo = new();
					startInfo.FileName = FileReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles", "RunDotnet.bat").FullName;
					startInfo.Arguments = arguments.ToString();
					if (Utils.RunLocalProcessAndLogOutput(startInfo, logger) != 0)
					{
						throw new BuildException("IphonePackager failed.");
					}

					FileReference.WriteAllText(certificateInfoFile, certificateInfoContents);
				}

				// Upload the certificate to the remote
				logger.LogInformation("[Remote] Uploading {CertificateFile}", certificateFile);
				UploadFile(certificateFile, logger);

				// Tell the remote UBT instance to use them
				remoteArguments.Add(String.Format("-ImportProvision={0}", GetRemotePath(mobileProvisionFile)));
				remoteArguments.Add(String.Format("-ImportCertificate={0}", GetRemotePath(certificateFile)));
				remoteArguments.Add(String.Format("-ImportCertificatePassword=A"));
			}

			// Upload the workspace files
			UploadWorkspace(tempDir, logger);

			// Execute the compile
			logger.LogInformation("[Remote] Executing build");

			StringBuilder buildCommandLine = new("Engine/Build/BatchFiles/Mac/Build.sh");
			foreach (string remoteArgument in remoteArguments)
			{
				buildCommandLine.AppendFormat(" {0}", EscapeShellArgument(remoteArgument));
			}

			int result = Execute(GetRemotePath(Unreal.RootDirectory), buildCommandLine.ToString(), logger);
			if (result != 0)
			{
				if (remoteLogFile != null)
				{
					logger.LogInformation("[Remote] Downloading {RemoteLogFile}", remoteLogFile);
					DownloadFile(remoteLogFile, logger);
				}
				return false;
			}

			// Download the manifest
			logger.LogInformation("[Remote] Downloading {RemoteManifestFile}", remoteManifestFile);
			DownloadFile(remoteManifestFile, logger);

			// Convert the manifest to local form
			BuildManifest manifest = Utils.ReadClass<BuildManifest>(remoteManifestFile.FullName, logger);
			for (int idx = 0; idx < manifest.BuildProducts.Count; idx++)
			{
				manifest.BuildProducts[idx] = GetLocalPath(manifest.BuildProducts[idx]).FullName;
			}

			// Download the files from the remote
			logger.LogInformation("[Remote] Downloading build products");

			List<FileReference> filesToDownload = [remoteLogFile, .. manifest.BuildProducts.Select(x => new FileReference(x))];
			DownloadFiles(filesToDownload, logger);

			// Copy remote FrameworkAssets directory as it could contain resource bundles that must be packaged locally.
			DirectoryReference baseDir = DirectoryReference.FromFile(targetDesc.ProjectFile) ?? Unreal.EngineDirectory;
			DirectoryReference frameworkAssetsDir = DirectoryReference.Combine(baseDir, "Intermediate", targetDesc.Platform == UnrealTargetPlatform.IOS ? "IOS" : "TVOS", "FrameworkAssets");
			if (RemoteDirectoryExists(frameworkAssetsDir, logger))
			{
				logger.LogInformation("[Remote] Downloading {FrameworkAssetsDir}", frameworkAssetsDir);
				DownloadDirectory(frameworkAssetsDir, logger);
			}

			// Write out all the local manifests
			foreach (FileReference localManifestFile in localManifestFiles)
			{
				logger.LogInformation("[Remote] Writing {LocalManifestFile}", localManifestFile);
				Utils.WriteClass<BuildManifest>(manifest, localManifestFile.FullName, "", logger);
			}

			return true;
		}

		/// <summary>
		/// Creates a temporary directory for the given target
		/// </summary>
		/// <param name="targetDesc">The target descriptor</param>
		/// <returns>Directory to use for temporary files</returns>
		static DirectoryReference CreateTempDirectory(TargetDescriptor targetDesc)
		{
			DirectoryReference baseDir = DirectoryReference.FromFile(targetDesc.ProjectFile) ?? Unreal.EngineDirectory;
			DirectoryReference tempDir = DirectoryReference.Combine(baseDir, "Intermediate", "Remote", targetDesc.Name, targetDesc.Platform.ToString(), targetDesc.Configuration.ToString());
			DirectoryReference.CreateDirectory(tempDir);
			return tempDir;
		}

		/// <summary>
		/// Translate the arguments for a target descriptor for the remote machine
		/// </summary>
		/// <param name="targetDesc">The target descriptor</param>
		/// <param name="localManifestFiles">Manifest files to be output from this target</param>
		/// <return>List of remote arguments</return>
		List<string> GetRemoteArgumentsForTarget(TargetDescriptor targetDesc, List<FileReference>? localManifestFiles)
		{
			List<string> remoteArguments =
			[
				targetDesc.Name,
				targetDesc.Platform.ToString(),
				targetDesc.Configuration.ToString(),
				"-SkipRulesCompile", // Use the rules assembly built locally
				String.Format("-XmlConfigCache={0}", GetRemotePath(XmlConfig.CacheFile!)), // Use the XML config cache built locally, since the remote won't have it
			];

			string? remoteIniPath = UnrealBuildTool.GetRemoteIniPath();
			if (!String.IsNullOrEmpty(remoteIniPath))
			{
				remoteArguments.Add(String.Format("-remoteini={0}", GetRemotePath(remoteIniPath)));
			}

			if (targetDesc.ProjectFile != null)
			{
				remoteArguments.Add(String.Format("-Project={0}", GetRemotePath(targetDesc.ProjectFile)));
			}

			foreach (string localArgument in targetDesc.AdditionalArguments)
			{
				int equalsIdx = localArgument.IndexOf('=', StringComparison.Ordinal);
				if (equalsIdx == -1)
				{
					remoteArguments.Add(localArgument);
					continue;
				}

				string key = localArgument[..equalsIdx];
				string value = localArgument[(equalsIdx + 1)..];

				if (key.Equals("-Log", StringComparison.OrdinalIgnoreCase))
				{
					// We are already writing to the local log file. The remote will produce a different log (RemoteLogFile)
					continue;
				}
				if (key.Equals("-Manifest", StringComparison.OrdinalIgnoreCase) && localManifestFiles != null)
				{
					localManifestFiles.Add(new FileReference(value));
					continue;
				}

				string remoteArgument = localArgument;
				foreach (RemoteMapping mapping in _mappings)
				{
					if (value.StartsWith(mapping.LocalDirectory.FullName, StringComparison.OrdinalIgnoreCase))
					{
						remoteArgument = String.Format("{0}={1}", key, GetRemotePath(value));
						break;
					}
				}
				remoteArguments.Add(remoteArgument);
			}
			return remoteArguments;
		}

		/// <summary>
		/// Runs the actool utility on a directory to create an Assets.car file
		/// </summary>
		/// <param name="platform">The target platform</param>
		/// <param name="inputDir">Input directory containing assets</param>
		/// <param name="outputFile">Path to the Assets.car file to produce</param>
		/// <param name="logger">Logger for output</param>
		public void RunAssetCatalogTool(UnrealTargetPlatform platform, DirectoryReference inputDir, FileReference outputFile, ILogger logger)
		{
			logger.LogInformation("Running asset catalog tool for {Platform}: {InputDir} -> {OutputFile}", platform, inputDir, outputFile);

			string remoteInputDir = GetRemotePath(inputDir);
			UploadDirectory(inputDir, logger);

			string remoteOutputFile = GetRemotePath(outputFile);
			Execute(_remoteBaseDir, String.Format("rm -f {0}", EscapeShellArgument(remoteOutputFile)), logger);

			string remoteOutputDir = Path.GetDirectoryName(remoteOutputFile)!.Replace(Path.DirectorySeparatorChar, '/');
			Execute(_remoteBaseDir, String.Format("mkdir -p {0}", EscapeShellArgument(remoteOutputDir)), logger);

			string remoteArguments = IOSToolChain.GetAssetCatalogArgs(platform, remoteInputDir, remoteOutputDir);
			if (Execute(_remoteBaseDir, String.Format("/usr/bin/xcrun {0}", remoteArguments), logger) != 0)
			{
				throw new BuildException("Failed to run actool.");
			}
			DownloadFile(outputFile, logger);
		}

		/// <summary>
		/// Prepare the remotely built iOS or tvOS client to de debugged on Mac
		/// </summary>
		/// <param name="cookedDataDirectory">Where the content has been previously cooked</param>
		/// <param name="logger">The logger</param>
		public void PrepareToDebug(string cookedDataDirectory, ILogger logger)
		{
			logger.LogInformation("[Remote] Uploading the default uprojectdirs ...");
			UploadFile(new FileReference("Default.uprojectdirs"), logger);

			logger.LogInformation("[Remote] Generating an Xcode Project file...");
			string commandLine = EscapeShellArgument(GetRemotePath(Unreal.EngineDirectory));
			commandLine += "/Build/BatchFiles/Mac/GenerateProjectFiles.sh";

			Execute(GetRemotePath(Unreal.RootDirectory), commandLine, logger);

			logger.LogInformation("[Remote] Uploading cooked data directory...");
			logger.LogInformation("{CookedDataDirectory}", cookedDataDirectory);
			UploadDirectory(new DirectoryReference(cookedDataDirectory), logger);

			logger.LogInformation("An Xcode project file has been generated on your remote Mac at the above address. Please access it to debug your IPA.");
		}

		/// <summary>
		/// Retrieves data from the primary Mac to the Windows machine
		/// </summary>
		/// <param name="projectFile">The project file</param>
		/// <param name="logger">The logger</param>
		/// <param name="clientPlatform">The platfrom for the client (typically iOS or tvOS)</param>
		public void RetrieveFilesGeneratedOnPrimaryMac(FileReference projectFile, ILogger logger, string clientPlatform)
		{
			logger.LogInformation("[Remote] Downloading files generated on the Primary Remote Mac ...");
			DownloadDirectory(DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate"), logger);
			DownloadDirectory(DirectoryReference.Combine(Unreal.EngineDirectory, "Saved"), logger);

			DownloadDirectory(DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", clientPlatform), logger);
			DownloadDirectory(DirectoryReference.Combine(projectFile.Directory, "Intermediate"), logger);
			DownloadDirectory(DirectoryReference.Combine(projectFile.Directory, "Binaries", clientPlatform), logger);
			DownloadDirectory(DirectoryReference.Combine(new DirectoryReference("UE5.xcworkspace")), logger);

		}

		/// <summary>
		/// Upload retrieved data from the primary Mac from the Windows machine to the secondary Mac
		/// </summary>
		/// <param name="projectFile">The project file</param>
		/// <param name="logger">The logger</param>
		public void UploadToSecondaryMac(FileReference projectFile, ILogger logger)
		{
			logger.LogInformation("[Remote] Uploading workspace to the secondary Mac ...");

			UploadWorkspace(DirectoryReference.Combine(Unreal.EngineDirectory, ".."), logger);
			UploadFile(new FileReference("Default.uprojectdirs"), logger);
			UploadDirectory(DirectoryReference.Combine(projectFile.Directory, "Intermediate"), logger);
			UploadDirectory(DirectoryReference.Combine(projectFile.Directory, "Binaries"), logger);
			UploadDirectory(DirectoryReference.Combine(projectFile.Directory, "Saved"), logger);

			logger.LogInformation("[Remote] Generating an Xcode Project file...");
			string commandLine = EscapeShellArgument(GetRemotePath(Unreal.EngineDirectory));
			commandLine += "/Build/BatchFiles/Mac/GenerateProjectFiles.sh";
			Execute(GetRemotePath(Unreal.RootDirectory), commandLine, logger);

			UploadDirectory(new DirectoryReference("UE5.xcworkspace"), logger);
		}

		/// <summary>
		/// Convers a remote path into local form
		/// </summary>
		/// <param name="remotePath">The remote filename</param>
		/// <returns>Local filename corresponding to the remote path</returns>
		private FileReference GetLocalPath(string remotePath)
		{
			foreach (RemoteMapping mapping in _mappings)
			{
				if (remotePath.StartsWith(mapping.RemoteDirectory, StringComparison.InvariantCultureIgnoreCase) && remotePath.Length > mapping.RemoteDirectory.Length && remotePath[mapping.RemoteDirectory.Length] == '/')
				{
					return FileReference.Combine(mapping.LocalDirectory, remotePath[(mapping.RemoteDirectory.Length + 1)..]);
				}
			}
			throw new BuildException("Unable to map remote path '{0}' to local path", remotePath);
		}

		/// <summary>
		/// Converts a local path into a remote one
		/// </summary>
		/// <param name="localPath">The local path to convert</param>
		/// <returns>Equivalent remote path</returns>
		private string GetRemotePath(FileSystemReference localPath)
		{
			return GetRemotePath(localPath.FullName);
		}

		/// <summary>
		/// Converts a local path into a remote one
		/// </summary>
		/// <param name="localPath">The local path to convert</param>
		/// <returns>Equivalent remote path</returns>
		private string GetRemotePath(string localPath)
		{
			string sanitizedLocalPath = localPath
				.Replace(":", "", StringComparison.Ordinal)
				.Replace('\\', '/')
				.Replace(' ', '_');
			return String.Format("{0}/{1}", _remoteBaseDir, sanitizedLocalPath).Replace('(', '_').Replace(')', '_').Replace('[', '_').Replace(']', '_');
		}

		/// <summary>
		/// Gets the local path in Cygwin format (eg. /cygdrive/C/...)
		/// </summary>
		/// <param name="inPath">Local path</param>
		/// <returns>Path in cygwin format</returns>
		private static string GetLocalCygwinPath(FileSystemReference inPath)
		{
			if (inPath.FullName.Length < 2 || inPath.FullName[1] != ':')
			{
				throw new BuildException("Invalid local path for converting to cygwin format ({0}).", inPath);
			}
			return String.Format("/cygdrive/{0}{1}", inPath.FullName[..1], inPath.FullName[2..].Replace('\\', '/'));
		}

		/// <summary>
		/// Escapes spaces and brackets in a shell command argument
		/// </summary>
		/// <param name="argument">The argument to escape</param>
		/// <returns>The escaped argument</returns>
		private static string EscapeShellArgument(string argument)
		{
			return argument
				.Replace(" ", "\\ ", StringComparison.Ordinal)
				.Replace("[", "\\\\[", StringComparison.Ordinal)
				.Replace("]", "\\\\]", StringComparison.Ordinal);
		}

		/// <summary>
		/// Upload a single file to the remote
		/// </summary>
		/// <param name="localFile">The file to upload</param>
		/// <param name="logger">Logger for output</param>
		void UploadFile(FileReference localFile, ILogger logger)
		{
			string remoteFile = GetRemotePath(localFile);
			string remoteDirectory = GetRemotePath(localFile.Directory);

			List<string> arguments = RsyncArgumentsForUpload(_commonRsyncArguments, remoteDirectory);
			arguments.Add(String.Format("\"{0}\"", GetLocalCygwinPath(localFile)));
			arguments.Add(String.Format("\"{0}@{1}\":'{2}'", _userName, _serverName, remoteFile));
			arguments.Add("-q");

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Error while running Rsync (exit code {0})", result);
			}
		}

		/// <summary>
		/// Upload a single file to the remote
		/// </summary>
		/// <param name="localDirectory">The base directory to copy</param>
		/// <param name="remoteDirectory">The remote directory</param>
		/// <param name="localFileList">The file to upload</param>
		/// <param name="logger">Logger for output</param>
		void UploadFiles(DirectoryReference localDirectory, string remoteDirectory, FileReference localFileList, ILogger logger)
		{
			List<string> arguments = RsyncArgumentsForUpload(_basicRsyncArguments, remoteDirectory);
			arguments.Add(String.Format("--files-from=\"{0}\"", GetLocalCygwinPath(localFileList)));
			arguments.Add(String.Format("\"{0}/\"", GetLocalCygwinPath(localDirectory)));
			arguments.Add(String.Format("\"{0}@{1}\":'{2}/'", _userName, _serverName, remoteDirectory));
			arguments.Add("-q");

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Error while running Rsync (exit code {0})", result);
			}
		}

		/// <summary>
		/// Upload a single directory to the remote
		/// </summary>
		/// <param name="localDirectory">The local directory to upload</param>
		/// <param name="logger">Logger for output</param>
		void UploadDirectory(DirectoryReference localDirectory, ILogger logger)
		{
			string remoteDirectory = GetRemotePath(localDirectory);

			List<string> arguments = RsyncArgumentsForUpload(_commonRsyncArguments, remoteDirectory);
			arguments.Add(String.Format("\"{0}/\"", GetLocalCygwinPath(localDirectory)));
			arguments.Add(String.Format("\"{0}@{1}\":'{2}/'", _userName, _serverName, remoteDirectory));
			arguments.Add("-q");

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Error while running Rsync (exit code {0})", result);
			}
		}

		/// <summary>
		/// Uploads a directory to the remote using a specific filter list
		/// </summary>
		/// <param name="localDirectory">The local directory to copy from</param>
		/// <param name="remoteDirectory">The remote directory to copy to</param>
		/// <param name="filterLocations">List of paths to filter</param>
		/// <param name="logger">Logger for output</param>
		void UploadDirectory(DirectoryReference localDirectory, string remoteDirectory, List<FileReference> filterLocations, ILogger logger)
		{
			List<string> arguments = RsyncArgumentsForUpload(_commonRsyncArguments, remoteDirectory);
			foreach (FileReference filterLocation in filterLocations)
			{
				arguments.Add(String.Format("--filter=\"merge {0}\"", GetLocalCygwinPath(filterLocation)));
			}
			arguments.Add("--exclude='*'");
			arguments.Add(String.Format("\"{0}/\"", GetLocalCygwinPath(localDirectory)));
			arguments.Add(String.Format("\"{0}@{1}\":'{2}/'", _userName, _serverName, remoteDirectory));

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Error while running Rsync (exit code {0})", result);
			}
		}

		/// <summary>
		/// Upload all the files in the workspace for the current project
		/// </summary>
		void UploadWorkspace(DirectoryReference tempDir, ILogger logger)
		{
			// Path to the scripts to be uploaded
			FileReference scriptPathsFileName = FileReference.Combine(Unreal.EngineDirectory, "Build", "Rsync", "RsyncEngineScripts.txt");

			// Read the list of scripts to be uploaded
			List<string> scriptPaths = [];
			foreach (string line in FileReference.ReadAllLines(scriptPathsFileName))
			{
				string fileToUpload = line.Trim();
				if (fileToUpload.Length > 0 && fileToUpload[0] != '#')
				{
					scriptPaths.Add(fileToUpload);
				}
			}

			// Fixup the line endings
			List<FileReference> targetFiles = [];
			foreach (string scriptPath in scriptPaths)
			{
				FileReference sourceFile = FileReference.Combine(Unreal.EngineDirectory, scriptPath.TrimStart('/'));
				if (!FileReference.Exists(sourceFile))
				{
					throw new BuildException("Missing script required for remote upload: {0}", sourceFile);
				}

				FileReference targetFile = FileReference.Combine(tempDir, sourceFile.MakeRelativeTo(Unreal.EngineDirectory));
				if (!FileReference.Exists(targetFile) || FileReference.GetLastWriteTimeUtc(targetFile) < FileReference.GetLastWriteTimeUtc(sourceFile))
				{
					DirectoryReference.CreateDirectory(targetFile.Directory);
					string scriptText = FileReference.ReadAllText(sourceFile);
					FileReference.WriteAllText(targetFile, scriptText.Replace("\r\n", "\n", StringComparison.Ordinal));
				}
				targetFiles.Add(targetFile);
			}

			// Write a file that protects all the scripts from being overridden by the standard engine filters
			FileReference scriptProtectList = FileReference.Combine(tempDir, "RsyncEngineScripts-Protect.txt");
			using (StreamWriter writer = new(scriptProtectList.FullName))
			{
				foreach (string scriptPath in scriptPaths)
				{
					writer.WriteLine("protect {0}", scriptPath);
				}
			}

			// Upload these files to the remote
			logger.LogInformation("[Remote] Uploading scripts...");
			UploadFiles(tempDir, GetRemotePath(Unreal.EngineDirectory), scriptPathsFileName, logger);

			// Upload the config files
			logger.LogInformation("[Remote] Uploading config files...");
			UploadFile(XmlConfig.CacheFile!, logger);

			// Upload the engine files
			List<FileReference> engineFilters = [scriptProtectList];
			if (Unreal.IsEngineInstalled())
			{
				engineFilters.Add(FileReference.Combine(Unreal.EngineDirectory, "Build", "Rsync", "RsyncEngineInstalled.txt"));

				// Upload MarketplaceRules.dll (if it exists) when in InstallBuild. The path is specified in RulesCompiler::CreateMarketplaceRulesAssembly()
				DirectoryReference marketplaceEngineDir = DirectoryReference.Combine(Unreal.WritableEngineDirectory, "Intermediate", "Build", "BuildRules");
				if (DirectoryReference.Exists(marketplaceEngineDir))
				{
					logger.LogInformation("[Remote] Uploading MarketplaceRules Engine files located in {MarketplaceEngineDir}", marketplaceEngineDir);
					UploadDirectory(marketplaceEngineDir, logger);
				}
			}
			engineFilters.Add(FileReference.Combine(Unreal.EngineDirectory, "Build", "Rsync", "RsyncEngine.txt"));

			logger.LogInformation("[Remote] Uploading engine files...");
			UploadDirectory(Unreal.EngineDirectory, GetRemotePath(Unreal.EngineDirectory), engineFilters, logger);

			// Upload the project files
			DirectoryReference? projectDir = null;
			if (_projectFile != null && !_projectFile.IsUnderDirectory(Unreal.EngineDirectory))
			{
				projectDir = _projectFile.Directory;
			}
			else if (!String.IsNullOrEmpty(UnrealBuildTool.GetRemoteIniPath()))
			{
				projectDir = new DirectoryReference(UnrealBuildTool.GetRemoteIniPath()!);
				if (projectDir.IsUnderDirectory(Unreal.EngineDirectory))
				{
					projectDir = null;
				}
			}
			if (projectDir != null)
			{
				List<FileReference> projectFilters = [];

				FileReference customFilter = FileReference.Combine(projectDir, "Build", "Rsync", "RsyncProject.txt");
				if (FileReference.Exists(customFilter))
				{
					projectFilters.Add(customFilter);
				}
				projectFilters.Add(FileReference.Combine(Unreal.EngineDirectory, "Build", "Rsync", "RsyncProject.txt"));

				logger.LogInformation("[Remote] Uploading project files...");
				UploadDirectory(projectDir, GetRemotePath(projectDir), projectFilters, logger);
			}

			if (_additionalPaths != null)
			{
				foreach (DirectoryReference additionalPath in _additionalPaths)
				{
					List<FileReference> customFilters = [];

					FileReference customFilter = FileReference.Combine(additionalPath, "Build", "Rsync", "RsyncProject.txt");
					if (FileReference.Exists(customFilter))
					{
						customFilters.Add(customFilter);
					}
					customFilters.Add(FileReference.Combine(Unreal.EngineDirectory, "Build", "Rsync", "RsyncProject.txt"));

					logger.LogInformation("[Remote] Uploading additional path files [{Dir}]...", additionalPath);
					UploadDirectory(additionalPath, GetRemotePath(additionalPath), customFilters, logger);
				}
			}

			Execute("/", String.Format("rm -rf {0}/Intermediate/IOS/*.plist", GetRemotePath(Unreal.EngineDirectory)), logger, true);
			Execute("/", String.Format("rm -rf {0}/Intermediate/TVOS/*.plist", GetRemotePath(Unreal.EngineDirectory)), logger, true);
			if (_projectFile != null)
			{
				Execute("/", String.Format("rm -rf {0}/Intermediate/IOS/*.plist", GetRemotePath(_projectFile.Directory)), logger, true);
				Execute("/", String.Format("rm -rf {0}/Intermediate/TVOS/*.plist", GetRemotePath(_projectFile.Directory)), logger, true);
			}

			// Convert CRLF to LF for all shell scripts
			Execute(_remoteBaseDir, String.Format("for i in {0}/Build/BatchFiles/Mac/*.sh; do mv $i $i.crlf; tr -d '\r' < $i.crlf > $i; done", EscapeShellArgument(GetRemotePath(Unreal.EngineDirectory))), logger);

			// Fixup permissions on any shell scripts
			Execute(_remoteBaseDir, String.Format("chmod +x {0}/Build/BatchFiles/Mac/*.sh", EscapeShellArgument(GetRemotePath(Unreal.EngineDirectory))), logger);
		}

		/// <summary>
		/// Downloads a single file from the remote
		/// </summary>
		/// <param name="localFile">The file to download</param>
		/// <param name="logger">Logger for output</param>
		void DownloadFile(FileReference localFile, ILogger logger)
		{
			RemoteMapping? mapping = _mappings.FirstOrDefault(x => localFile.IsUnderDirectory(x.LocalDirectory));
			if (mapping == null)
			{
				throw new BuildException("File for download '{0}' is not under any mapped directory.", localFile);
			}

			List<string> arguments = RsyncArgumentsForDownload(_commonRsyncArguments);
			arguments.Add(String.Format("\"{0}@{1}\":'{2}/{3}'", _userName, _serverName, mapping.RemoteDirectory, localFile.MakeRelativeTo(mapping.LocalDirectory).Replace('\\', '/')));
			arguments.Add(String.Format("\"{0}/\"", GetLocalCygwinPath(localFile.Directory)));
			arguments.Add("-q");

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Unable to download '{0}' from the remote Mac (exit code {1}).", localFile, result);
			}
		}

		/// <summary>
		/// Download multiple files from the remote Mac
		/// </summary>
		/// <param name="files">List of local files to download</param>
		/// <param name="logger">Logger for output</param>
		void DownloadFiles(IEnumerable<FileReference> files, ILogger logger)
		{
			List<FileReference>[] fileGroups = new List<FileReference>[_mappings.Count];
			for (int idx = 0; idx < _mappings.Count; idx++)
			{
				fileGroups[idx] = [];
			}
			foreach (FileReference file in files)
			{
				int mappingIdx = _mappings.FindIndex(x => file.IsUnderDirectory(x.LocalDirectory));
				if (mappingIdx == -1)
				{
					throw new BuildException("File for download '{0}' is not under the engine or project directory.", file);
				}
				fileGroups[mappingIdx].Add(file);
			}
			for (int idx = 0; idx < _mappings.Count; idx++)
			{
				if (fileGroups[idx].Count > 0)
				{
					FileReference downloadListLocation = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "Rsync", "Download.txt");
					DirectoryReference.CreateDirectory(downloadListLocation.Directory);
					FileReference.WriteAllLines(downloadListLocation, fileGroups[idx].Select(x => x.MakeRelativeTo(_mappings[idx].LocalDirectory).Replace('\\', '/')));

					List<string> arguments = RsyncArgumentsForDownload(_commonRsyncArguments);
					arguments.Add(String.Format("--files-from=\"{0}\"", GetLocalCygwinPath(downloadListLocation)));
					arguments.Add(String.Format("\"{0}@{1}\":'{2}/'", _userName, _serverName, _mappings[idx].RemoteDirectory));
					arguments.Add(String.Format("\"{0}/\"", GetLocalCygwinPath(_mappings[idx].LocalDirectory)));

					int result = Rsync(String.Join(" ", arguments), logger);
					if (result != 0)
					{
						throw new BuildException("Unable to download files from remote Mac (exit code {0})", result);
					}
				}
			}
		}

		/// <summary>
		/// Checks whether a directory exists on the remote machine
		/// </summary>
		/// <param name="localDirectory">Path to the directory on the local machine</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the remote directory exists</returns>
		private bool RemoteDirectoryExists(DirectoryReference localDirectory, ILogger logger)
		{
			string remoteDirectory = GetRemotePath(localDirectory);
			return Execute(Unreal.RootDirectory, String.Format("[ -d {0} ]", EscapeShellArgument(remoteDirectory)), logger) == 0;
		}

		/// <summary>
		/// Download a directory from the remote Mac
		/// </summary>
		/// <param name="localDirectory">Directory to download</param>
		/// <param name="logger">Logger for output</param>
		private void DownloadDirectory(DirectoryReference localDirectory, ILogger logger)
		{
			DirectoryReference.CreateDirectory(localDirectory);

			string remoteDirectory = GetRemotePath(localDirectory);

			List<string> arguments = RsyncArgumentsForDownload(_commonRsyncArguments);
			arguments.Add(String.Format("\"{0}@{1}\":'{2}/'", _userName, _serverName, remoteDirectory));
			arguments.Add(String.Format("\"{0}/\"", GetLocalCygwinPath(localDirectory)));

			int result = Rsync(String.Join(" ", arguments), logger);
			if (result != 0)
			{
				throw new BuildException("Unable to download '{0}' from the remote Mac (exit code {1}).", localDirectory, result);
			}
		}

		/// <summary>
		/// Execute Rsync
		/// </summary>
		/// <param name="arguments">Arguments for the Rsync command</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Exit code from Rsync</returns>
		private int Rsync(string arguments, ILogger logger)
		{
			using (Process rsyncProcess = new())
			{
				DataReceivedEventHandler outputHandler = (e, args) => { RsyncOutput(args, false, logger); };
				DataReceivedEventHandler errorHandler = (e, args) => { RsyncOutput(args, true, logger); };

				rsyncProcess.StartInfo.FileName = _rsyncExe.FullName;
				rsyncProcess.StartInfo.Arguments = arguments;
				rsyncProcess.StartInfo.WorkingDirectory = _sshExe.Directory.FullName;
				rsyncProcess.OutputDataReceived += outputHandler;
				rsyncProcess.ErrorDataReceived += errorHandler;

				logger.LogDebug("[Rsync] {File} {Args}", Utils.MakePathSafeToUseWithCommandLine(rsyncProcess.StartInfo.FileName), rsyncProcess.StartInfo.Arguments);
				return Utils.RunLocalProcess(rsyncProcess);
			}
		}

		/// <summary>
		/// Handles data output by rsync
		/// </summary>
		/// <param name="args">The received data</param>e
		/// <param name="stdErr">whether the data was received on stderr</param>
		/// <param name="logger">Logger for output</param>
		private static void RsyncOutput(DataReceivedEventArgs args, bool stdErr, ILogger logger)
		{
			if (args.Data != null)
			{
				if (stdErr)
				{
					logger.LogError("  {Output}", args.Data);
				}
				else
				{
					logger.LogInformation("  {Output}", args.Data);
				}
			}
		}

		/// <summary>
		/// Execute a command on the remote in the remote equivalent of a local directory
		/// </summary>
		/// <param name="workingDir"></param>
		/// <param name="command"></param>
		/// <param name="logger">Logger for output</param>
		/// <param name="silent"></param>
		/// <returns></returns>
		public int Execute(DirectoryReference workingDir, string command, ILogger logger, bool silent = false)
		{
			return Execute(GetRemotePath(workingDir), command, logger, silent);
		}

		/// <summary>
		/// Execute a remote command, capturing the output text
		/// </summary>
		/// <param name="workingDirectory">The remote working directory</param>
		/// <param name="command">Command to be executed</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="silent">If true, logging is suppressed</param>
		/// <returns></returns>
		protected int Execute(string workingDirectory, string command, ILogger logger, bool silent = false)
		{
			string fullCommand = String.Format("cd {0} && {1}", EscapeShellArgument(workingDirectory), command);
			using (Process sshProcess = new())
			{
				DataReceivedEventHandler outputHandler = (e, args) => { SshOutput(args, false, logger); };
				DataReceivedEventHandler errorHandler = (e, args) => { SshOutput(args, true, logger); };

				sshProcess.StartInfo.FileName = _sshExe.FullName;
				sshProcess.StartInfo.WorkingDirectory = _sshExe.Directory.FullName;
				sshProcess.StartInfo.Arguments = String.Format("{0} {1}", String.Join(" ", _commonSshArguments), fullCommand);
				if (!silent)
				{
					sshProcess.OutputDataReceived += outputHandler;
					sshProcess.ErrorDataReceived += errorHandler;
				}

				logger.LogDebug("[SSH] {Exe} {Args}", Utils.MakePathSafeToUseWithCommandLine(sshProcess.StartInfo.FileName), sshProcess.StartInfo.Arguments);
				return Utils.RunLocalProcess(sshProcess);
			}
		}

		/// <summary>
		/// Handler for output from running remote SSH commands
		/// </summary>
		/// <param name="args"></param>
		/// <param name="stdErr">whether the data was received on stderr</param>
		/// <param name="logger">Logger for output</param>
		private void SshOutput(DataReceivedEventArgs args, bool stdErr, ILogger logger)
		{
			if (args.Data != null)
			{
				string formattedOutput = ConvertRemotePathsToLocal(args.Data);
				if (stdErr)
				{
					logger.LogError("  {Output}", formattedOutput);
				}
				else
				{
					logger.LogInformation("  {Output}", formattedOutput);
				}
			}
		}

		/// <summary>
		/// Execute a remote command, capturing the output text
		/// </summary>
		/// <param name="command">Command to be executed</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="output">Receives the output text</param>
		/// <returns></returns>
		protected int ExecuteAndCaptureOutput(string command, ILogger logger, out StringBuilder output)
		{
			StringBuilder fullCommand = new();
			foreach (string commonSshArgument in _commonSshArguments)
			{
				fullCommand.AppendFormat("{0} ", commonSshArgument);
			}
			fullCommand.Append(command.Replace("\"", "\\\"", StringComparison.Ordinal));

			using (Process sshProcess = new())
			{
				output = new StringBuilder();

				StringBuilder outputLocal = output;
				DataReceivedEventHandler outputHandler = (e, args) =>
				{
					if (args.Data != null)
					{
						outputLocal.Append(args.Data);
					}
				};

				sshProcess.StartInfo.FileName = _sshExe.FullName;
				sshProcess.StartInfo.WorkingDirectory = _sshExe.Directory.FullName;
				sshProcess.StartInfo.Arguments = fullCommand.ToString();
				sshProcess.OutputDataReceived += outputHandler;
				sshProcess.ErrorDataReceived += outputHandler;

				logger.LogDebug("[SSH] {Exe} {Args}", Utils.MakePathSafeToUseWithCommandLine(sshProcess.StartInfo.FileName), sshProcess.StartInfo.Arguments);
				return Utils.RunLocalProcess(sshProcess);
			}
		}

		/// <summary>
		/// Converts any remote paths within the given string to local format
		/// </summary>
		/// <param name="text">The text containing strings to convert</param>
		/// <returns>The string with paths converted to local format</returns>
		private string ConvertRemotePathsToLocal(string text)
		{
			// Try to match any source file with the remote base directory in front of it
			string pattern = String.Format("(?<![a-zA-Z=]){0}[^:]*\\.(?:cpp|inl|h|hpp|hh|txt)(?![a-zA-Z])", Regex.Escape(_remoteBaseDir));

			// Find the matches, and early out if there are none
			MatchCollection matches = Regex.Matches(text, pattern, RegexOptions.IgnoreCase);
			if (matches.Count == 0)
			{
				return text;
			}

			// Replace any remote paths with local ones
			StringBuilder result = new();
			int startIdx = 0;
			foreach (Match? match in matches)
			{
				// Append the text leading up to this path
				result.Append(text, startIdx, match!.Index - startIdx);

				// Try to convert the path
				string path = match.Value;
				foreach (RemoteMapping mapping in _mappings)
				{
					if (path.StartsWith(mapping.RemoteDirectory, StringComparison.Ordinal))
					{
						path = mapping.LocalDirectory + path[mapping.RemoteDirectory.Length..].Replace('/', '\\');
						break;
					}
				}

				// Append the path to the output string
				result.Append(path);

				// Move past this match
				startIdx = match.Index + match.Length;
			}
			result.Append(text, startIdx, text.Length - startIdx);
			return result.ToString();
		}
	}
}
