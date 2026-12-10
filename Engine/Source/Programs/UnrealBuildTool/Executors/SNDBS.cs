// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Net;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.ServiceProcess;
using System.Text.Json;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	sealed class SNDBS : ActionExecutor
	{
		internal const string ExecutorName = "SNDBS";

		public override string Name => ExecutorName;

		private static readonly string? s_programFilesx86 = Environment.GetEnvironmentVariable("ProgramFiles(x86)");
		private static readonly string? s_sceRoot = Environment.GetEnvironmentVariable("SCE_ROOT_DIR");

		private static string FindDbsExe(string exeName)
		{
			string installPath = Path.Combine(s_programFilesx86 ?? String.Empty, "SCE", "Common", "SN-DBS", "bin", exeName);
			if (File.Exists(installPath))
			{
				return installPath;
			}
			else
			{
				// Legacy install location using SCE_ROOT_DIR
				return Path.Combine(s_sceRoot ?? String.Empty, "Common", "SN-DBS", "bin", exeName);
			}
		}

		private static string SNDBSBuildExe => FindDbsExe("dbsbuild.exe");
		private static string SNDBSUtilExe => FindDbsExe("dbsutil.exe");

		private static readonly DirectoryReference s_intermediateDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "Build", "SNDBS");
		private static readonly FileReference s_includeRewriteRulesFile = FileReference.Combine(s_intermediateDir, "include-rewrite-rules.ini");
		private static readonly FileReference s_scriptFile = FileReference.Combine(s_intermediateDir, "sndbs.json");
		private static readonly JsonSerializerOptions s_scriptSerializerOptions = new() { Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping };

		private readonly Dictionary<string, string> _globalTemplates = [];

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by XML configuration.
		/// <summary>
		/// When enabled, dependency scanning is prioritized to avoid being slowed down by running local jobs.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bPrioritizeDependencyScanning")]
		bool _prioritizeDependencyScanning = false;

		/// <summary>
		/// When enabled, SN-DBS will stop compiling targets after a compile error occurs.  Recommended, as it saves computing resources for others.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bStopSNDBSCompilationAfterErrors")]
		bool _stopSNDBSCompilationAfterErrors = false;

		/// <summary>
		/// When set to false, SNDBS will not be enabled when running connected to the coordinator over VPN. Configure VPN-assigned subnets via the VpnSubnets parameter.
		/// </summary>
		[XmlConfigFile(Category = "SNDBS", Name = "bAllowOverVpn")]
		static bool s_allowOverVpn = true;

		/// <summary>
		/// List of subnets containing IP addresses assigned by VPN
		/// </summary>
		[XmlConfigFile(Category = "SNDBS", Name = "VpnSubnets")]
		static string[]? s_vpnSubnets = null;
