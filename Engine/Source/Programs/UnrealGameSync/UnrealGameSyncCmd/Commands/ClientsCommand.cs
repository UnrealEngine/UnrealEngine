// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

using EpicGames.Perforce;

using UnrealGameSyncCmd.Options;

namespace UnrealGameSyncCmd.Commands
{
	internal class ClientsCommandOptions : ServerOptions
	{
	}

	internal class ClientsCommand : Command
	{
		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;
			IPerforceConnection perforceClient = context.PerforceClient!;
			ClientsCommandOptions options = context.Arguments!.ApplyTo<ClientsCommandOptions>(logger);
			context.Arguments.CheckAllArgumentsUsed();

			InfoRecord info = await perforceClient.GetInfoAsync(InfoOptions.ShortOutput);

			List<ClientsRecord> clients = await perforceClient.GetClientsAsync(EpicGames.Perforce.ClientsOptions.None, perforceClient.Settings.UserName);
			foreach (ClientsRecord client in clients)
			{
				if (String.Equals(info.ClientHost, client.Host, StringComparison.OrdinalIgnoreCase))
				{
					logger.LogInformation("{Client,-50} {Root}", client.Name, client.Root);
				}
			}
		}
	}
}
