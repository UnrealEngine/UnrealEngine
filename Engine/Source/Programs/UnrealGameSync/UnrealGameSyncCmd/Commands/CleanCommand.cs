// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading.Tasks;

using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Lore;
using UnrealGameSyncCmd.Utils;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	/// <summary>
	/// Prototype: for workspaces in Lore mode that keep Perforce in sync with Lore, rebuilds Perforce's have table from the files on disk
	/// (eg. after an interrupted sync), as the GUI's Clean Workspace does in Lore mode. No file changes (see LoreModeCommands.CleanAsync).
	///   ugs clean
	/// </summary>
	internal class CleanCommand : Command
	{
		public override bool HandlesCancellation => true;

		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;
			context.Arguments!.CheckAllArgumentsUsed();

			LorePerforceSyncResult result;
			try
			{
				// Writes Perforce's have table, which a sync mustn't do at the same time
				using WorkspaceLock? workspaceLock = await WorkspaceLockUtils.AcquireAsync(context.ProjectInfo!.LocalRootPath);
				result = await LoreModeCommands.CleanAsync(context.CreateLoreCommandContext());
			}
			catch (LoreCommandException ex)
			{
				throw new UserErrorException("{Message}", ex.Message);
			}

			logger.LogInformation("{Message}", result.Message);
			if (!result.Succeeded)
			{
				throw new UserErrorException("Perforce's have table couldn't be fully rebuilt; see the log.");
			}
		}
	}
}
