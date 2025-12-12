// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildTool.Actions;
using UnrealBuildTool.Actions.ResultStore;
using UnrealBuildTool.Storage.Impl;

namespace UnrealBuildTool.Modes;

[ToolMode("ReportBuildResults", ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms)]
internal class ReportBuildResultsMode : ToolMode
{
	public override async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
	{
		BuildConfiguration buildConfiguration = new();
		XmlConfig.ApplyTo(buildConfiguration);
		arguments.ApplyTo(buildConfiguration);

		List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

		await using ContentAddressableActionResultStore resultStore = new(new FileSystemStorageProvider(), logger);

		JsonSerializerOptions options = new JsonSerializerOptions()
		{
			WriteIndented = true
		};

		foreach (TargetDescriptor targetDescriptor in targetDescriptors)
		{
			ActionResultManifest? manifest = await resultStore.LoadManifestAsync(targetDescriptor.Original, CancellationToken.None);
			if (manifest is null)
			{
				logger.LogInformation("Manifest for target '{Target}' is not available", targetDescriptor);
				continue;
			}

			await using Stream stream = Console.OpenStandardOutput();
			await JsonSerializer.SerializeAsync(stream, manifest, options);
			Console.WriteLine();
		}

		return 0;
	}
}
