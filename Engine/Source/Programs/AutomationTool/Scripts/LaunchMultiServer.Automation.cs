// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildBase;
using UnrealBuildTool;
using AutomationScripts;
using EpicGames.Core;
using System.Linq;
using Microsoft.Extensions.Logging;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;

using Microsoft.VisualStudio.OLE.Interop;
using System.Runtime.Versioning;

namespace AutomationTool
{
	class ProcessDebugger
	{
		[SupportedOSPlatform("windows")]
		[DllImport("ole32.dll")]
		public static extern int CreateBindCtx(int reserved, out IBindCtx ppbc);

		[SupportedOSPlatform("windows")]
		[DllImport("ole32.dll")]
		public static extern int GetRunningObjectTable(int reserved, out IRunningObjectTable prot);

		public static void DebugProcess(int ProcessID, BuildCommand Command, ProjectParams Params)
		{
			if (OperatingSystem.IsWindows())
			{
				if (CommandUtils.ParseParam(Command.Params, "Rider"))
				{
					bool bUsesUProject = CommandUtils.ParseParam(Command.Params,"RiderUProject");
					DebugProcessWithRider(ProcessID, Params.RawProjectPath, bUsesUProject);
				}
				else
				{
					DebugProcessWithVisualStudio(ProcessID);
				}
			}
		}

		public static void DebugProcessWithRider(int ProcessId, FileReference ProjectPath, bool bUsesUProject)
		{
			// Rider allows to attach to any process using commandline arguments. If you already have a rider instance opened with the provided project path, that
			// running instance will be used instead of starting a new one.

			string FinalSolutionOrProjectPath = bUsesUProject ? ProjectPath.ToString() : null;
			if (!bUsesUProject)
			{
				DirectoryReference CurrentDirectory = ProjectPath.Directory;
				do
				{
					string PathToEvaluate = CurrentDirectory + "\\UE5.sln";
					if (File.Exists(PathToEvaluate))
					{
						FinalSolutionOrProjectPath = PathToEvaluate;
						break;
					}

					CurrentDirectory = CurrentDirectory.ParentDirectory;
				} 
				while(CurrentDirectory != null && !CurrentDirectory.IsRootDirectory());
			}

			if (FinalSolutionOrProjectPath == null)
			{
				Log.Logger.LogInformation($"Failed to find a project solution file path. We cannot attach using Rider.");
				return;
			}

			string RiderPath = Environment.GetEnvironmentVariable("RIDERINSTALLDIR", EnvironmentVariableTarget.Machine);

			if (RiderPath == null)
			{
				Log.Logger.LogError($"Failed to find Rider's binary path. Is Rider executable location added to the RIDERINSTALLDIR system environment variable?.");
				return;
			}

			var RiderProcess = new Process();
			
			RiderProcess.StartInfo.FileName = RiderPath + "/Rider64.exe";
			RiderProcess.StartInfo.UseShellExecute = false;
			RiderProcess.StartInfo.Arguments = $"attach-to-process Native {ProcessId} {FinalSolutionOrProjectPath}";
			if (!RiderProcess.Start())
			{
				Log.Logger.LogError($"Failed to start or connect to Rider. We cannot attach to the selected process.");
			}
		}
		
		public static void DebugProcessWithVisualStudio(int ProcessID)
		{
			if (OperatingSystem.IsWindows())
			{
				EnvDTE._DTE visualStudioInstance = GetVisualStudioInstance();

				if (visualStudioInstance != null)
				{
					AttachVisualStudioToPID(visualStudioInstance, ProcessID);
				}
				else
				{
					Log.Logger.LogInformation($"Failed to find a Visual Studio Instance.");
				}
			}
		}

