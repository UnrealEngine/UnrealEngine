// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Net;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class XGE : ActionExecutor
	{
#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by XML configuration.
		/// <summary>
		/// Whether to use the no_watchdog_thread option to prevent VS2015 toolchain stalls.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bXGENoWatchdogThread")]
		bool _xgeNoWatchdogThread = false;

		/// <summary>
		/// Whether to display the XGE build monitor.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bShowXGEMonitor")]
		bool _showXGEMonitor = false;

		/// <summary>
		/// When enabled, XGE will stop compiling targets after a compile error occurs.  Recommended, as it saves computing resources for others.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bStopXGECompilationAfterErrors")]
		bool _stopXGECompilationAfterErrors = false;

		/// <summary>
		/// When set to false, XGE will not be enabled when running connected to the coordinator over VPN. Configure VPN-assigned subnets via the VpnSubnets parameter.
		/// </summary>
		[XmlConfigFile(Category = ExecutorName, Name = "bAllowOverVpn")]
		static bool s_allowOverVpn = true;

		/// <summary>
		/// List of subnets containing IP addresses assigned by VPN
		/// </summary>
		[XmlConfigFile(Category = ExecutorName, Name = "VpnSubnets")]
		static string[]? s_vpnSubnets = null;

		/// <summary>
		/// Whether to allow remote linking
		/// </summary>
		[XmlConfigFile(Category = ExecutorName, Name = "bAllowRemoteLinking")]
		static bool s_allowRemoteLinking = false;

		/// <summary>
		/// Whether to enable the VCCompiler=true setting. This requires an additional license for VC tools. 
		/// </summary>
		[XmlConfigFile(Category = ExecutorName, Name = "bUseVCCompilerMode")]
		static bool s_useVCCompilerMode = false;

		/// <summary>
		/// Minimum number of actions to use XGE execution.
		/// </summary>
		[XmlConfigFile(Category = ExecutorName)]
		public static int MinActions = 2;

		/// <summary>
		/// Check for a concurrent XGE build and treat the XGE executor as unavailable if it's in use.
		/// This will allow UBT to fall back to another executor such as the parallel executor. 
		/// </summary>
		[XmlConfigFile(Category = ExecutorName, Name = "bUnavailableIfInUse")]
		static bool s_unavailableIfInUse = false;
#pragma warning restore IDE0044

		private const string ProgressMarkupPrefix = "@action";

		private static readonly List<string> s_compileAutoRecover =
		[
			"C1060", // C1060: compiler is out of heap space
			"C1076", // C1076: compiler limit: internal heap limit reached
			"C2855", // C2855: command-line option 'X' inconsistent with precompiled header
			"C3435", // C3435: character set 'X' is not supported
			"C3859", // C3859: Failed to create virtual memory for PCH
		];

		private static readonly List<string> s_linkAutoRecover = ["Unexpected PDB error; OK (0)"];

		public XGE(ILogger logger)
			: base(logger)
		{
			XmlConfig.ApplyTo(this);
		}

		internal const string ExecutorName = "XGE";

		public override string Name => ExecutorName;

		public static bool TryGetXgConsoleExecutable([NotNullWhen(true)] out string? outXgConsoleExe)
		{
			// Try to get the path from the registry
			if (OperatingSystem.IsWindows())
			{
				string? xgeConsoleExe;
				if (TryGetXgConsoleExecutableFromRegistry(RegistryView.Registry32, out xgeConsoleExe))
				{
					outXgConsoleExe = xgeConsoleExe;
					return true;
				}
				if (TryGetXgConsoleExecutableFromRegistry(RegistryView.Registry64, out xgeConsoleExe))
				{
					outXgConsoleExe = xgeConsoleExe;
					return true;
				}
			}

			// Get the name of the XgConsole executable.
			string xgeConsole = "xgConsole";
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				xgeConsole = "xgConsole.exe";
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
			{
				xgeConsole = "ib_console";
			}

			// Search the path for it
			string? pathVariable = Environment.GetEnvironmentVariable("PATH");
			if (pathVariable != null)
			{
				foreach (string searchPath in pathVariable.Split(Path.PathSeparator))
				{
					try
					{
						string potentialPath = Path.Combine(searchPath, xgeConsole);
						if (File.Exists(potentialPath))
						{
							outXgConsoleExe = potentialPath;
							return true;
						}
					}
					catch (ArgumentException)
					{
						// PATH variable may contain illegal characters; just ignore them.
					}
				}
			}

			outXgConsoleExe = null;
			return false;
		}

		[SupportedOSPlatform("windows")]
		private static bool TryGetXgConsoleExecutableFromRegistry(RegistryView view, [NotNullWhen(true)] out string? outXgConsoleExe)
		{
			try
			{
				using (RegistryKey baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, view))
				{
					using (RegistryKey? key = baseKey.OpenSubKey("SOFTWARE\\Xoreax\\IncrediBuild\\Builder", false))
					{
						if (key != null)
						{
							string? folder = key.GetValue("Folder", null) as string;
							if (!String.IsNullOrEmpty(folder))
							{
								string fileName = Path.Combine(folder, "xgConsole.exe");
								if (File.Exists(fileName))
								{
									outXgConsoleExe = fileName;
									return true;
								}
							}
						}
					}
				}
			}
			catch (Exception ex)
			{
				Log.WriteException(ex, null);
			}

			outXgConsoleExe = null;
			return false;
		}

		[SupportedOSPlatform("windows")]
		static bool TryReadRegistryValue(RegistryHive hive, RegistryView view, string keyName, string valueName, [NotNullWhen(true)] out string? outCoordinator)
		{
			using (RegistryKey baseKey = RegistryKey.OpenBaseKey(hive, view))
			{
				using (RegistryKey? subKey = baseKey.OpenSubKey(keyName))
				{
					if (subKey != null)
					{
						string? coordinator = subKey.GetValue(valueName) as string;
						if (!String.IsNullOrEmpty(coordinator))
						{
							outCoordinator = coordinator;
							return true;
						}
					}
				}
			}

			outCoordinator = null;
			return false;
		}

		static bool TryGetCoordinatorHost([NotNullWhen(true)] out string? outCoordinator)
		{
			if (OperatingSystem.IsWindows())
			{
				const string KeyName = @"SOFTWARE\Xoreax\IncrediBuild\BuildService";
				const string ValueName = "CoordHost";

				return TryReadRegistryValue(RegistryHive.CurrentUser, RegistryView.Registry64, KeyName, ValueName, out outCoordinator) ||
					TryReadRegistryValue(RegistryHive.CurrentUser, RegistryView.Registry32, KeyName, ValueName, out outCoordinator) ||
					TryReadRegistryValue(RegistryHive.LocalMachine, RegistryView.Registry64, KeyName, ValueName, out outCoordinator) ||
					TryReadRegistryValue(RegistryHive.LocalMachine, RegistryView.Registry32, KeyName, ValueName, out outCoordinator);
			}
			else
			{
				outCoordinator = null;
				return false;
			}
		}

		[DllImport("iphlpapi")]
		static extern int GetBestInterface(uint dwDestAddr, ref int pdwBestIfIndex);

		static NetworkInterface? GetInterfaceForHost(string host)
		{
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				IPHostEntry hostEntry = Dns.GetHostEntry(host);
				foreach (IPAddress hostAddress in hostEntry.AddressList)
				{
					int interfaceIdx = 0;
					if (GetBestInterface(BitConverter.ToUInt32(hostAddress.GetAddressBytes(), 0), ref interfaceIdx) == 0)
					{
						foreach (NetworkInterface networkInterface in NetworkInterface.GetAllNetworkInterfaces())
						{
							IPv4InterfaceProperties properties = networkInterface.GetIPProperties().GetIPv4Properties();
							if (properties.Index == interfaceIdx)
							{
								return networkInterface;
							}
						}
					}
				}
			}
			return null;
		}

		public static bool IsHostOnVpn(string hostName, ILogger logger)
		{
			if (!OperatingSystem.IsWindows())
			{
				return false;
			}

			// If there aren't any defined subnets, just early out
			if (s_vpnSubnets == null || s_vpnSubnets.Length == 0)
			{
				return false;
			}

			// Parse all the subnets from the config file
			List<Subnet> parsedVpnSubnets = [];
			foreach (string vpnSubnet in s_vpnSubnets)
			{
				parsedVpnSubnets.Add(Subnet.Parse(vpnSubnet));
			}

			// Check if any network adapters have an IP within one of these subnets
			try
			{
				NetworkInterface? networkInterface = GetInterfaceForHost(hostName);
				if (networkInterface != null && networkInterface.OperationalStatus == OperationalStatus.Up)
				{
					IPInterfaceProperties properties = networkInterface.GetIPProperties();
					foreach (UnicastIPAddressInformation unicastAddressInfo in properties.UnicastAddresses)
					{
						byte[] addressBytes = unicastAddressInfo.Address.GetAddressBytes();
						foreach (Subnet subnet in parsedVpnSubnets)
						{
							if (subnet.Contains(addressBytes))
							{
								if (!s_allowOverVpn)
								{
									Log.TraceInformationOnce("XGE coordinator {0} will be not be used over VPN (adapter '{1}' with IP {2} is in subnet {3}). Set <XGE><bAllowOverVpn>true</bAllowOverVpn></XGE> in BuildConfiguration.xml to override.", hostName, networkInterface.Description, unicastAddressInfo.Address, subnet);
								}
								return true;
							}
						}
					}
				}
			}
			catch (Exception ex)
			{
				logger.LogWarning("Unable to check whether host {Host} is connected to VPN:\n{Ex}", hostName, ExceptionUtils.FormatExceptionDetails(ex));
			}
			return false;
		}

		public static bool IsAvailable(ILogger logger)
		{
			string? xgeConsoleExe;
			if (!TryGetXgConsoleExecutable(out xgeConsoleExe))
			{
				return false;
			}

			// on windows check the service is actually running
			if (OperatingSystem.IsWindows())
			{
				try
				{
					// will throw if the service doesn't exist, which it should if IB is present but just incase...
					using System.ServiceProcess.ServiceController sc = new("Incredibuild Agent");
					if (sc.Status != System.ServiceProcess.ServiceControllerStatus.Running)
					{
						return false;
					}
				}
				catch (Exception ex)
				{
					logger.LogDebug("Unable to query for status of Incredibuild service: {Ex}", ExceptionUtils.FormatExceptionDetails(ex));
					return false;
				}
			}

			// Check if we're connected over VPN
			if (!s_allowOverVpn && s_vpnSubnets != null && s_vpnSubnets.Length > 0)
			{
				string? coordinatorHost;
				if (TryGetCoordinatorHost(out coordinatorHost) && IsHostOnVpn(coordinatorHost, logger))
				{
					return false;
				}
			}

			// Check if there's an XGE build already running 
			if (s_unavailableIfInUse)
			{
				Process xgeProcess = new()
				{
					StartInfo = new ProcessStartInfo(
					xgeConsoleExe,
					"/Command=Unused /nowait /silent")  // The actual command here doesn't matter - it will fail with a different error code (1) than "in use" (4)
					{
						UseShellExecute = false
					}
				};
				if (Utils.RunLocalProcess(xgeProcess) == 4)
				{
					logger.LogWarning("Unable to use Incredibuild executor because a build is already in progress");
					return false;

				}
			}

			return true;
		}

		private TelemetryExecutorEvent? _telemetryEvent;

		/// <inheritdoc/>
		public override TelemetryExecutorEvent? GetTelemetryEvent() => _telemetryEvent;

		// precompile the Regex needed to parse the XGE output (the ones we want are of the form "File (Duration at +time)"
		//private static Regex XGEDurationRegex = new Regex(@"(?<Filename>.*) *\((?<Duration>[0-9:\.]+) at [0-9\+:\.]+\)", RegexOptions.ExplicitCapture);

		public static void ExportActions(List<LinkedAction> actionsToExecute, ILogger logger)
		{
			for (int fileNum = 0; ; fileNum++)
			{
				string outFile = Path.Combine(Unreal.EngineDirectory.FullName, "Intermediate", "Build", String.Format("UBTExport.{0}.xge.xml", fileNum.ToString("D3")));
				if (!File.Exists(outFile))
				{
					ExportActions(actionsToExecute, outFile, logger);
					break;
				}
			}
		}

		public static void ExportActions(List<LinkedAction> actionsToExecute, string outFile, ILogger logger)
		{
			WriteTaskFile(actionsToExecute, outFile, ProgressWriter.s_writeMarkup, xgeExport: true, logger);
			logger.LogInformation("XGEEXPORT: Exported '{OutFile}'", outFile);
		}

		/// <inheritdoc/>
		public override Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> actionsToExecute, ILogger logger)
		{
			return Task.FromResult(ExecuteActions(actionsToExecute, logger));
		}

		bool ExecuteActions(IEnumerable<LinkedAction> actions, ILogger logger)
		{
			if (!actions.Any())
			{
				return true;
			}

			// Write the actions to execute to a XGE task file.
			string xgeTaskFilePath = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "Build", "XGETasks.xml").FullName;
			WriteTaskFile(actions, xgeTaskFilePath, true, false, logger);

			return ExecuteTaskFileWithProgressMarkup(xgeTaskFilePath, [.. actions], logger);
		}

		/// <summary>
		/// Writes a XGE task file containing the specified actions to the specified file path.
		/// </summary>
		static void WriteTaskFile(IEnumerable<LinkedAction> inActions, string taskFilePath, bool progressMarkup, bool xgeExport, ILogger logger)
		{
			bool hostOnVpn = TryGetCoordinatorHost(out string? coordinatorHost) && IsHostOnVpn(coordinatorHost, logger);

			Dictionary<string, string> exportEnv = [];

			List<LinkedAction> actions = [.. inActions];
			if (xgeExport)
			{
				IDictionary currentEnvironment = Environment.GetEnvironmentVariables();
				foreach (Nullable<System.Collections.DictionaryEntry> pair in currentEnvironment)
				{
					if (pair.HasValue)
					{
						if (!UnrealBuildTool.InitialEnvironment!.Contains(pair.Value.Key) || (string)(UnrealBuildTool.InitialEnvironment[pair.Value.Key]!) != (string)(pair.Value.Value!))
						{
							exportEnv.Add((string)(pair.Value.Key), (string)(pair.Value.Value!));
						}
					}
				}
			}

			XmlDocument xgeTaskDocument = new();

			// <BuildSet FormatVersion="1">...</BuildSet>
			XmlElement buildSetElement = xgeTaskDocument.CreateElement("BuildSet");
			xgeTaskDocument.AppendChild(buildSetElement);
			buildSetElement.SetAttribute("FormatVersion", "1");

			// <Environments>...</Environments>
			XmlElement environmentsElement = xgeTaskDocument.CreateElement("Environments");
			buildSetElement.AppendChild(environmentsElement);

			// <Environment Name="Default">...</CompileEnvironment>
			XmlElement environmentElement = xgeTaskDocument.CreateElement("Environment");
			environmentsElement.AppendChild(environmentElement);
			environmentElement.SetAttribute("Name", "Default");

			// <Tools>...</Tools>
			XmlElement toolsElement = xgeTaskDocument.CreateElement("Tools");
			environmentElement.AppendChild(toolsElement);

			if (exportEnv.Count > 0)
			{
				// <Variables>...</Variables>
				XmlElement variablesElement = xgeTaskDocument.CreateElement("Variables");
				environmentElement.AppendChild(variablesElement);

				foreach (KeyValuePair<string, string> pair in exportEnv)
				{
					// <Variable>...</Variable>
					XmlElement variableElement = xgeTaskDocument.CreateElement("Variable");
					variablesElement.AppendChild(variableElement);
					variableElement.SetAttribute("Name", pair.Key);
					variableElement.SetAttribute("Value", pair.Value);
				}
			}

			for (int actionIndex = 0; actionIndex < actions.Count; actionIndex++)
			{
				LinkedAction action = actions[actionIndex];

				// Don't allow remote linking if on VPN.
				bool canExecuteRemotely = action.CanExecuteRemotely && action.CanExecuteRemotelyWithXGE;
				if (canExecuteRemotely && action.ActionType == ActionType.Link)
				{
					if (hostOnVpn || !s_allowRemoteLinking)
					{
						canExecuteRemotely = false;
					}
				}

				// <Tool ... />
				XmlElement toolElement = xgeTaskDocument.CreateElement("Tool");
				toolsElement.AppendChild(toolElement);
				toolElement.SetAttribute("Name", String.Format("Tool{0}", actionIndex));
				toolElement.SetAttribute("AllowRemote", canExecuteRemotely.ToString());

				// The XGE documentation says that 'AllowIntercept' must be set to 'true' for all tools where 'AllowRemote' is enabled
				toolElement.SetAttribute("AllowIntercept", canExecuteRemotely.ToString());

				string outputPrefix = "";
				if (progressMarkup)
				{
					outputPrefix += $"{ProgressMarkupPrefix}_{actionIndex} ";
				}
				if (action.ShouldOutputStatusDescription)
				{
					outputPrefix += action.StatusDescription;
				}
				if (outputPrefix.Length > 0)
				{
					toolElement.SetAttribute("OutputPrefix", outputPrefix);
				}
				if (action.GroupNames.Count > 0)
				{
					toolElement.SetAttribute("GroupPrefix", String.Format("** For {0} **", String.Join(" + ", action.GroupNames)));
				}

				toolElement.SetAttribute("Params", action.CommandArguments);
				toolElement.SetAttribute("Path", action.CommandPath.FullName);
				toolElement.SetAttribute("SkipIfProjectFailed", "true");
				if (action.ActionType == ActionType.Compile && s_useVCCompilerMode)
				{
					string fileName = action.CommandPath.GetFileName();
					if (fileName.Equals("cl.exe", StringComparison.OrdinalIgnoreCase))
					{
						toolElement.SetAttribute("VCCompiler", "true");
					}
				}
				if (action.IsClangCompiler)
				{
					toolElement.SetAttribute("AutoReserveMemory", "*.gch");
				}
				else
				{
					toolElement.SetAttribute("AutoReserveMemory", "*.pch");
				}
				toolElement.SetAttribute(
					"OutputFileMasks",
					String.Join(
						",",
						action.ProducedItems.Select(
							delegate (FileItem producedItem) { return producedItem.Location.GetFileName(); }
							).ToArray()
						)
					);

				if (action.ActionType == ActionType.Compile)
				{
					toolElement.SetAttribute("AutoRecover", String.Join(',', s_compileAutoRecover));
				}
				else if (action.ActionType == ActionType.Link)
				{
					toolElement.SetAttribute("AutoRecover", String.Join(',', s_linkAutoRecover));
				}
			}

			// <Project Name="Default" Env="Default">...</Project>
			XmlElement projectElement = xgeTaskDocument.CreateElement("Project");
			buildSetElement.AppendChild(projectElement);
			projectElement.SetAttribute("Name", "Default");
			projectElement.SetAttribute("Env", "Default");

			for (int actionIndex = 0; actionIndex < actions.Count; actionIndex++)
			{
				LinkedAction action = actions[actionIndex];

				// <Task ... />
				XmlElement taskElement = xgeTaskDocument.CreateElement("Task");
				projectElement.AppendChild(taskElement);
				taskElement.SetAttribute("SourceFile", "");
				taskElement.SetAttribute("Caption", action.StatusDescription);
				taskElement.SetAttribute("Name", String.Format("Action{0}", actionIndex));
				taskElement.SetAttribute("Tool", String.Format("Tool{0}", actionIndex));
				taskElement.SetAttribute("WorkingDir", action.WorkingDirectory.FullName);
				taskElement.SetAttribute("SkipIfProjectFailed", "true");
				taskElement.SetAttribute("AllowRestartOnLocal", "true");

				// Create a semi-colon separated list of the other tasks this task depends on the results of.
				List<string> dependencyNames = [];
				foreach (LinkedAction prerequisiteAction in action.PrerequisiteActions)
				{
					if (actions.Contains(prerequisiteAction))
					{
						dependencyNames.Add(String.Format("Action{0}", actions.IndexOf(prerequisiteAction)));
					}
				}

				if (dependencyNames.Count > 0)
				{
					taskElement.SetAttribute("DependsOn", String.Join(";", dependencyNames.ToArray()));
				}
			}

			// Write the XGE task XML to a temporary file.
			using (FileStream outputFileStream = new(taskFilePath, FileMode.Create, FileAccess.Write))
			{
				xgeTaskDocument.Save(outputFileStream);
			}
		}

		/// <summary>
		/// The possible result of executing tasks with XGE.
		/// </summary>
		enum ExecutionResult
		{
			Unavailable,
			TasksFailed,
			TasksSucceeded,
		}

		/// <summary>
		/// Executes the tasks in the specified file.
		/// </summary>
		/// <param name="taskFilePath">- The path to the file containing the tasks to execute in XGE XML format.</param>
		/// <param name="outputEventHandler"></param>
		/// <param name="actionCount"></param>
		/// <param name="logger"></param>
		/// <returns>Indicates whether the tasks were successfully executed.</returns>
		[SuppressMessage("Interoperability", "CA1416:Validate platform compatibility", Justification = "Registry only checked on Windows HostPlatform")]
		bool ExecuteTaskFile(string taskFilePath, DataReceivedEventHandler outputEventHandler, int actionCount, ILogger logger)
		{
			// A bug in the UCRT can cause XGE to hang on VS2015 builds. Figure out if this hang is likely to effect this build and workaround it if able.
			// @todo: There is a KB coming that will fix this. Once that KB is available, test if it is present. Stalls will not be a problem if it is.
			//
			// Stalls are possible. However there is a workaround in XGE build 1659 and newer that can avoid the issue.
			string? xgeVersion = (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64) ? (string?)Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Wow6432Node\Xoreax\IncrediBuild\Builder", "Version", null) : null;
			if (xgeVersion != null)
			{
				int xgeBuildNumber;
				if (Int32.TryParse(xgeVersion, out xgeBuildNumber))
				{
					// Per Xoreax support, subtract 1001000 from the registry value to get the build number of the installed XGE.
					if (xgeBuildNumber - 1001000 >= 1659)
					{
						_xgeNoWatchdogThread = true;
					}
					// @todo: Stalls are possible and we don't have a workaround. What should we do? Most people still won't encounter stalls, we don't really
					// want to disable XGE on them if it would have worked.
				}
			}

			string? xgeConsolePath;
			if (!TryGetXgConsoleExecutable(out xgeConsolePath))
			{
				throw new BuildException("Unable to find xgConsole executable.");
			}

			bool silentCompileOutput = false;
			string silentOption = silentCompileOutput ? "/Silent" : "";

			ProcessStartInfo xgeStartInfo = new(
				xgeConsolePath,
				String.Format("\"{0}\" /Rebuild /NoWait {1} /NoLogo {2} /ShowAgent /ShowTime {3}",
					taskFilePath,
					_stopXGECompilationAfterErrors ? "/StopOnErrors" : "",
					silentOption,
					_xgeNoWatchdogThread ? "/no_watchdog_thread" : "")
				);
			xgeStartInfo.UseShellExecute = false;
			xgeStartInfo.Arguments += " /Title=\"UnrealBuildTool Compile\"";

			// Use the IDE-integrated Incredibuild monitor to display progress.
			xgeStartInfo.Arguments += " /UseIdeMonitor";

			// Optionally display the external XGE monitor.
			if (_showXGEMonitor)
			{
				xgeStartInfo.Arguments += " /OpenMonitor";
			}

			try
			{
				// Start the process, redirecting stdout/stderr if requested.
				using Process xgeProcess = new();
				xgeProcess.StartInfo = xgeStartInfo;
				bool shouldRedirectOuput = outputEventHandler != null;
				if (shouldRedirectOuput)
				{
					xgeStartInfo.RedirectStandardError = true;
					xgeStartInfo.RedirectStandardOutput = true;
					xgeProcess.EnableRaisingEvents = true;
					xgeProcess.OutputDataReceived += outputEventHandler;
					xgeProcess.ErrorDataReceived += outputEventHandler;
				}
				xgeProcess.Start();
				if (shouldRedirectOuput)
				{
					xgeProcess.BeginOutputReadLine();
					xgeProcess.BeginErrorReadLine();
				}

				logger.LogInformation("Distributing {NumAction} action{ActionS} to XGE",
					actionCount,
					actionCount == 1 ? "" : "s");

				// Wait until the process is finished and return whether it all the tasks successfully executed.
				xgeProcess.WaitForExit();
				return xgeProcess.ExitCode == 0;
			}
			catch (Exception ex)
			{
				Log.WriteException(ex, null);
				return false;
			}
		}

		/// <summary>
		/// Executes the tasks in the specified file, parsing progress markup as part of the output.
		/// </summary>
		bool ExecuteTaskFileWithProgressMarkup(string taskFilePath, LinkedAction[] actions, ILogger logger)
		{
			int numActions = actions.Length;
			using (ProgressWriter writer = new("Compiling C++ source files...", false, logger))
			{
				int numCompletedActions = 0;
				string progressText = String.Empty;
				string commandDescription = String.Empty;
				HashSet<int> reportedActionIndices = [];

				// Create a wrapper delegate that will parse the output actions
				DataReceivedEventHandler eventHandlerWrapper = (sender, args) =>
				{
					if (args.Data != null)
					{
						string text = args.Data;
						if (text.StartsWith(ProgressMarkupPrefix, StringComparison.Ordinal))
						{
							// Code below should not need to be tested for success but if some logging from XGE is wrong we just gracefully ignore it and accept that counting might end up wrong
							int actionIndex = -1;
							int markupLength = ProgressMarkupPrefix.Length;
							int endOfMarkupPrefix = text.IndexOf(' ', markupLength);
							if (endOfMarkupPrefix != -1)
							{
								markupLength = endOfMarkupPrefix + 1;
								if (Int32.TryParse(text.AsSpan(ProgressMarkupPrefix.Length + 1, endOfMarkupPrefix - ProgressMarkupPrefix.Length - 1), out actionIndex))
								{
									// We keep track of the actions that we have already reported so NumCompletedActions match up with NumActions
									if (reportedActionIndices.Add(actionIndex))
									{
										writer.Write(++numCompletedActions, numActions);
									}
								}
							}
							// Flush old progress text
							if (!String.IsNullOrEmpty(progressText))
							{
								logger.LogInformation("[{NumCompletedActions}/{NumActions}] Complete {ProgressText}", numCompletedActions, numActions, progressText);
								progressText = String.Empty;
							}

							commandDescription = actionIndex != -1 ? actions[actionIndex].CommandDescription + " " : String.Empty;

							// Strip out anything that is just an XGE timer. Some programs don't output anything except the progress text.
							text = args.Data.Substring(markupLength);
							if (text.StartsWith(" (", StringComparison.Ordinal) && text.EndsWith(')'))
							{
								// Write the progress text with the next line of output if the current doesn't have any status.
								progressText = text.Trim();
								return;
							}

							logger.LogInformation("[{NumCompletedActions}/{NumActions}] {CommandDescription}{Text}", numCompletedActions, numActions, commandDescription, text);
							return;
						}
						if (!String.IsNullOrEmpty(progressText))
						{
							logger.LogInformation("[{NumCompletedActions}/{NumActions}] {CommandDescription}{Text} {ProgressText}", numCompletedActions, numActions, commandDescription, text, progressText);
							progressText = String.Empty;
							commandDescription = String.Empty;
							return;
						}
						WriteToolOutput(text);
					}
				};

				DateTime startTimeUTC = DateTime.UtcNow;

				// Run through the standard XGE executor
				bool result = ExecuteTaskFile(taskFilePath, eventHandlerWrapper, numActions, logger);

				_telemetryEvent = new TelemetryExecutorEvent(Name, startTimeUTC, result, numActions, -1, -1, 0, 0, DateTime.UtcNow, 0, 0);

				return result;
			}
		}
	}
}
