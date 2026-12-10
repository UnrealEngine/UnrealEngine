// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool.Modes
{
	/// <summary>
	/// Identifies plugins with python requirements and attempts to install all dependencies using pip.
	/// </summary>
	internal sealed class PipInstallMode : IToolMode<PipInstallMode>
	{
		public static string Name => "PipInstall";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatformsHostOnly | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;

		private enum ActionBits : byte
		{
			NoOp = 0,
			GenReqs = 1,
			SetupPip = 2,
			ParseReqs = 4,
			InstallReqs = 8,
			ViewLicenses = 16,
		}

		public enum PipAction : byte
		{
			OnlySetupParse = ActionBits.SetupPip | ActionBits.ParseReqs,
			OnlyInstall = ActionBits.InstallReqs,

			GenRequirements = ActionBits.GenReqs,
			Setup = GenRequirements | ActionBits.SetupPip,
			Parse = Setup | ActionBits.ParseReqs,
			Install = Parse | ActionBits.InstallReqs,
			ViewLicenses = Install | ActionBits.ViewLicenses,
		}

		/// <summary>
		/// Full path to python interpreter engine was built with (if unspecified use value in PythonSDKRoot.txt)
		/// </summary>
		[CommandLine("-PythonInterpreter=", Description = "Full path to python interpreter to use in case the engine is built against an external python SDK")]
		public FileReference? PythonInterpreter = null;

		/// <summary>
		/// The action the pip install tool should implement (GenRequirements, Setup, Parse, Install, ViewLicenses, default: Install)
		/// </summary>
		[CommandLine("-PipAction=", Description = "Pip action: [GenRequirements, Setup, Parse, Install, ViewLicenses, default: Install]")]
		public PipAction? Action = null;

		/// <summary>
		/// Disable requiring hashes in pip install requirements (NOTE: this is insecure and may simplify supply-chain attacks)
		/// </summary>
		[CommandLine("-IgnoreHashes", Description = "Do not require package hashes (WARNING: Enabling this flag is security risk)")]
		public bool IgnoreHashes = false;

		/// <summary>
		/// Allow overriding the index url (this will also disable extra-urls)
		/// </summary>
		[CommandLine("-OverrideIndexUrl", Description = "Use the specified index-url (WARNING: Should not be combined with IgnoreHashes)")]
		public string? OverrideIndexUrl = null;

		/// <summary>
		/// Run pip installer on all plugins in project and engine
		/// </summary>
		[CommandLine("-AllPlugins", Description = "Run pip installer on all plugins in project and engine")]
		public bool AllPlugins = false;

		/// <summary>
		/// Execute the command
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <param name="logger"></param>
		/// <returns>Exit code</returns>
		public Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			// HACK: This env var must be cleared or it carries into python subprocesses and python sys.executable detection breaking venvs
			Environment.SetEnvironmentVariable("PYTHONEXECUTABLE", null);

			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration.UsePrecompiled, buildConfiguration.SkipRulesCompile, buildConfiguration.ForceRulesCompile, logger);
			foreach (TargetDescriptor targetDescriptor in targetDescriptors)
			{
				//Logger.LogInformation("Pip Installer: {TargetDescriptor}", TargetDescriptor);
				int retcode = PipInstallProjectDependencies(targetDescriptor, buildConfiguration, logger);
				if (retcode != 0)
				{
					return Task.FromResult(retcode);
				}
			}

			return Task.FromResult(0);
		}

		private int PipInstallProjectDependencies(TargetDescriptor targetDescriptor, BuildConfiguration buildConfiguration, ILogger logger)
		{
			if (targetDescriptor.ProjectFile == null)
			{
				logger.LogError("No valid project file for Target: {}", targetDescriptor.ToString());
				return 1;
			}

			UEBuildTarget target = UEBuildTarget.Create(targetDescriptor, buildConfiguration, logger);
			if (target.TargetType != TargetType.Editor)
			{
				logger.LogWarning("PipInstall unsupported for non-editor target: {TargetName} (Skipping)", targetDescriptor.Name);
				return 0;
			}

			Action ??= PipAction.Install;

			DirectoryReference projectDir = DirectoryReference.FromFile(targetDescriptor.ProjectFile);
			DirectoryReference installDir = DirectoryReference.Combine(projectDir, "Intermediate", "PipInstall");

			// Let env variable override pip install path
			DirectoryReference? envInstallPath = DirectoryReference.FromString(Environment.GetEnvironmentVariable("UE_PIPINSTALL_PATH"));
			if (envInstallPath != null)
			{
				installDir = envInstallPath;
			}

			PipEnv pip = new(installDir, targetDescriptor, logger, ProgressWriter.s_writeMarkup);
			if ((Action & (PipAction)ActionBits.GenReqs) != 0)
			{
				// Make sure the virtual environment used for installs is compatible with python interpreter version
				pip.RemoveInvalidVenv(PythonInterpreter);

				pip.WritePluginsListing(target, logger, AllPlugins);
				if (!pip.WritePluginDependencies())
				{
					return 1;
				}
			}

			if ((Action & (PipAction)ActionBits.SetupPip) != 0)
			{
				if (!pip.SetupPipEnv(PythonInterpreter))
				{
					return 1;
				}
			}

			if ((Action & (PipAction)ActionBits.ParseReqs) != 0)
			{

				if (!pip.ParsePluginDependencies(!IgnoreHashes))
				{
					return 1;
				}
			}

			if ((Action & (PipAction)ActionBits.InstallReqs) != 0)
			{
				if (!pip.InstallPluginDependencies(!IgnoreHashes, false, OverrideIndexUrl))
				{
					return 1;
				}
			}

			if ((Action & (PipAction)ActionBits.ViewLicenses) != 0)
			{
				if (!pip.ViewInstalledLicenses())
				{
					return 1;
				}
			}

			return 0;
		}
	}

	/// <summary>
	/// PipEnv helper class for setting up a self-contained pip environment and running pip commands (particularly pip install) within that env.
	/// </summary>
	class PipEnv
	{
		// Don't bother to re-install pip install tools if this version is already installed
		// NOTE: This version must also be changed in PipInstall.cpp in order to support editor startup process
		private const string PipInstallUtilsVer = "0.1.6";

		// Generated from enabled plugins list
		private const string PluginsListingFilename = "pyreqs_plugins.list";
		// List full-paths to all enabled plugins site-package dirs (general/current platform)
		private const string PluginsSitePackageFilename = "plugin_site_package.pth";
		// This is the unparsed merged requirements file
		private const string MergedReqsInFilename = "merged_requirements.in";
		// These files are used as input for the pip installer
		private const string ExtraUrlsFilename = "extra_urls.txt";
		private const string MergedRequirementsFilename = "merged_requirements.txt";

		private readonly UnrealArch _targetArch;
		private readonly UnrealTargetPlatform _targetPlatform;
		private readonly DirectoryReference _installDir;
		private readonly FileReference _pythonVenvExe;
		private readonly string? _pythonVenvVer;

		private readonly ILogger _logger;
		private readonly IBaseProgressLogFactory _loggerFactory;

		public PipEnv(DirectoryReference inInstallDir, TargetDescriptor inTargetDesc, ILogger inLogger, bool useProgressWriter = false)
		{
			if (inTargetDesc.Architectures.bIsMultiArch)
			{
				inLogger.LogWarning("PipInstall expects single-arch target(host): {Arch}", inTargetDesc.Architectures.ToString());
			}
			
			_logger = inLogger;
			_installDir = inInstallDir;
			_targetPlatform = inTargetDesc.Platform;
			_targetArch = inTargetDesc.Architectures.SingleArchitecture;

			_loggerFactory = (useProgressWriter) ? new PipProgressLogCreator(_logger) : new SimpleCmdLogCreator(_logger);

			_pythonVenvExe = GetVenvInterpreter(_installDir, _targetPlatform);
			_pythonVenvVer = ParseVenvVersion(_installDir);
		}

		public void RemoveInvalidVenv(FileReference? enginePython)
		{
			// Invalid or non-existent virtual env
			if (_pythonVenvVer == null)
			{
				// Only delete virtual environment if version mismatch
				FileReference venvConfig = FileReference.Combine(_installDir, "pyvenv.cfg");
				if (FileReference.Exists(venvConfig))
				{
					CleanVenvDir();
				}

				return;
			}

			FileReference enginePythonInterp = GetEnginePythonInterpreter(enginePython);
			if (!FileReference.Exists(enginePythonInterp))
			{
				_logger.LogError("PipInstall: Invalid path to UE python interpreter: {Interp}", enginePythonInterp.ToString());
				return;
			}

			using (IBaseCmdProgressLogger simpleLogger = new SimpleCmdLogger(_logger))
			{
				const string PyInterpVerCheckCmd = "import sys; exit(0) if f'{sys.version_info[0]}.{sys.version_info[1]}.{sys.version_info[2]}' == sys.argv[1] else exit(1)";
				if (RunPythonCmd(enginePythonInterp, $"-c \"{PyInterpVerCheckCmd}\" \"{_pythonVenvVer}\"", simpleLogger) != 0)
				{
					_logger.LogWarning("PipInstall: Found Incompatible virtual environment ({VenvVer}), removing...", _pythonVenvVer);
					CleanVenvDir();
				}
			}
		}

		public void WritePluginsListing(UEBuildTarget target, ILogger logger, bool allPlugins = false)
		{
			// TODO: The path listing file won't match the .pth generated in-engine.
			//		 In particular the additional paths setting

			FileReference pluginsListingFile = FileReference.Combine(_installDir, PluginsListingFilename);
			DirectoryReference pipSitePackagesPath = DirectoryReference.Combine(_installDir, "Lib", "site-packages");
			FileReference pyPluginsSitePackageFile = FileReference.Combine(pipSitePackagesPath, PluginsSitePackageFilename);

			if (FileReference.Exists(pluginsListingFile))
			{
				FileReference.Delete(pluginsListingFile);
			}

			List<PluginInfo> checkPlugins = [];
			if (allPlugins)
			{
				checkPlugins.AddAll([.. Plugins.ReadEnginePlugins(Unreal.EngineDirectory)]);
				checkPlugins.AddAll([.. Plugins.ReadProjectPlugins(target.ProjectDirectory)]);
			}
			else if (target.EnabledPlugins != null)
			{
				foreach (UEBuildPlugin plugin in target.EnabledPlugins)
				{
					checkPlugins.Add(plugin.Info);
				}
			}
			else
			{
				return;
			}

			// May need to handle this differently
			string archStr = MakeArchString(_targetArch);

			List<string> pluginsSitePackages = [];
			List<string> pluginsList = [];

			string[] sitePkgSubdirs = [
				Path.Combine("Lib", target.Platform.ToString(), archStr, "site-packages"),
				Path.Combine("Lib", target.Platform.ToString(), "site-packages"),
				Path.Combine("Lib", "site-packages")
			];
			
			foreach (PluginInfo plugin in checkPlugins)
			{
				// Add all existing plugin site-packages subdirs to be written to pth file listing
				DirectoryReference pythonContentPath = DirectoryReference.Combine(plugin.Directory, "Content", "Python");
				foreach (string checkSubdir in sitePkgSubdirs)
				{
					DirectoryReference checkPluginPath = DirectoryReference.Combine(pythonContentPath, checkSubdir);
					if (DirectoryReference.Exists(checkPluginPath))
					{
						pluginsSitePackages.Add(checkPluginPath.ToString());
					}
				}

				if (!JsonObject.TryRead(plugin.File, out JsonObject? pluginJson))
				{
					logger.LogWarning("Unable to parse {PluginFile}", plugin.File.ToString());
					continue;
				}

				foreach (JsonObject _ in PipEnv.CompatibleRequirements(pluginJson, _targetPlatform, _targetArch))
				{
					pluginsList.Add(plugin.File.ToString());
					break;
				}
			}

			// Add UE_PYTHONPATH to .pth file
			string? uePythonPaths = Environment.GetEnvironmentVariable("UE_PYTHONPATH");
			if (uePythonPaths != null)
			{
				string[] envPaths = uePythonPaths.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
				foreach (string envPath in envPaths)
				{
					pluginsSitePackages.Add(envPath);
				}
			}

			if (!DirectoryReference.Exists(pipSitePackagesPath))
			{
				DirectoryReference.CreateDirectory(pipSitePackagesPath);
			}

			FileReference.WriteAllLines(pluginsListingFile, pluginsList);
			FileReference.WriteAllLines(pyPluginsSitePackageFile, pluginsSitePackages);
		}

		public bool WritePluginDependencies()
		{
			FileReference pluginsListingFile = FileReference.Combine(_installDir, PluginsListingFilename);
			FileReference mergedReqsInFile = FileReference.Combine(_installDir, MergedReqsInFilename);
			FileReference extraUrlsFile = FileReference.Combine(_installDir, ExtraUrlsFilename);

			// Make merged requirements input file
			if (!MergeRequirements(pluginsListingFile, out List<string>? mergedRequirements, out List<string>? extraIndexUrls))
			{
				return false;
			}

			FileReference.WriteAllLines(mergedReqsInFile, mergedRequirements!);
			FileReference.WriteAllLines(extraUrlsFile, extraIndexUrls!);

			return true;
		}

		public bool SetupPipEnv(FileReference? enginePython, bool forceRebuild = false)
		{
			using (IBaseCmdProgressLogger cmdLogger = _loggerFactory.Create("Creating pip installer virtual environment", 5))
			{
				if (!forceRebuild && FileReference.Exists(_pythonVenvExe))
				{
					return SetupPipInstallUtils(cmdLogger);
				}

				if (forceRebuild && DirectoryReference.Exists(_installDir))
				{
					DirectoryReference.Delete(_installDir, true);
				}

				FileReference enginePythonInterp = GetEnginePythonInterpreter(enginePython);
				if (!FileReference.Exists(enginePythonInterp))
				{
					_logger.LogError("PipInstall: Invalid path to UE python interpreter: {Interp}", enginePythonInterp.ToString());
					return false;
				}

				int result = RunPythonCmd(enginePythonInterp, $"-m venv \"{_installDir}\"", cmdLogger);
				if (result != 0 || !FileReference.Exists(_pythonVenvExe))
				{
					return false;
				}

				return SetupPipInstallUtils(cmdLogger);
			}
		}

		public bool ParsePluginDependencies(bool pipStrictHashCheck = true)
		{
			FileReference mergedReqsInFile = FileReference.Combine(_installDir, MergedReqsInFilename);
			FileReference mergedRequirmentsFile = FileReference.Combine(_installDir, MergedRequirementsFilename);

			// NOTE: Hashes are all-or-nothing so if we are ignoring, just remove them all with the parser
			string disableHashing = "";
			if (!pipStrictHashCheck)
			{
				disableHashing = "--disable-hashes";
			}

			using (IBaseCmdProgressLogger cmdLogger = new PythonCmdLogger(_logger))
			{
				return (RunPythonVenv($"-m ue_parse_plugin_reqs {disableHashing} -vv \"{mergedReqsInFile}\" \"{mergedRequirmentsFile}\"", cmdLogger) == 0);
			}
		}

		public bool InstallPluginDependencies(bool pipStrictHashCheck = true, bool offlineOnly = false, string? forceIndexUrl = null)
		{
			FileReference mergedRequirementsFile = FileReference.Combine(_installDir, MergedRequirementsFilename);
			FileReference extraUrlsFile = FileReference.Combine(_installDir, ExtraUrlsFilename);

			if (!FileReference.Exists(mergedRequirementsFile))
			{
				return true;
			}

			string[]? extraUrls = null;
			if (FileReference.Exists(extraUrlsFile))
			{
				extraUrls = FileReference.ReadAllLines(extraUrlsFile);
			}

			// Pip install from merged requirments
			// TODO: Support pip-tools compile/sync system
			return PipInstall(mergedRequirementsFile, extraUrls, pipStrictHashCheck, offlineOnly, forceIndexUrl);
		}

		public bool ViewInstalledLicenses()
		{
			// TODO: Check that install is up to date and reverse-map package to plugin requirements
			//DirectoryReference WorkDir = DirectoryReference.FromFile(PluginsListingFile);

			using (IBaseCmdProgressLogger cmdLogger = new PythonCmdLogger(_logger))
			{
				return (RunPythonVenv($"-m ue_py_license_check -vv", cmdLogger) == 0);
			}
		}

		public static IEnumerable<JsonObject> CompatibleRequirements(JsonObject pluginJson, UnrealTargetPlatform platform, UnrealArch arch)
		{
			// Check for python requirements field
			if (!pluginJson.TryGetObjectArrayField("PythonRequirements", out JsonObject[]? requirementsJson))
			{
				yield break;
			}

			foreach (JsonObject platformReqs in requirementsJson)
			{
				platformReqs.TryGetStringField("Platform", out string? platformField);
				if (!CompatiblePlatform(platformField, platform))
				{
					continue;
				}
				
				platformReqs.TryGetStringField("Architecture", out string? archField);
				if (!CompatibleArch(archField, arch))
				{
					continue;
				}

				yield return platformReqs;
			}
		}

		private static bool CompatiblePlatform(string? platformField, UnrealTargetPlatform platform)
		{
			return (platformField == null)
				|| String.Equals(platformField, platform.ToString(), StringComparison.OrdinalIgnoreCase)
				|| String.Equals(platformField, "All", StringComparison.OrdinalIgnoreCase);
		}

		private static bool CompatibleArch(string? archField, UnrealArch arch)
		{
			return (archField == null)
				|| String.Equals(archField, MakeArchString(arch), StringComparison.OrdinalIgnoreCase)
				|| String.Equals(archField, "All", StringComparison.OrdinalIgnoreCase);
		}

		private static string MakeArchString(UnrealArch arch)
		{
			if (arch == UnrealArch.X64)
			{
				return "X64";
			}

			if (arch == UnrealArch.Arm64 || arch == UnrealArch.Arm64ec)
			{
				return "Arm64";
			}

			return "Unknown";
		}
		
		private string? ParseVenvVersion(DirectoryReference venvDir)
		{
			FileReference venvConfig = FileReference.Combine(venvDir, "pyvenv.cfg");
			if (!FileReference.Exists(venvConfig))
			{
				return null;
			}

			string configInfo = FileReference.ReadAllText(venvConfig);
			Match m = Regex.Match(configInfo, @"version\s*=\s*(\d+\.\d+\.\d+)", RegexOptions.IgnoreCase);
			if (!m.Success)
			{
				_logger.LogWarning("PipInstall: Unable to match venv version config: {VenvFile}", configInfo);
				return null;
			}

			return m.Groups[1].Value;
		}

		private void CleanVenvDir()
		{
			if (!DirectoryReference.Exists(_installDir))
			{
				DirectoryReference.CreateDirectory(_installDir);
				return;
			}

			// HACK: On windows these script files are set read-only and can't be deleted
			foreach (FileReference file in DirectoryReference.EnumerateFiles(DirectoryReference.Combine(_installDir, "Scripts")))
			{
				FileReference.SetAttributes(file, FileAttributes.Normal);
			}

			DirectoryReference.Delete(_installDir, true);
			DirectoryReference.CreateDirectory(_installDir);
		}

		private bool PipInstall(FileReference requirementsFile, string[]? extraUrls, bool pipStrictHashCheck, bool offlineOnly, string? forceIndexUrl)
		{
			string[] reqs = FileReference.ReadAllLines(requirementsFile);
			int requirementsCount = reqs.Length;

			if (requirementsCount == 0)
			{
				return true;
			}

			string args = "-m pip install --disable-pip-version-check --only-binary=:all:";
			if (pipStrictHashCheck)
			{
				args += " --require-hashes";
			}

			if (offlineOnly)
			{
				args += " --no-index";
			}
			else if (forceIndexUrl != null)
			{
				args += "--index-url " + forceIndexUrl;
			}
			else if (extraUrls != null)
			{
				foreach (string url in extraUrls)
				{
					args += " --extra-index-url " + url;
				}
			}

			args += " -r \"" + requirementsFile.ToString() + "\"";

			using (IBaseCmdProgressLogger statusLogger = _loggerFactory.Create("Installing Python Dependencies...", requirementsCount))
			{
				int result = RunPythonVenv(args, statusLogger);
				return (result == 0);
			}
		}

		private bool MergeRequirements(FileReference pluginsListingFile, out List<string>? mergedRequirements, out List<string>? extraIndexUrls)
		{
			extraIndexUrls = null;
			mergedRequirements = null;

			if (!FileReference.Exists(pluginsListingFile))
			{
				return false;
			}

			// TODO: Support --index-url in per-plugin manner (split pip calls when necessary)
			List<string> requirementsList = [];
			List<string> extraUrlsList = [];

			string[] pythonPlugins = FileReference.ReadAllLines(pluginsListingFile);
			foreach (string pluginPath in pythonPlugins)
			{
				FileReference? pluginFile = FileReference.FromString(pluginPath);
				if (pluginFile is null || !FileReference.Exists(pluginFile))
				{
					continue;
				}

				JsonObject pluginJson = JsonObject.Read(pluginFile);
				// This shouldn't happen here as we pre-filter, but check in case that changes
				if (!pluginJson.TryGetObjectArrayField("PythonRequirements", out JsonObject[]? requirementsJson))
				{
					_logger.LogDebug("PipInstall: Warning: Plugin has no requirements (but in lising): {Plugin}", pluginFile.ToString());
					continue;
				}

				foreach (JsonObject platformReqs in CompatibleRequirements(pluginJson, _targetPlatform, _targetArch))
				{
					if (!platformReqs.TryGetStringArrayField("Requirements", out string[]? reqs))
					{
						_logger.LogError("PythonRequirements missing 'Requirements' field in {Plugin} (Skipping)", pluginsListingFile.ToString());
						continue;
					}

					if (platformReqs.TryGetStringArrayField("ExtraIndexUrls", out string[]? extraUrls))
					{
						extraUrlsList.AddRange(extraUrls);
					}

					foreach (string req in reqs)
					{
						requirementsList.Add(req + " # " + pluginFile.GetFileName());
					}
				}
			}

			requirementsList.Sort();

			extraIndexUrls = extraUrlsList;
			mergedRequirements = requirementsList;

			return true;
		}

		public bool CheckPipInstallUtils()
		{
			// Verify that correct version of pip install utils is already available
			string args = $"-c \"import importlib.metadata as m;exit(next((d.version for d in m.distributions(name='ue-pipinstall-utils')),None)!='{PipInstallUtilsVer}')\"";
			using IBaseCmdProgressLogger cmdLogger = new PythonCmdLogger(_logger);
			return (RunPythonVenv(args, cmdLogger) == 0);
		}

		private bool SetupPipInstallUtils(IBaseCmdProgressLogger statusLogger)
		{
			if (CheckPipInstallUtils())
			{
				return true;
			}

			_logger.LogInformation("PipInstall: Updating UE PipInstall Utilities");
			FileReference? pythonScriptPlugin = GetPythonScriptPlugin();
			if (pythonScriptPlugin == null)
			{
				_logger.LogError("PipInstall: Unable to locate engine PythonScriptPlugin");
				return false;
			}
			DirectoryReference pythonScriptDir = DirectoryReference.FromFile(pythonScriptPlugin);
			DirectoryReference pipInstallUtilsDir = DirectoryReference.Combine(pythonScriptDir, "Content", "Python", "PipInstallUtils");
			DirectoryReference pipWheelsDir = DirectoryReference.Combine(pythonScriptDir, "Content", "Python", "Lib", "wheels");
			FileReference requirementsFile = FileReference.Combine(pipInstallUtilsDir, "requirements.txt");
			string args = $"-m pip install --upgrade --no-index --find-links \"{pipWheelsDir}\" -r \"{requirementsFile}\" ue-pipinstall-utils=={PipInstallUtilsVer}";
			int result = RunPythonVenv(args, statusLogger);
			return (result == 0);
		}

		private int RunPythonVenv(string args, IBaseCmdProgressLogger inCmdLogger)
		{
			return RunPythonCmd(_pythonVenvExe, args, inCmdLogger);
		}

		private int RunPythonCmd(FileReference pythonBin, string args, IBaseCmdProgressLogger inCmdLogger)
		{
			_logger.LogDebug("PythonCmd: {PythonBin} {Args}", pythonBin.ToString(), args);

			Process process = new();
			process.StartInfo.WindowStyle = ProcessWindowStyle.Hidden;
			process.StartInfo.CreateNoWindow = true;
			process.StartInfo.UseShellExecute = false;
			process.StartInfo.RedirectStandardInput = true;
			process.StartInfo.RedirectStandardOutput = true;
			process.StartInfo.RedirectStandardError = true;
			process.StartInfo.FileName = pythonBin.ToString();
			process.StartInfo.Arguments = args;

			process.OutputDataReceived += (object o, DataReceivedEventArgs args) => { inCmdLogger.OutputData(args); };
			process.ErrorDataReceived += (object o, DataReceivedEventArgs args) => { inCmdLogger.ErrorData(args); };

			process.Start();

			process.BeginOutputReadLine();
			process.BeginErrorReadLine();

			process.WaitForExit();

			return process.ExitCode;
		}

		private FileReference GetEnginePythonInterpreter(FileReference? enginePython)
		{
			if (enginePython != null)
			{
				return enginePython;
			}

			DirectoryReference engineDir = Unreal.EngineDirectory;
			DirectoryReference pythonSDKRoot = GetEnginePythonDirectory(_targetPlatform.ToString());

			FileReference pythonSDKFile = FileReference.Combine(pythonSDKRoot, "PythonSDKRoot.txt");
			if (FileReference.Exists(pythonSDKFile))
			{
				string sdkRootText = FileReference.ReadAllText(pythonSDKFile).Trim();
				pythonSDKRoot = new DirectoryReference(sdkRootText.Replace("{ENGINE_DIR}", engineDir.ToString(), StringComparison.Ordinal));
			}
			else
			{
				_logger.LogWarning("PipInstall: PythonSDKRoot.txt does not exist, assming engine was built using internal python.");
			}

			return GetBaseInterpreter(pythonSDKRoot, _targetPlatform);
		}

		/// <summary>
		/// The engine's checked-in Python runtime folder for platformDir, from PythonVersions.txt
		/// </summary>
		static DirectoryReference GetEnginePythonDirectory(string platformDir)
		{
			DirectoryReference? dir = EnginePythonLocation.GetBinaryDirectory(platformDir);
			if (dir == null)
			{
				throw new BuildException("PipInstall: can't find the engine's Python for {0} in {1}", platformDir, EnginePythonLocation.DataFile);
			}
			return dir;
		}

		private static FileReference? GetPythonScriptPlugin()
		{
			List<PluginInfo> allPlugins = Plugins.ReadAvailablePlugins(Unreal.EngineDirectory, null, null);
			PluginInfo? scriptPlugin = allPlugins.Find(x => x.Name == "PythonScriptPlugin");
			return scriptPlugin?.File;
		}

		static FileReference GetVenvInterpreter(DirectoryReference venvDir, UnrealTargetPlatform inPlatform)
		{
			if (inPlatform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				return FileReference.Combine(venvDir, "Scripts", "python.exe");
			}
			else
			{
				return FileReference.Combine(venvDir, "bin", "python3");
			}
		}

		static FileReference GetBaseInterpreter(DirectoryReference pyDir, UnrealTargetPlatform inPlatform)
		{
			if (inPlatform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				return FileReference.Combine(pyDir, "python.exe");
			}
			else
			{
				return FileReference.Combine(pyDir, "bin", "python3");
			}
		}
	}

	/// <summary>
	/// Simple interface for logging command stdout/stderr with progress tags if supported
	/// </summary>
	interface IBaseCmdProgressLogger : IDisposable
	{
		public void OutputData(DataReceivedEventArgs dataLine);
		public void ErrorData(DataReceivedEventArgs errorLine);
		public void FinishProgress();
	}

	interface IBaseProgressLogFactory
	{
		public IBaseCmdProgressLogger Create(string message, int guessSteps);
	}

	/// <summary>
	/// Simple factory types so that users don't need to implement the factory
	/// </summary>
	class SimpleCmdLogCreator : IBaseProgressLogFactory
	{
		private readonly ILogger _logger;

		public SimpleCmdLogCreator(ILogger inLogger) { _logger = inLogger; }
		public IBaseCmdProgressLogger Create(string message, int guessSteps)
		{
			return new SimpleCmdLogger(_logger);
		}
	}

	class PipProgressLogCreator : IBaseProgressLogFactory
	{
		private readonly ILogger _logger;

		public PipProgressLogCreator(ILogger inLogger) { _logger = inLogger; }
		public IBaseCmdProgressLogger Create(string message, int guessSteps)
		{
			return new PipProgressLogger(_logger, message, guessSteps);
		}
	}

	/// <summary>
	/// Basic command logger which just echos output/errors to Logger (indent stdout data by 2 spaces)
	/// </summary>
	class SimpleCmdLogger : IBaseCmdProgressLogger
	{
		private readonly ILogger _logger;
		public SimpleCmdLogger(ILogger inLogger)
		{
			_logger = inLogger;
		}
		public void OutputData(DataReceivedEventArgs dataLine)
		{
			if (String.IsNullOrEmpty(dataLine.Data))
			{
				return;
			}

			_logger.LogInformation("  {Data}", dataLine.Data);
		}
		public void ErrorData(DataReceivedEventArgs errorLine)
		{
			if (String.IsNullOrEmpty(errorLine.Data))
			{
				return;
			}

			_logger.LogError("{ErrorData}", errorLine.Data);
		}

		public void Dispose() { }

		public void FinishProgress() { }
	}

	/// <summary>
	/// Pyuthon command wraps python logging facility outputs to appropriate log channel
	/// </summary>
	class PythonCmdLogger : IBaseCmdProgressLogger
	{
		private readonly ILogger _logger;
		public PythonCmdLogger(ILogger inLogger)
		{
			_logger = inLogger;
		}
		public void OutputData(DataReceivedEventArgs dataLine)
		{
			// NOTE: By default python's logging functionality writes to stderr (at least on windows)
			//       but we run this code for both stdout/stderr anyway
			if (String.IsNullOrEmpty(dataLine.Data))
			{
				return;
			}

			HandleLogging(dataLine.Data);
		}
		public void ErrorData(DataReceivedEventArgs errorLine)
		{
			// NOTE: By default python's logging functionality writes to stderr (at least on windows)
			//       but we run this code for both stdout/stderr anyway
			if (String.IsNullOrEmpty(errorLine.Data))
			{
				return;
			}

			HandleLogging(errorLine.Data);
		}

		public void Dispose() { }

		public void FinishProgress() { }

		private void HandleLogging(string logLine)
		{
			SplitOn(logLine, ':', out string checkTag, out string? lineTag);
			if (lineTag == null)
			{
				_logger.LogInformation("{Data}", logLine);
				return;
			}

			switch (checkTag)
			{
				case "DEBUG": _logger.LogDebug("  {Line}", SplitRight(lineTag, ':').Trim()); break;
				case "INFO": _logger.LogInformation("  {Line}", SplitRight(lineTag, ':').Trim()); break;
				case "WARNING": _logger.LogWarning("Warning: {Line}", SplitRight(lineTag, ':').Trim()); break;
				case "ERROR": _logger.LogError("Error: {Line}", SplitRight(lineTag, ':').Trim()); break;
				case "CRITICAL": _logger.LogCritical("Error: {Line}", SplitRight(lineTag, ':').Trim()); break;
				default: _logger.LogInformation("  {Line}", logLine); break;
			}
		}

		private static void SplitOn(string inStr, char splitChar, out string left, out string? right)
		{
			left = inStr;
			right = null;

			int splitIdx = inStr.IndexOf(splitChar, StringComparison.Ordinal);
			if (splitIdx < 0)
			{
				return;
			}

			left = inStr.Substring(0, splitIdx);
			right = inStr.Substring(splitIdx + 1);
		}

		private static string SplitRight(string inStr, char splitChar)
		{
			SplitOn(inStr, splitChar, out string left, out string? right);

			// Return the string if the split works
			if (right == null)
			{
				return left;
			}

			return right;
		}
	}

	/// <summary>
	/// Basic command writer that redirects stdout to file, and writes stderr normally (used to output pip freeze to file)
	/// </summary>
	class FileCmdLogger : IBaseCmdProgressLogger
	{
		private readonly ILogger _logger;
		private readonly TextWriter _textWriter;
		public FileCmdLogger(FileReference inTargetFile, ILogger inLogger)
		{
			_logger = inLogger;
			_textWriter = new StreamWriter(inTargetFile.ToString());
		}
		public void OutputData(DataReceivedEventArgs dataLine)
		{
			if (String.IsNullOrEmpty(dataLine.Data))
			{
				return;
			}

			_textWriter.WriteLine(dataLine.Data.Trim());
		}
		public void ErrorData(DataReceivedEventArgs errorLine)
		{
			if (String.IsNullOrEmpty(errorLine.Data))
			{
				return;
			}

			_logger.LogError("{ErrorData}", errorLine.Data);
		}

		public void Dispose()
		{
			_textWriter.Close();
		}

		public void FinishProgress() { }
	}

	/// <summary>
	/// Simple interface for logging command stdout/stderr with progress tags if supported
	/// </summary>
	class PipProgressLogger : IBaseCmdProgressLogger
	{
		private readonly ILogger _logger;
		private ProgressWriter _writer;

		private int _stepsDone;
		private int _totalSteps;

		// Start strings to use 
		private static readonly string[] s_matchStrs = ["Requirement", "Collecting", "Installing"];
		private readonly Dictionary<string, string> _logReplaceStrs = [];

		public PipProgressLogger(ILogger inLogger, string message, int guessSteps)
		{
			_logger = inLogger;
			_stepsDone = 0;
			_totalSteps = Math.Max(guessSteps, 1);

			_writer = new ProgressWriter(message, true, _logger);

			_logReplaceStrs["Installing collected packages:"] = "Installing collected python package dependencies:";
		}

		static bool CheckUpdateStr(string checkStr)
		{
			foreach (string progressMatch in s_matchStrs)
			{
				if (checkStr.StartsWith(progressMatch, StringComparison.InvariantCultureIgnoreCase))
				{
					return true;
				}
			}

			return false;
		}

		string ReplaceMatchStr(string checkStr)
		{
			foreach (KeyValuePair<string, string> chkPair in _logReplaceStrs)
			{
				if (checkStr.Contains(chkPair.Key, StringComparison.Ordinal))
				{
					return checkStr.Replace(chkPair.Key, chkPair.Value, StringComparison.Ordinal);
				}
			}

			return checkStr;
		}

		public void OutputData(DataReceivedEventArgs dataLine)
		{
			// Currently we assume only one pip command so it should be finished on (null)
			if (String.IsNullOrEmpty(dataLine.Data))
			{
				return;
			}

			string checkStr = dataLine.Data.Trim();
			bool shouldUpdate = CheckUpdateStr(checkStr);
			if (shouldUpdate)
			{
				checkStr = ReplaceMatchStr(checkStr);

				_writer = new ProgressWriter(checkStr, true, _logger);
				_writer.Write(_stepsDone, _totalSteps);

				_stepsDone += 1;
				_totalSteps = Math.Max(_totalSteps, _stepsDone + 1);
			}
			else
			{
				_logger.LogInformation("{CheckStr}", checkStr);
			}
		}

		public void Dispose()
		{
			FinishProgress();
			_writer.Dispose();
		}

		public void FinishProgress()
		{
			_stepsDone = _totalSteps;
			_writer.Write(_stepsDone, _totalSteps);
		}

		public void ErrorData(DataReceivedEventArgs errorLine)
		{
			if (String.IsNullOrEmpty(errorLine.Data))
			{
				return;
			}

			_logger.LogError("PipInstall: {ErrorData}", errorLine.Data);
		}
	}
}