#pragma warning restore IDE0044

		private const string ProgressMarkupPrefix = "@action:";

		private readonly IReadOnlyList<TargetDescriptor> _targetDescriptors;

		public SNDBS(IEnumerable<TargetDescriptor> inTargetDescriptors, ILogger logger)
			: base(logger)
		{
			XmlConfig.ApplyTo(this);
			_targetDescriptors = [.. inTargetDescriptors];
		}

		public SNDBS AddTemplate(string exeName, string templateContents)
		{
			_globalTemplates.Add(exeName, templateContents);
			return this;
		}

		static bool TryGetBrokerHost([NotNullWhen(true)] out string? outBroker)
		{
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				string brokerHostName = "";
				Regex findHost = new(@"Active broker is ""(\S +)"" \((\S+)\)");
				Process localProcess = new();
				localProcess.StartInfo = new ProcessStartInfo(SNDBSUtilExe, $"-connected");
				localProcess.OutputDataReceived += (sender, args) =>
				{
					if (args.Data != null)
					{
						Match result = findHost.Match(args.Data);
						if (result.Success)
						{
							brokerHostName = result.Groups[1].Value;
						}
					}
				};
				if (Utils.RunLocalProcess(localProcess) == 1 && brokerHostName.Length > 0)
				{
					outBroker = brokerHostName;
					return true;
				}
			}

			outBroker = null;
			return false;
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
				logger.LogWarning("Unable to check whether host {HostName} is connected to VPN:\n{Ex}", hostName, ExceptionUtils.FormatExceptionDetails(ex));
			}
			return false;
		}

		public static bool IsAvailable(ILogger logger)
		{
			// Check the executable exists on disk
			if (!File.Exists(SNDBSBuildExe))
			{
				return false;
			}

			// Check the service is running
			if (OperatingSystem.IsWindows() && !ServiceController.GetServices().Any(s => OperatingSystem.IsWindows() && s.ServiceName.StartsWith("SNDBS", StringComparison.Ordinal) && s.Status == ServiceControllerStatus.Running))
			{
				return false;
			}

			// Check if we're connected over VPN
			if (!s_allowOverVpn && s_vpnSubnets != null && s_vpnSubnets.Length > 0)
			{
				string? brokerHost;
				if (TryGetBrokerHost(out brokerHost) && IsHostOnVpn(brokerHost, logger))
				{
					return false;
				}
			}

			return true;
		}

		private TelemetryExecutorEvent? _telemetryEvent;

		/// <inheritdoc/>
		public override TelemetryExecutorEvent? GetTelemetryEvent() => _telemetryEvent;

		/// <inheritdoc/>
		public override Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> actionsToExecute, ILogger logger)
		{
			return Task.FromResult(ExecuteActions(actionsToExecute, logger));
		}

		[SupportedOSPlatform("windows")]
		private static string? GetInstalledSNDBSVersion()
		{
			return (string?)Registry.GetValue(@"HKEY_LOCAL_MACHINE\SOFTWARE\Wow6432Node\SCE\Common\SN-DBS", "Version", null);
		}

		bool ExecuteActions(IEnumerable<LinkedAction> actions, ILogger logger)
		{
			if (!actions.Any())
			{
				return true;
			}

			if (!OperatingSystem.IsWindows())
			{
				throw new BuildException("SN-DBS is only supported on Windows.");
			}

			// UE requires SN-DBS 2.6.10.1020 or later to avoid issues that may arise when compiling multiple platforms
			// at once. To ease the pain of engine upgrades, we are temporarily maintaining support for older versions.
			// When using older versions, a build failure will occur if the scenario requiring the newer version is
			// encountered.
			bool usePerJobToolTemplates = false;

			string? sndbsVersionString = GetInstalledSNDBSVersion();

			if (sndbsVersionString != null)
			{
				Version installedVersion = new(sndbsVersionString);
				Version requiredVersion = new("2.6.10.1020");

				if (installedVersion >= requiredVersion)
				{
					usePerJobToolTemplates = true;
				}
			}
			else
			{
				throw new BuildException("Failed to read SN-DBS version from registry.");
			}

			// Clean the intermediate directory in case there are any leftovers from previous builds
			if (DirectoryReference.Exists(s_intermediateDir))
			{
				DirectoryReference.Delete(s_intermediateDir, true);
			}

			DirectoryReference.CreateDirectory(s_intermediateDir);
			if (!DirectoryReference.Exists(s_intermediateDir))
			{
				throw new BuildException($"Failed to create directory \"{s_intermediateDir}\".");
			}

			int idCounter = 0;
			// Build the json script file to describe all the actions and their dependencies
			Dictionary<LinkedAction, string> actionIds = actions.ToDictionary(a => a, a => new Guid(++idCounter, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0).ToString());
			File.WriteAllText(s_scriptFile.FullName, JsonSerializer.Serialize(new Dictionary<string, object>()
			{
				["jobs"] = actions.Select(a =>
				{
					Dictionary<string, object> job = new()
					{
						["id"] = actionIds[a],
						["title"] = a.StatusDescription,
						["command"] = $"\"{a.CommandPath}\" {a.CommandArguments}",
						["working_directory"] = a.WorkingDirectory.FullName,
						["dependencies"] = a.PrerequisiteActions.Select(p => actionIds[p]).ToArray(),
						["run_locally"] = !(a.CanExecuteRemotely && a.CanExecuteRemotelyWithSNDBS)
					};

					// Associate this job with the platform-specific template directory
					if (usePerJobToolTemplates)
					{
						if (a.Target != null)
						{
							// JSON format needs this to be an array, even though we only use one directory
							DirectoryReference[] toolTemplateDirectories = [DirectoryReference.Combine(s_intermediateDir, a.Target.Platform.ToString())];

							job["tool_template_directories"] = toolTemplateDirectories;
						}
					}

					if (a.PrerequisiteItems.Any())
					{
						job["explicit_input_files"] = a.PrerequisiteItems
							.Where(i => !(i.AbsolutePath.EndsWith(".rsp", System.StringComparison.Ordinal) || i.AbsolutePath.EndsWith(".response", System.StringComparison.Ordinal)))
							.Select(i => new Dictionary<string, object>()
								{
									["filename"] = i.AbsolutePath
								})
							.ToList();
					}

					// Look for any prerequisite actions that produce .pch files and add any .cpp files they depend on
					List<Dictionary<string, object>>? explicitInputFiles = job.TryGetValue("explicit_input_files", out object? value) ? value as List<Dictionary<string, object>> : null;

					explicitInputFiles?.AddRange(a.PrerequisiteActions
						.Where(prereq => prereq.ProducedItems.Any(produced => produced.AbsolutePath.EndsWith(".gch", System.StringComparison.Ordinal) || produced.AbsolutePath.EndsWith(".pch", System.StringComparison.Ordinal)))
						.SelectMany(prereq => prereq.PrerequisiteItems, (_, prereqFile) => prereqFile.AbsolutePath)
						.Where(path => path.EndsWith(".cpp", StringComparison.Ordinal))
						.Select(path => new Dictionary<string, object>()
						{
							["filename"] = path
						}));

					// When using clang-cl, any time the PCH is included we need to include the corresponding .cpp file.
					// This is because the AST in the PCH file references this file and without it we get a "malformed
					// or corrupted AST file" error stating it could not find the .cpp file.
					//
					// The file is tiny and harmless to include when not using clang-cl.
					List<Dictionary<string, object>>? precompiledDependencies = explicitInputFiles?.Select(file => file["filename"].ToString())
						.Where(path => path != null && path.EndsWith(".h.pch", System.StringComparison.Ordinal))
						.Select(path => path!.Replace(".h.pch", ".cpp", StringComparison.Ordinal))
						.Select(path => new Dictionary<string, object>()
						{
							["filename"] = path
						}).ToList();

					if (precompiledDependencies != null)
					{
						explicitInputFiles?.AddRange(precompiledDependencies);
					}

					string commandDescription = String.IsNullOrWhiteSpace(a.CommandDescription) ? a.ActionType.ToString() : a.CommandDescription;
					job["echo"] = $"{ProgressMarkupPrefix}{commandDescription}:{a.StatusDescription}";

					return job;
				}).ToArray()
			}, s_scriptSerializerOptions));

			PrepareToolTemplates(usePerJobToolTemplates);
			bool hasRewrites = GenerateSNDBSIncludeRewriteRules();

			IEnumerable<string> configList = _targetDescriptors.Select(descriptor => $"{descriptor.Name}|{descriptor.Platform}|{descriptor.Configuration}");
			string configDescription = String.Join(",", configList);

			// The per-job "tool_template_directories" take precedent over the value passed to -templates. We use the
			// -templates for GlobalTemplates.
			ProcessStartInfo startInfo = new(
				SNDBSBuildExe,
				$"-q -p \"{configDescription}\" -s \"{s_scriptFile}\" -templates \"{s_intermediateDir}\""
				);
			startInfo.UseShellExecute = false;
			if (hasRewrites)
			{
				startInfo.Arguments += $" --include-rewrite-rules \"{s_includeRewriteRulesFile}\"";
			}
			if (!_stopSNDBSCompilationAfterErrors)
			{
				startInfo.Arguments += " -k";
			}
			if (_prioritizeDependencyScanning)
			{
				startInfo.Arguments += " --prioritize-dependency-scanning";
			}
			return ExecuteProcessWithProgressMarkup(startInfo, actions.Count(), logger);
		}

		/// <summary>
		/// Executes the process, parsing progress markup as part of the output.
		/// </summary>
		private bool ExecuteProcessWithProgressMarkup(ProcessStartInfo sndbsStartInfo, int numActions, ILogger logger)
		{
			using (ProgressWriter writer = new("Compiling C++ source files...", false, logger))
			{
				int numCompletedActions = 0;
				string currentStatus = "";

				// Create a wrapper delegate that will parse the output actions
				DataReceivedEventHandler eventHandlerWrapper = (sender, args) =>
				{
					if (args.Data != null)
					{
						string text = args.Data;
						if (text.StartsWith(ProgressMarkupPrefix, StringComparison.Ordinal))
						{
							writer.Write(++numCompletedActions, numActions);

							text = args.Data.Substring(ProgressMarkupPrefix.Length).Trim();
							string[] actionInfo = text.Split(':');
							logger.LogInformation("[{NumCompletedActions}/{NumActions}] {ActionInfo0} {ActionInfo1}", numCompletedActions, numActions, actionInfo[0], actionInfo[1]);
							currentStatus = actionInfo[1];
							return;
						}
						// Suppress redundant tool output of status we already printed (e.g., msvc cl prints compile unit name always)
						if (!text.Equals(currentStatus, StringComparison.Ordinal))
						{
							WriteToolOutput(text);
						}
					}
				};

				try
				{
					// Start the process, redirecting stdout/stderr if requested.
					DateTime startTimeUTC = DateTime.UtcNow;
					using Process localProcess = new();
					localProcess.StartInfo = sndbsStartInfo;
					sndbsStartInfo.RedirectStandardError = true;
					sndbsStartInfo.RedirectStandardOutput = true;
					localProcess.EnableRaisingEvents = true;
					localProcess.OutputDataReceived += eventHandlerWrapper;
					localProcess.ErrorDataReceived += eventHandlerWrapper;

					localProcess.Start();

					localProcess.BeginOutputReadLine();
					localProcess.BeginErrorReadLine();

					logger.LogInformation("Distributing {NumAction} action{ActionS} to SN-DBS",
						numActions,
						numActions == 1 ? "" : "s");

					// Wait until the process is finished and return whether it all the tasks successfully executed.
					localProcess.WaitForExit();
					bool result = localProcess.ExitCode == 0;

					_telemetryEvent = new TelemetryExecutorEvent(Name, startTimeUTC, result, numActions, -1, -1, 0, 0, DateTime.UtcNow, 0, 0);
					return result;
				}
				catch (Exception ex)
				{
					Log.WriteException(ex, null);
					return false;
				}
			}
		}

		private void PrepareToolTemplates(bool usePerJobToolTemplates)
		{
			// Get distinct platforms being used in this build.
			List<UnrealTargetPlatform> targetPlatforms = [.. _targetDescriptors
				.Select(targetDescriptor => targetDescriptor.Platform)
				.Distinct()];

			if (usePerJobToolTemplates)
			{
				// Write templates to a per-platform directory. Each job will refer to the directory of the associated
				// platform. This allows different platforms to have different templates for a tool of the same name.
				foreach (UnrealTargetPlatform targetPlatform in targetPlatforms)
				{
					UEBuildPlatform? buildPlatform = UEBuildPlatform.GetBuildPlatform(targetPlatform);

					if (buildPlatform == null)
					{
						continue;
					}

					// Create the directory even if there are no templates to avoid an error when the JSON references a
					// non-existant directory.
					DirectoryReference platformTemplateDir = DirectoryReference.Combine(s_intermediateDir, buildPlatform.Platform.ToString());
					DirectoryReference.CreateDirectory(platformTemplateDir);

					// Not all platforms specify their own templates
					IReadOnlyDictionary<string, string>? platformTemplates = buildPlatform.GetSNDBSToolTemplates();

					if (platformTemplates == null)
					{
						continue;
					}

					WriteToolTemplates(platformTemplates, platformTemplateDir);
				}

				// Global templates are always written to the directory passed to 'dbsbuild -templates'. This gets
				// searched last, ensuring the per-job directories always override it.
				WriteToolTemplates(_globalTemplates, s_intermediateDir);
			}
			else
			{
				// Older versions of SN-DBS have no way to disambiguate templates for a tool of the same name. This is
				// only a problem when building multiple platforms at the same time that are using a different template
				// for a tool of the same name. To provide a smoother upgrade path, we support using older versions of
				// SN-DBS provided this scenario is not encountered.
				//
				// For example, if platforms A and B both have a tool named "compiler.exe" requiring a different
				// template, that will produce a build error indicating an upgrade is required. However, compiling A by
				// itself would work fine as would any other combination of platforms that did not include both A and B.
				//
				// If encountering this error, the recommended resolution is to upgrade SN-DBS to 2.6.10.1020 or later.

				Dictionary<string, string> mergedTemplates = [];

				foreach (UnrealTargetPlatform targetPlatform in targetPlatforms)
				{
					UEBuildPlatform? buildPlatform = UEBuildPlatform.GetBuildPlatform(targetPlatform);

					if (buildPlatform == null)
					{
						continue;
					}

					IReadOnlyDictionary<string, string>? platformTemplates = buildPlatform.GetSNDBSToolTemplates();

					if (platformTemplates == null)
					{
						continue;
					}

					// Merge all platform templates into a single set. Two platforms may specify an identical template
					// for the same tool.
					foreach (KeyValuePair<string, string> template in platformTemplates)
					{
						string? prevValue;
						if (mergedTemplates.TryGetValue(template.Key, out prevValue))
						{
							if (prevValue != null && !prevValue.Equals(template.Value, StringComparison.Ordinal))
							{
								throw new BuildException($"Conflicting SN-DBS tool template. {buildPlatform} specifies a template for \"{template.Key}\", but another platform is using a different template for the same tool. Upgrade SN-DBS to version 2.6.10.1020 or later to resolve this problem.");
							}
						}
						else
						{
							mergedTemplates.Add(template.Key, template.Value);
						}
					}
				}

				// Now merge in any manually added templates
				foreach (KeyValuePair<string, string> template in _globalTemplates)
				{
					string? prevValue;
					if (mergedTemplates.TryGetValue(template.Key, out prevValue))
					{
						throw new BuildException($"Conflicting SN-DBS tool templates. Template for \"{template.Key}\" added via AddTemplate() conflicts with a platform-provided template.");
					}
					else
					{
						mergedTemplates.Add(template.Key, template.Value);
					}
				}

				WriteToolTemplates(mergedTemplates, s_intermediateDir);
			}
		}

		private static void WriteToolTemplates(IReadOnlyDictionary<string, string> templates, DirectoryReference directory)
		{
			foreach (KeyValuePair<string, string> template in templates)
			{
				FileReference templateFile = FileReference.Combine(directory, $"{template.Key}.sn-dbs-tool.ini");
				string templateText = template.Value;

				foreach (Nullable<DictionaryEntry> variable in Environment.GetEnvironmentVariables(EnvironmentVariableTarget.Process))
				{
					if (variable.HasValue)
					{
						templateText = templateText.Replace($"{{{variable.Value.Key}}}", variable.Value.Value!.ToString(), StringComparison.Ordinal);
					}
				}

				File.WriteAllText(templateFile.FullName, templateText);
			}
		}

		private bool GenerateSNDBSIncludeRewriteRules()
		{
			// Get all distinct platform names being used in this build.
			List<string> platforms = [.. _targetDescriptors
				.Select(targetDescriptor => UEBuildPlatform.GetBuildPlatform(targetDescriptor.Platform).GetPlatformName())
				.Distinct()];

			if (platforms.Count > 0)
			{
				// language=regex
				string[] lines =
				[
					@"pattern1=^COMPILED_PLATFORM_HEADER\(\s*([^ ,]+)\s*\)",
					$"expansions1={String.Join("|", platforms.Select(name => $"{name}/{name}$1|{name}$1"))}",

					@"pattern2=^COMPILED_PLATFORM_HEADER_GENERATED\(\s*([^ ,]+)\s*\)",
					$"expansions2={String.Join("|", platforms.Select(name => $"{name}$1"))}",

					@"pattern3=^COMPILED_PLATFORM_HEADER_WITH_PREFIX\(\s*([^ ,]+)\s*,\s*([^ ,]+)\s*\)",
					$"expansions3={String.Join("|", platforms.Select(name => $"$1/{name}/{name}$2|$1/{name}$2"))}",

					@"pattern4=^[A-Z]{5}_PLATFORM_HEADER_NAME\(\s*([^ ,]+)\s*\)",
					$"expansions4={String.Join("|", platforms.Select(name => $"{name}/{name}$1|{name}$1"))}",

					@"pattern5=^[A-Z]{5}_PLATFORM_HEADER_NAME_WITH_PREFIX\(\s*([^ ,]+)\s*,\s*([^ ,]+)\s*\)",
					$"expansions5={String.Join("|", platforms.Select(name => $"$1/{name}/{name}$2|$1/{name}$2"))}"
				];

				File.WriteAllText(s_includeRewriteRulesFile.FullName, String.Join(Environment.NewLine, ["[computed-include-rules]", .. lines]));
				return true;
			}
			else
			{
				return false;
			}
		}
	}
}