		[SupportedOSPlatform("windows")]
		private static EnvDTE._DTE GetVisualStudioInstance()
		{
			EnvDTE._DTE visualStudioInstance = null;

			uint numFetched = 0;
			IRunningObjectTable runningObjectTable = null;
			IEnumMoniker monikerEnumerator;
			IMoniker[] monikers = new IMoniker[1];

			GetRunningObjectTable(0, out runningObjectTable);
			runningObjectTable.EnumRunning(out monikerEnumerator);
			monikerEnumerator.Reset();

			while (monikerEnumerator.Next(1, monikers, out numFetched) == 0)
			{
				IBindCtx ctx;
				CreateBindCtx(0, out ctx);

				string runningObjectName;
				monikers[0].GetDisplayName(ctx, null, out runningObjectName);

				object runningObjectVal;
				runningObjectTable.GetObject(monikers[0], out runningObjectVal);

				if (!(runningObjectVal is EnvDTE._DTE) || !runningObjectName.StartsWith("!VisualStudio"))
				{
					continue;
				}

				return (EnvDTE._DTE)runningObjectVal;
			}

			return visualStudioInstance;
		}

		[SupportedOSPlatform("windows")]
		private static void AttachVisualStudioToPID(EnvDTE._DTE visualStudioInstance, int processID)
		{
			int retryCount = 0;
			while (true)
			{
				try
				{
					var processToAttachTo = visualStudioInstance.Debugger.LocalProcesses.Cast<EnvDTE.Process>().FirstOrDefault(process => process.ProcessID == processID);

					if (processToAttachTo == null)
					{
						Log.Logger.LogInformation("Failed to find running Process matching provided Process Name {0}", processID);
						continue;
					}
					else
					{
						processToAttachTo.Attach();
					}

					break;
				}
				catch (COMException e)
				{
					if ((uint)e.ErrorCode == 0x8001010a || (uint)e.ErrorCode == 0x80010001)
					{
						if (++retryCount < 15)
						{
							Log.Logger.LogInformation("Attach Debugger - Got RPC Retry Later exception. Will try again ");
							System.Threading.Thread.Sleep(20);
							continue;
						}
					}
					Log.Logger.LogInformation("Failed to attach debugger. COMException was thrown: " + e.ToString());
					break;
				}
				catch (Exception e)
				{
					Log.Logger.LogInformation("Failed to attach debugger. Exception was thrown: " + e.ToString());
					break;
				}
			}
		}

		[SupportedOSPlatform("windows")]
		private static bool IsDebuggerAttached(EnvDTE._DTE VisualStudio, string processID)
		{
			bool DebuggerAttached = false;

			if (VisualStudio.Debugger.DebuggedProcesses.Count != 0)
			{
				foreach (EnvDTE.Process debuggedProcess in VisualStudio.Debugger.DebuggedProcesses)
				{
					if (debuggedProcess.Name.Contains(processID))
					{
						DebuggerAttached = true;
						break;
					}
				}
			}
			return DebuggerAttached;
		}

		[SupportedOSPlatform("windows")]
		private static bool IsDebuggerAttachedToPID(EnvDTE._DTE VisualStudio, int processID)
		{
			bool DebuggerAttached = false;

			if (VisualStudio.Debugger.DebuggedProcesses.Count != 0)
			{
				foreach (EnvDTE.Process debuggedProcess in VisualStudio.Debugger.DebuggedProcesses)
				{
					if (debuggedProcess.ProcessID == processID)
					{
						DebuggerAttached = true;
						break;
					}
				}
			}
			return DebuggerAttached;
		}
	};

