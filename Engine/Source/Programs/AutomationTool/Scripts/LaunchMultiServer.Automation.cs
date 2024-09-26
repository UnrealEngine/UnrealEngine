// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildBase;
using UnrealBuildTool;
using AutomationScripts;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Collections.Generic;

namespace AutomationTool
{

	// Mirrors FMultiServerDefinition from the MultiServerReplication plugin
	class MultiServerDefinition
	{
		public string LocalId = "0";
		public int ListenPort = 0;

		public override string ToString()
		{
			return "MultiServerDefinition: LocalId \"" + LocalId + "\", ListenPort " + ListenPort;
		}
	}

	// MultiServerDefinition plus additional information only used by this command
	class MultiServerInstanceInfo
	{
		public MultiServerDefinition Definition = null;
		public int GameListenPort = 0;

		public MultiServerInstanceInfo(MultiServerDefinition definition)
		{
			Definition = definition;
		}
	}

	[Help("Launches multiple server processes for a project using the MultiServerReplication plugin.")]
	[Help("project=<project>", "Project to open. Will search current path and paths in ueprojectdirs.")]
	[Help("map=<MapName>", "Map to load on startup.")]
	public class LaunchMultiServer : BuildCommand, IProjectParamsHelpers
	{
		private enum ProcessLaunchType
		{
			Server,
			DirectClient
		}

		public override ExitCode Execute()
		{
			Logger.LogInformation("********** RUN MULTISERVER COMMAND STARTED **********");
			var StartTime = DateTime.UtcNow;

			// Parse server configuration from ini files
			ConfigHierarchy ProjectGameConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, DirectoryReference.FromFile(ProjectPath), UnrealTargetPlatform.Win64);

			const String ServerDefConfigSection = "/Script/MultiServerConfiguration.MultiServerSettings";

			ProjectGameConfig.TryGetValuesGeneric(ServerDefConfigSection, "ServerDefinitions", out MultiServerDefinition[] ConfigServerDefs);

			if (ConfigServerDefs != null && ConfigServerDefs.Length > 0)
			{
				// Use a dictionary to store ServerDefs by unqiue ID
				Dictionary<string, MultiServerInstanceInfo> UniqueServerInfos = new Dictionary<string, MultiServerInstanceInfo>();

				var GameListenPort = 7777;

				// Check for duplicates and build peer list
				string PeerList = "";
				for (int i = 0; i < ConfigServerDefs.Length; i++)
				{
					if (UniqueServerInfos.TryAdd(ConfigServerDefs[i].LocalId, new MultiServerInstanceInfo(ConfigServerDefs[i])))
					{
						PeerList += String.Format("127.0.0.1:{0}{1}", ConfigServerDefs[i].ListenPort, i < (ConfigServerDefs.Length - 1) ? "," : "");
						UniqueServerInfos[ConfigServerDefs[i].LocalId].GameListenPort = GameListenPort++;
					}
					else
					{
						Logger.LogInformation("MultiServer server defintion with duplicate ID {0}, ignoring duplicate entry {1}", ConfigServerDefs[i].LocalId, ConfigServerDefs[i]);
					}
				}

				StartProcessesForServerInfos(UniqueServerInfos, ProcessLaunchType.Server, " -MultiServerPeers=" + PeerList);

				// If -directclients is specified, launch one client per server to connect directly.
				if (ParseParam("directclients"))
				{
					Logger.LogInformation("Starting direct client instances connecting to MultiServer instances");

					StartProcessesForServerInfos(UniqueServerInfos, ProcessLaunchType.DirectClient, "");
				}
			}
			else
			{
				Logger.LogInformation("No server configs found in {0}, not starting any servers.", ServerDefConfigSection);
			}

			Logger.LogInformation("Run command time: {0:0.00} s", (DateTime.UtcNow - StartTime).TotalMilliseconds / 1000);
			Logger.LogInformation("********** RUN MULTISERVER COMMAND COMPLETED **********");

			return ExitCode.Success;
		}

		private void StartProcessesForServerInfos(Dictionary<string, MultiServerInstanceInfo> ServerInfos, ProcessLaunchType LaunchType, string AdditionalParameters)
		{
			var Params = new ProjectParams
				(
					Command: this,
					RawProjectPath: ProjectPath,
					DedicatedServer: LaunchType == ProcessLaunchType.Server,
					Client: LaunchType == ProcessLaunchType.DirectClient
				);

			var DeployContexts = Project.CreateDeploymentContext(Params, LaunchType == ProcessLaunchType.Server);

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

			var CommonArgs = (Params.Cook ? "" : DeployContext.ProjectArgForCommandLines + " ");
			if (LaunchType == ProcessLaunchType.Server)
			{
				CommonArgs += Params.MapToRun + " -server -log -newconsole ";
			}

			PushDir(Path.GetDirectoryName(App));

			try
			{
				int ServerNum = 0;
				foreach (var ServerInfo in ServerInfos.Values)
				{
					Logger.LogInformation("Starting MultiServer instance of type {0} for LocalId {1}, beacon port {2}, and game port {3}", LaunchType, ServerInfo.Definition.LocalId, ServerInfo.Definition.ListenPort, ServerInfo.GameListenPort);

					var Args = CommonArgs;

					if (LaunchType == ProcessLaunchType.Server)
					{
						Args += String.Format("-MultiServerLocalId={0} -MultiServerListenPort={1} -port={2} ", ServerInfo.Definition.LocalId, ServerInfo.Definition.ListenPort, ServerInfo.GameListenPort);
						Args += Params.ServerCommandline + " ";
					}
					else if (LaunchType == ProcessLaunchType.DirectClient)
					{
						Args += String.Format("127.0.0.1:{0} ", ServerInfo.GameListenPort) + (Params.Cook ? "" : "-game ");
						Args += Params.ClientCommandline + " ";
						
						// Save a separate window position for each client
						Args += "-windowed -SaveWinPos=" + (ServerNum + 1) + " ";
					}

					if (ParseParam("notimeouts"))
					{
						Args += "-notimeouts ";
					}
					Args += AdditionalParameters;

					var NewProcess = Run(App, Args, null, ERunOptions.Default | ERunOptions.NoWaitForExit | ERunOptions.NoStdOutRedirect);

					if (NewProcess != null)
					{
						// Remove started process so it won't be killed on UAT exit.
						// Essentially forces the -NoKill command-line option behavior for these.
						ProcessManager.RemoveProcess(NewProcess);
					}

					ServerNum++;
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
