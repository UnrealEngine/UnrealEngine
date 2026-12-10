// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading.Tasks;

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Lore;
using UnrealGameSyncCmd.Utils;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	internal class LoreCheckCommandOptions
	{
		[CommandLine("-Repair")]
		public bool Repair { get; set; }
	}

	/// <summary>
	/// For workspaces in Lore mode: compares every file with the workspace's Lore revision, and finds the files Perforce changed outside
	/// UGS (P4V's Get Latest on a folder, Get Revision, reverting a file), which Perforce mode would put back at the workspace's changelist
	/// on its next sync. Files open in Perforce and other writable files are the user's and are left alone (see LoreModeCommands, which the
	/// GUI calls too).
	///   ugs lore-check            report
	///   ugs lore-check -Repair    also put the files Perforce changed back at the workspace's revision
	/// </summary>
	internal class LoreCheckCommand : Command
	{
		public override bool HandlesCancellation => true;

		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;
			LoreCheckCommandOptions options = new LoreCheckCommandOptions();
			context.Arguments!.ApplyTo(options);
			context.Arguments.CheckAllArgumentsUsed();

			UserWorkspaceSettings settings = context.UserWorkspaceSettings!;
			LoreCheckResult result;
			try
			{
				// Repairs change files, which a sync mustn't do at the same time
				using WorkspaceLock? workspaceLock = options.Repair ? await WorkspaceLockUtils.AcquireAsync(context.ProjectInfo!.LocalRootPath) : null;
				result = await LoreModeCommands.CheckAsync(context.CreateLoreCommandContext(), options.Repair);
			}
			catch (LoreCommandException ex)
			{
				throw new UserErrorException("{Message}", ex.Message);
			}

			if (!result.OpenedKnown)
			{
				logger.LogWarning("Couldn't ask Perforce which files are open; read-only files were taken as Perforce's.");
			}
			foreach (string path in result.OpenOnClientStream)
			{
				logger.LogWarning("  open on {ClientStream} while the workspace has {Stream}'s files: {Path}", settings.Lore!.ClientStream, settings.Lore.Stream, path);
			}
			if (result.OpenOnClientStream.Count > 0)
			{
				throw new UserErrorException("{Count} files are checked out on {ClientStream} while the workspace has {Stream}'s files; submitting them would put {Stream}'s content into {ClientStream}. Revert them ('p4 revert -k' keeps your local changes).", result.OpenOnClientStream.Count, settings.Lore!.ClientStream!, settings.Lore.Stream!, settings.Lore.Stream!, settings.Lore.ClientStream!);
			}
			logger.LogInformation("{Edited} files have your changes (open or writable) and {Missing} are missing; both are left alone. {NotEdited} files were changed and {Extra} added by Perforce outside UGS, and {Writable} unchanged files are writable where Perforce keeps them read-only{Action}. Took {Time:n1}s.", result.Edited.Count, result.Missing.Count, result.NotEdited.Count, result.Extra.Count, result.Writable.Count, result.Repaired ? "; all of them are back as Perforce would have them" : "", result.Duration.TotalSeconds);
			if (!result.IsConsistent && !result.Repaired)
			{
				throw new UserErrorException("Files differ from the workspace's revision; 'ugs lore-check -Repair' puts them back.");
			}
		}
	}
}
