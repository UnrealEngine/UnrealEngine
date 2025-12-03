// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSyncCmd.Utils;

namespace UnrealGameSyncCmd.Commands
{
	internal class SettingsCommandOptions
	{
		[CommandLine("-Global=")]
		public string Global { get; set; } = String.Empty;

		[CommandLine("-User=")]
		public string User { get; set; } = String.Empty;
	}

	internal class SettingsCommand : ICommand
	{
		public static async Task ExecuteAsync(ILogger logger, CommandLineArguments args, UserSettings? globalSettings, GlobalSettingsFile? userSettings)
		{
			SettingsCommandOptions options = args.ApplyTo<SettingsCommandOptions>(logger);
			args.CheckAllArgumentsUsed();

			if (!String.IsNullOrWhiteSpace(options.Global))
			{
				if (globalSettings != null)
				{
					logger.LogInformation("Writing global settings to {Global}", options.Global);
					await WriteSettings(options.Global, globalSettings);
				}
				else if (userSettings != null)
				{
					logger.LogInformation("Writing global settings to {Global}", options.Global);
					await WriteSettings(options.Global, userSettings);
				}
			}

			if (!String.IsNullOrWhiteSpace(options.User))
			{
				logger.LogInformation("Writing user settings to {User}", options.User);
				UserWorkspaceSettings userWorkspaceSettings = UserSettingsUtils.ReadRequiredUserWorkspaceSettings();
				await WriteSettings(options.User, userWorkspaceSettings);
			}
		}

		private static async Task WriteSettings(string path, object? settings)
		{
			if (String.IsNullOrWhiteSpace(path) || settings == null)
			{
				return;
			}

			string trimmed = path.Trim('\"')
				.Replace(Path.AltDirectorySeparatorChar, Path.DirectorySeparatorChar);
			if (!Path.IsPathFullyQualified(trimmed))
			{
				return;
			}

			string? directory = Path.GetDirectoryName(trimmed);
			if (!String.IsNullOrWhiteSpace(directory))
			{
				Directory.CreateDirectory(directory);
			}

			JsonSerializerOptions serializerOptions = new JsonSerializerOptions()
			{
				WriteIndented = true
			};
			string json = JsonSerializer.Serialize(settings, serializerOptions);

			await File.WriteAllTextAsync(trimmed, json);
		}
	}
}
