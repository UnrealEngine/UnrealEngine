// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Globalization;
using System.Net;
using System.Net.Sockets;
using EpicGames.Core;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Transports;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.Logging;

namespace Horde.Commands.Compute
{
	/// <summary>
	/// Helper command for hosting a local compute worker in a separate process
	/// </summary>
	[Command("compute", "worker", "Runs the agent as a local compute host, accepting incoming connections on the loopback adapter with a given port")]
	class ComputeWorkerCommand : Command
	{
		[CommandLine("-Port=")]
		[Description("Port number to listen on for remote work.")]
		int Port { get; set; } = 2000;

		[CommandLine("-ContainerEngineExecutablePath=")]
		[Description("Path to the container engine executable (e.g. /usr/bin/docker). If unset, container execution is disabled for the worker.")]
		string? ContainerEngineExecutablePath { get; set; }

		[CommandLine("-WineExecutablePath=")]
		[Description("Path to the Wine executable. If unset, Wine-wrapped execution is disabled for the worker.")]
		string? WineExecutablePath { get; set; }

		public override async Task<int> ExecuteAsync(ILogger logger)
		{
			logger.LogInformation("** WORKER **");

			using Socket tcpSocket = new Socket(SocketType.Stream, ProtocolType.IP);
			await tcpSocket.ConnectAsync(IPAddress.Loopback, Port);

			await using TcpTransport transport = new TcpTransport(tcpSocket);
			await using (RemoteComputeSocket socket = new RemoteComputeSocket(transport, ComputeProtocol.Latest, logger))
			{
				logger.LogInformation("Running worker...");

				DirectoryReference baseDir = DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData)!, "Horde");
				DirectoryReference sandboxDir = DirectoryReference.Combine(baseDir, "Sandbox");
				DirectoryReference sharedDir = DirectoryReference.Combine(baseDir, "Saved");
				DirectoryReference.CreateDirectory(sandboxDir);
				DirectoryReference.CreateDirectory(sharedDir);

				FileReference terminationSignalFile = FileReference.Combine(baseDir, ".horde-termination-signal");

				// Keep in sync with HordeAgent.Leases.Handlers.ComputeHandler; any new reserved UE_HORDE_*
				// key added there must be mirrored here so the loopback harness stays faithful.
				Dictionary<string, string?> envVars = new()
				{
					[HordeEnvKeys.SharedDirPath] = sharedDir.FullName,
					[HordeEnvKeys.TerminationSignalFile] = terminationSignalFile.FullName,
					[HordeEnvKeys.CpuCount] = Convert.ToString(Environment.ProcessorCount, CultureInfo.InvariantCulture),
					[HordeEnvKeys.CpuMultiplier] = Convert.ToString(1.0, CultureInfo.InvariantCulture),
				};

				AgentMessageHandler worker = new AgentMessageHandler(sandboxDir, envVars, false, WineExecutablePath, ContainerEngineExecutablePath, logger);
				await worker.RunAsync(socket, CancellationToken.None);
				logger.LogInformation("Worker complete");
				await socket.CloseAsync(CancellationToken.None);
			}

			logger.LogInformation("Stopping");
			return 0;
		}
	}

	/// <summary>
	/// Single-token <c>computeworker</c> alias of <see cref="ComputeWorkerCommand"/>.
	/// Exists so that <c>AgentComputeClient.RunAgentAsync</c> can spawn the worker subprocess using the same positional
	/// token (<c>computeworker</c>) that HordeAgent registers, regardless of which assembly it targets.
	/// Hidden from help output so humans continue to use the two-token <c>compute worker</c> form.
	/// </summary>
	[Command("computeworker", "Alias of 'compute worker' for AgentComputeClient spawn compatibility.", Advertise = false)]
	class ComputeWorkerAliasCommand : ComputeWorkerCommand
	{
	}
}
