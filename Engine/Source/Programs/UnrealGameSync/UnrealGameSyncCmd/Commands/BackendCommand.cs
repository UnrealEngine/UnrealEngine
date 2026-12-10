// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading.Tasks;

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Lore;
using UnrealGameSyncCmd.Utils;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	internal class BackendCommandOptions
	{
		[CommandLine("-Binaries")]
		public bool Binaries { get; set; }

		[CommandLine("-Remote=")]
		public string? Remote { get; set; }

		[CommandLine("-Branch=")]
		public string? Branch { get; set; }

		[CommandLine("-Store=")]
		public string? Store { get; set; }

		[CommandLine("-ReplaceLocalEdits")]
		public bool ReplaceLocalEdits { get; set; }

		[CommandLine("-Preview")]
		public bool Preview { get; set; }
	}

	/// <summary>
	/// Shows or changes where the workspace's files come from (see LoreModeCommands, which the GUI calls too).
	///   ugs backend                  shows the current backend
	///   ugs backend perforce         syncs through Perforce (UGS's standard implementation). Coming from Lore mode, Perforce's have table is
	///                                first brought in line with the files Lore changed, so Perforce knows what's on disk.
	///   ugs backend lore             syncs from the Lore mirror with no Perforce commands; if the workspace has no Lore instance, or Perforce
	///                                has synced it since Lore last did, Lore first takes over the files already on disk (no re-download)
	///   ugs backend lore -Preview    says what switching to Lore mode does, and checks it can, without changing anything
	/// </summary>
	internal class BackendCommand : Command
	{
		public override bool HandlesCancellation => true;

		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;
			UserWorkspaceSettings settings = context.UserWorkspaceSettings!;

			context.Arguments!.TryGetPositionalArgument(out string? backendName);
			BackendCommandOptions options = new BackendCommandOptions();
			context.Arguments.ApplyTo(options);
			context.Arguments.CheckAllArgumentsUsed();

			if (backendName == null)
			{
				logger.LogInformation("Backend: {Backend}{Lore}", settings.Backend, (settings.Backend == WorkspaceBackend.Lore && settings.Lore != null) ? $" ({settings.Lore.Remote}, branch {settings.Lore.Branch})" : "");
				return;
			}

			bool toPerforce = backendName.Equals("perforce", StringComparison.OrdinalIgnoreCase) || backendName.Equals("p4", StringComparison.OrdinalIgnoreCase);
			if (!toPerforce && !backendName.Equals("lore", StringComparison.OrdinalIgnoreCase))
			{
				throw new UserErrorException("Unknown backend '{Name}' (expected 'lore' or 'perforce').", backendName);
			}
			if (toPerforce && options.Preview)
			{
				throw new UserErrorException("-Preview is only for 'ugs backend lore'.");
			}

			LoreCommandContext loreContext = context.CreateLoreCommandContext();
			LoreSwitchOptions switchOptions = new LoreSwitchOptions { Remote = options.Remote, Branch = options.Branch, Store = options.Store, ReplaceLocalEdits = options.ReplaceLocalEdits };
			try
			{
				if (options.Preview)
				{
					LoreSwitchPreview preview = await LoreModeCommands.PreviewSwitchToLoreAsync(loreContext, switchOptions, options.Binaries);
					if (preview.Plan.AlreadyLore && !preview.Plan.TakeOver)
					{
						logger.LogInformation("{Line}", preview.Lines[0]);
						return;
					}
					logger.LogInformation("Switching {Root} to Lore mode:", context.ProjectInfo!.LocalRootPath);
					foreach (string line in preview.Lines)
					{
						logger.LogInformation("  - {Line}", line);
					}
					return;
				}

				// Nothing else may change the workspace meanwhile (a sync from the GUI, another command)
				using WorkspaceLock? workspaceLock = await WorkspaceLockUtils.AcquireAsync(context.ProjectInfo!.LocalRootPath);
				if (toPerforce)
				{
					await LoreModeCommands.SwitchToPerforceAsync(loreContext);
				}
				else
				{
					await LoreModeCommands.SwitchToLoreAsync(loreContext, switchOptions, options.Binaries);
				}
			}
			catch (LoreCommandException ex)
			{
				throw new UserErrorException(ex.LoginRequired ? UgsExitCodes.LoreLoginRequired : UgsExitCodes.Error, "{Message}", ex.Message);
			}
		}
	}
}
