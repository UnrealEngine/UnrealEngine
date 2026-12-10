// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading.Tasks;

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealGameSync.Lore;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	internal class LoreLoginCommandOptions
	{
		[CommandLine("-Remote=")]
		public string? Remote { get; set; }

		[CommandLine("-CheckOnly")]
		public bool CheckOnly { get; set; }
	}

	/// <summary>
	/// Checks access to a Lore repository and, if there is no valid login, runs the browser sign-in (see LoreModeCommands, which the GUI
	/// calls too)
	/// </summary>
	internal class LoreLoginCommand : Command
	{
		public override bool HandlesCancellation => true;

		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;

			LoreLoginCommandOptions options = new LoreLoginCommandOptions();
			context.Arguments!.ApplyTo(options);
			context.Arguments.CheckAllArgumentsUsed();

			string remote = options.Remote ?? LoreWorkspace.GetRemote(context.UserWorkspaceSettings, context.ProjectInfo?.StreamName, context.ProjectConfig, context.UserSettings?.Global.LoreMirrors)
				?? throw new UserErrorException("No Lore mirror is configured for this workspace; pass -Remote=<mirror>, or set [Lore] Remote= in the project's UnrealGameSync.ini.");
			LoreAccessResult access;
			try
			{
				access = await LoreModeCommands.LoginAsync(remote, options.CheckOnly, logger, context.CancellationToken);
			}
			catch (LoreCommandException ex)
			{
				throw new UserErrorException("{Message}", ex.Message);
			}
			if (access.State != LoreAccessState.Ok)
			{
				throw new UserErrorException((access.State == LoreAccessState.NotAuthenticated || access.State == LoreAccessState.NotAuthorized) ? UnrealGameSync.UgsExitCodes.LoreLoginRequired : UnrealGameSync.UgsExitCodes.Error, "{Message}", access.Message);
			}
			logger.LogInformation("{Message} (repository id {Id})", access.Message, access.RepositoryId);
		}
	}
}