	[Help(@"Launches multiple server processes for a project using the MultiServerReplication plugin.

Example running 2 hosts locally with a single proxy server & client:
	-cook -notimeouts -numservers=2 -client=proxy -proxyclientcount=1 -proxycycleprimary

Example running 4 clients locally connecting to single proxy server w/ a non-local cluster of 3:
	-cook -notimeouts -client=proxy -proxyclientcount=4 -proxycycleprimary -nonlocalservers=172.27.63.109:9001,172.27.63.109:9002,172.27.63.109:9003
")]
	[Help("Project=<project>", "Project to open. Will search current path and paths in ueprojectdirs. Defaults to current project (in uShell).")]
	[Help("Map=<MapName>", "Map to load on startup.")]
	[Help("CustomConfig=<Section>", "Read a different section of the Project's GameConfig for default values")]
    [Help("NumServers=##", "Set the fleet size of servers")]
	[Help("NonLocalServers=Address1:Port1,Address2:Port2,etc.", "Specify servers that are not hosted locally but belong to the same fleet")]
	[Help("NoTimeouts", "Disable timeouts (recommended for debugging)")]
	[Help("NoConsole", "Disable launching a console (not recommended, but may improve performance)")]
	[Help("NoNewConsole", "Disable launching the new style console")]
	[Help("AttachToServers", "Force Visual Studio to attach to the servers when launched (requires VS be launched or it will hang)")]
	[Help("AttachToClients", "Force Visual Studio to attach to the clients when launched (requires VS be launched or it will hang)")]
	[Help("LogDebug", "Enable certain helpful Verbose logs for debugging")]
	[Help("LogDebugV", "Enable certain helpful VeryVerbose logs for debugging")]
	[Help("Client=<Type>", "Specify the client type to connect with (either PROXY or DIRECT)")]
	[Help("ProxyServerCount=##", "Specify how many proxy servers to launch in client=proxy mode")]
	[Help("ProxyClientCount=##", "Specify how many clients to launch PER SERVER in client=proxy mode")]
	[Help("ProxyBotCount=##", "Specify how many bots to launch PER SERVER in client=proxy mode")]
	[Help("ProxyClientPrimary=##", "Specify which game server to prefer as the initial proxy connection")]
	[Help("ProxyCyclePrimary", "Specify that each subsequent proxy client should choose a different server")]
	public class LaunchMultiServer : BuildCommand, IProjectParamsHelpers
	{
		// We will use a convention where ServerId 1 will start at BaseGameListenPort + 1;
		int BaseGameListenPort = 9000;
		int ProxyServerBasePort = 11000;

		private enum ProcessLaunchType
		{
			Server,
			DirectClient,
			ProxyServer,
			ProxyClient,
			ProxyBot
		}

		public override ExitCode Execute()
		{
			Logger.LogInformation("********** RUN MULTISERVER COMMAND STARTED **********");
			var StartTime = DateTime.UtcNow;
			var ProjectName = ProjectUtils.GetShortProjectName(ProjectPath);

			// Parse server configuration from ini files
			string CustomConfig = ParseParamValue("CustomConfig", string.Empty);

			ConfigHierarchy ProjectGameConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, DirectoryReference.FromFile(ProjectPath), UnrealTargetPlatform.Win64, CustomConfig);

			const String ServerDefConfigSection = "/Script/MultiServerConfiguration.MultiServerSettings";
			const String ProxyConfigSection = "/Script/MultiServerConfiguration.Proxy";

			if (!ProjectGameConfig.TryGetValue(ProxyConfigSection, "ListenPort", out ProxyServerBasePort))
			{
				ProxyServerBasePort = BaseGameListenPort + 2000;
				Logger.LogWarning($"Could not find {ProxyConfigSection}.ListenPort in Game Config File {ProjectGameConfig} Defaulting to {ProxyServerBasePort}");
			}

			int TotalNumServers = ParseParamInt("NumServers", -1);
			if (TotalNumServers < 0 && !ProjectGameConfig.TryGetValue(ServerDefConfigSection, "TotalNumServers", out TotalNumServers))
			{
				TotalNumServers = 2;
				Logger.LogWarning($"Could not find {ServerDefConfigSection}.TotalNumServers in Game Config File {ProjectGameConfig} Defaulting to {TotalNumServers}");
			}

			// CommonArgs are used for all instances spawned
			string CommonArgs = (CustomConfig.Length > 0) ? $" -CustomConfig={CustomConfig}" : "";

			// These are servers not on our local host
			string[] NonLocalServerAddresses = ParseParamValues("NonLocalServers").SelectMany(x => x.Split( new char[]{';', ','}, StringSplitOptions.TrimEntries)).ToArray();
			if (NonLocalServerAddresses.Length > TotalNumServers)
			{
				Logger.LogWarning($"Specified more NonLocalServers=({NonLocalServerAddresses.Length}) than NumServers={TotalNumServers}. Inferring that we want to run with no local servers and only non-local servers. Setting NumServers={NonLocalServerAddresses.Length}.");
				TotalNumServers = NonLocalServerAddresses.Length;
			}
			int NumLocalServers = TotalNumServers - NonLocalServerAddresses.Length;

			// Start-up the servers first
			Logger.LogInformation($"Launching {NumLocalServers} Local Servers for {TotalNumServers} Total Servers");
			string[] LocalGameServerAddresses = StartProcessesForDedicatedServers(NumLocalServers, NonLocalServerAddresses, CommonArgs);

			// Generate all of the GameServerAddresses by merging the local & non-local servers
			string[] AllGameServerAddresses = new string[TotalNumServers];
			LocalGameServerAddresses.CopyTo(AllGameServerAddresses, 0);
			NonLocalServerAddresses.CopyTo(AllGameServerAddresses, LocalGameServerAddresses.Length);

			// Now start-up the clients
			string[] ClientValues = ParseParamValue("client", string.Empty).Split(',');
			foreach (string ClientValue in ClientValues)
			{
				if (ClientValue == "direct")
				{
					Logger.LogInformation("Starting direct client instances connecting to MultiServer instances");
					StartProcessesForClients(ProcessLaunchType.DirectClient, LocalGameServerAddresses, CommonArgs);
				}
				else if (ClientValue == "proxy")
				{
					int ProxyServerCount = ParseParamInt("ProxyServerCount", 1);
					int NumClientsPerServer = ParseParamInt("ProxyClientCount", 1);
					int NumBotsPerServer = ParseParamInt("ProxyBotCount", 0);

					Logger.LogInformation($"Starting {ProxyServerCount} Proxy Servers each with {NumClientsPerServer} Clients and {NumBotsPerServer} Bots");

					string[] LocalProxyAddresses = GenerateLocalServerAddressRange(ProxyServerCount, ProxyServerBasePort);
					StartProcessesForProxyServer(LocalProxyAddresses, AllGameServerAddresses, CommonArgs);

					StartProcessesForClients(ProcessLaunchType.ProxyClient, LocalProxyAddresses, CommonArgs, NumClientsPerServer);
					StartProcessesForClients(ProcessLaunchType.ProxyBot, LocalProxyAddresses, $"{CommonArgs} -nullrhi -bot -nosound -unattended -nosplash", NumBotsPerServer);
				}
			}

			Logger.LogInformation("Run command time: {0:0.00} s", (DateTime.UtcNow - StartTime).TotalMilliseconds / 1000);
			Logger.LogInformation("********** RUN MULTISERVER COMMAND COMPLETED **********");

			return ExitCode.Success;
		}

		/**
		 * Given the number of local servers and the base port, generate the array of address:port for that range of ports
		 * The address range will be ["127.0.0.1:BasePort+1" ... "127.0.0.1::BasePort+NumLocalServers"]
		 */
		string[] GenerateLocalServerAddressRange(int NumLocalServers, int BasePort)
		{
			string[] LocalServers = new string[NumLocalServers];
			for (int i = 0; i < NumLocalServers; ++i)
			{
				// It's important to note that Unreal does not handle "localhost" properly, it needs to be the loopback address
				LocalServers[i] = $"127.0.0.1:{BasePort + i + 1}";
			}

			return LocalServers;
		}

		/**
		 * Starts all of the server processes that should execute on the local host.
		 * @param NumLocalServers: The number of local servers to spin-up as part of the total server cluster (the total cluster consistent of these local servers + NonLocalServers).
		 * @param NonLocalServers: Specify servers that are not running on the local machine but contribute to the Metaverse
		 * @param AdditionalServerParameters: These are extra parameters that the server processes should put on the command-line (shared between all servers)
		 * @return The Addresses of all of the Game Servers spun-up.
		 */
		private string[] StartProcessesForDedicatedServers(int NumLocalServers, string[] NonLocalServers, string AdditionalServerArguments)
		{
			if (NumLocalServers < 1)
			{
				return new string[] { };
			}

			int NumTotalServers = NumLocalServers + NonLocalServers.Length;
			string[] LocalGameServerAddresses = new string[NumTotalServers];

			// This is optional to the multi-server process, these are in addition to the MultiServerNumPeers argument
			string ServerCommonArgs = $" -server {AdditionalServerArguments} -NODEBUGOUTPUT -SuppressConsoleOutputVerboseLogging";
			ServerCommonArgs += ParseParam("notimeouts") ? " -notimeouts" : "";
			ServerCommonArgs += IsAttachingDebugger(ProcessLaunchType.Server) ? " -WaitForDebuggerNoBreak" : "";
			ServerCommonArgs += $" -MultiServerNumServers={NumTotalServers}";
			ServerCommonArgs += (NonLocalServers.Length > 0) ? $" -MultiServerPeers={string.Join(',', NonLocalServers)}" : "";

			for (int ServerId = 1; ServerId <= NumLocalServers; ++ServerId)
			{
				int ServerGamePort = BaseGameListenPort + ServerId;
				LocalGameServerAddresses[ServerId - 1] = $"127.0.0.1:{ServerGamePort}";

				Logger.LogInformation("Starting Dedicated MultiServer for Game Port {0}", ServerGamePort);

				string ServerArgs = ServerCommonArgs;
				ServerArgs += String.Format(" -MultiServerLocalHost -port={0} -log=MultiServer-{1}.log", ServerGamePort, ServerId);

				string AppTitle = $"Server ID {ServerId}";
				ExecuteApp(ProcessLaunchType.Server, AppTitle, ServerArgs);
			}

			return LocalGameServerAddresses;
		}

		private void StartProcessesForClients(ProcessLaunchType ClientType, string[] GameServerAddresses, string AdditionalClientArguments, int ClientsPerServer = 1)
		{
			for (int Idx= 0; Idx < GameServerAddresses.Length; ++Idx)
			{
				string GameServerAddress = GameServerAddresses[Idx];

				string ClientArgs = $" -game {AdditionalClientArguments}";
				ClientArgs += $" {GameServerAddress}";
				ClientArgs += $" -log={ClientType}-{Idx+1}.log";
				ClientArgs += $" -windowed -SaveWinPos={Idx+1}";

				// Potentially launch multiple clients per server address
				for (int InstanceNum = 0; InstanceNum < ClientsPerServer; ++InstanceNum)
				{
					string InstanceStr = (ClientsPerServer > 1) ? $" [{InstanceNum + 1}]" : string.Empty;
					string AppTitle = $"{ClientType} {Idx + 1}{InstanceStr}";
					ExecuteApp(ClientType, AppTitle, ClientArgs);
				}
			}
		}

		private void StartProcessesForProxyServer(string[] LocalProxyServerAddresses, string[] AllGameServerAddresses, string AdditionalProxyArguments)
		{
			string CommonProxyServerArgs = AdditionalProxyArguments;
			CommonProxyServerArgs += " -NetDriverOverrides=/Script/MultiServerReplication.ProxyNetDriver";
			CommonProxyServerArgs += ParseParam("notimeouts") ? " -notimeouts" : "";
			CommonProxyServerArgs += IsAttachingDebugger(ProcessLaunchType.ProxyServer) ? " -WaitForDebuggerNoBreak" : "";

			if (AllGameServerAddresses.Length > 0)
			{
				CommonProxyServerArgs += $" -ProxyGameServers={string.Join(',', AllGameServerAddresses)}";
			}

			if (ParseParam("proxyclientprimary"))
			{
				CommonProxyServerArgs += $" -ProxyClientPrimaryGameServer={ParseParamInt("proxyclientprimary", 0)}";
			}

			if (ParseParam("proxycycleprimary"))
			{
				CommonProxyServerArgs += " -ProxyCyclePrimaryGameServer";
			}

			for (int ProxyIdx = 1; ProxyIdx <= LocalProxyServerAddresses.Length; ++ProxyIdx)
			{
				// Split off the port
				string LocalProxyServerAddress = LocalProxyServerAddresses[ProxyIdx - 1];
				string[] AddressParts = LocalProxyServerAddress.Split(':');

				// Parse the port to use for the -port argument
				int ProxyServerPort;
				if (!int.TryParse(AddressParts.LastOrDefault(), out ProxyServerPort))
				{
					Logger.LogError($"Error Starting LocalProxyServer with Address {LocalProxyServerAddress} had invalid Port Specifier: {AddressParts.LastOrDefault()}");
					continue;
				}

				string ProxyServerArgs = $"{CommonProxyServerArgs} -port={ProxyServerPort}";

				string AppTitle = $"ProxyServer {ProxyIdx}";
				ExecuteApp(ProcessLaunchType.ProxyServer, AppTitle, ProxyServerArgs);
			}
		}


		private void ExecuteApp(ProcessLaunchType LaunchType, string AppTitle, string AdditionalArguments)
		{
			const int PauseBetweenProcessMS = 100;

			var Params = new ProjectParams
			(
				Command: this,
				RawProjectPath: ProjectPath,
				DedicatedServer: LaunchType == ProcessLaunchType.Server || LaunchType == ProcessLaunchType.ProxyServer,
				Client: LaunchType == ProcessLaunchType.DirectClient || LaunchType == ProcessLaunchType.ProxyClient || LaunchType == ProcessLaunchType.ProxyBot
			);

			var DeployContexts = Project.CreateDeploymentContext(Params, Params.DedicatedServer);
			if (DeployContexts.Count == 0)
			{
				throw new AutomationException("No DeployContexts for launching a process.");
			}

			var DeployContext = DeployContexts[0];

			var App = CombinePaths(CmdEnv.LocalRoot, "Engine/Binaries/Win64/UnrealEditor.exe");
			if (Params.Cook)
			{
				List<FileReference> Exes = DeployContext.StageTargetPlatform.GetExecutableNames(DeployContext);
				App = Exes[0].FullName;
			}

			string Args = Params.Client ? Params.ClientCommandline : $"{Params.MapToRun} {Params.ServerCommandline}";
			Args += " -messaging";
			Args += (Params.Cook ? "" : " " + DeployContext.ProjectArgForCommandLines);

			// Use this option when logging with VeryVerbose to avoid unusable debugging windows (too much spew)
			// The logging will still go to the output files (and you can use a text editor like Notepad++ to auto-reload them)
			Args += ParseParam("noconsole") ? " -nodebugoutput -noconsole" : "";
			Args += ParseParam("nonewconsole") ? "" : " -newconsole -log ";

			// Add any logging in the commands
			var Cats = new[] { "LogDstm", "LogDstmObject", "LogDstmDemo", "LogRemoteExec", "LogRemoteObject", "LogDstmPushMigration" };
			Args += ParseParam("logdebug")	? $" -LogCmds=\"{string.Join("=Verbose,",	Cats)}\"" : "";
			Args += ParseParam("logdebugv") ? $" -LogCmds=\"{string.Join("=VeryVerbose,",Cats)}\"" : "";

			Args += String.Format(" -ConsoleTitle=\"{0} {1}\" -SessionName=\"{0} {1}\"", Params.ShortProjectName, AppTitle);
			Args += AdditionalArguments;
			Args = Args.Trim();

			PushDir(Path.GetDirectoryName(App));
			try
			{
				var NewProcess = Run(App, Args, null, ERunOptions.Default | ERunOptions.NoWaitForExit | ERunOptions.NoStdOutRedirect);
				if (NewProcess != null)
				{
					// Remove started process so it won't be killed on UAT exit.
					// Essentially forces the -NoKill command-line option behavior for these.
					ProcessManager.RemoveProcess(NewProcess);
				}

				// Pause between starting processes to enforce startup determinism.
				System.Threading.Thread.Sleep(PauseBetweenProcessMS);

				if (IsAttachingDebugger(LaunchType))
				{
					ProcessDebugger.DebugProcess(NewProcess.ProcessObject.Id, this, Params);
				}
			}
			catch
			{
				throw;
			}
			finally
			{
				PopDir();
			}
		}

		private bool IsAttachingDebugger(ProcessLaunchType LaunchType)
		{
			return (ParseParam("attachtoservers") && (LaunchType == ProcessLaunchType.Server || LaunchType == ProcessLaunchType.ProxyServer)) ||
				(ParseParam("attachtoclients") && (LaunchType == ProcessLaunchType.DirectClient || LaunchType == ProcessLaunchType.ProxyClient));
		}

		private FileReference ProjectFullPath;
		public virtual FileReference ProjectPath
		{
			get
			{
				if (ProjectFullPath == null)
				{
					ProjectFullPath = ParseProjectParam();

					if (ProjectFullPath == null)
					{
						throw new AutomationException("No project file specified. Use -project=<project>.");
					}
				}

				return ProjectFullPath;
			}
		}
	}
}
