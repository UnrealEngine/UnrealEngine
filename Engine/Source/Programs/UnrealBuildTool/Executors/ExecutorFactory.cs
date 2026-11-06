// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool.Executors;

internal interface IExecutorFactory
{
	ActionExecutor GetExecutor(BuildConfiguration buildConfiguration, int actionCount, IEnumerable<TargetDescriptor> targetDescriptors, ILogger Logger);
	UBAExecutor GetUBAExecutor(BuildConfiguration buildConfiguration, IEnumerable<TargetDescriptor> targetDescriptors, ILogger Logger);
	ActionExecutor? PrecreateExecutor(BuildConfiguration buildConfiguration, IEnumerable<TargetDescriptor> targetDescriptors, ILogger Logger);
}

internal class ExecutorFactory : IExecutorFactory
{
	public static ExecutorFactory Instance { get; } = new ExecutorFactory();

	/// <summary>
	/// Selects an ActionExecutor
	/// </summary>
	public ActionExecutor GetExecutor(BuildConfiguration buildConfiguration, int actionCount, IEnumerable<TargetDescriptor> targetDescriptors, ILogger logger)
	{
		UnrealBuildAcceleratorConfig config = UBAExecutor.GetAppliedConfig(targetDescriptors);
		int minActionsForRemote = UBAExecutor.GetDefaultNumParallelProcesses(config, buildConfiguration.MaxParallelActions, buildConfiguration.bAllCores, logger);
		foreach (string name in buildConfiguration.RemoteExecutorPriority)
		{
			ActionExecutor? executor = GetRemoteExecutorByName(name, buildConfiguration, actionCount, minActionsForRemote, targetDescriptors, logger);
			if (executor != null)
			{
				return executor;
			}
		}

		return GetUBAExecutor(buildConfiguration, targetDescriptors, logger);
	}

	public UBAExecutor GetUBAExecutor(BuildConfiguration buildConfiguration, IEnumerable<TargetDescriptor> targetDescriptors, ILogger logger)
	{
		if (!UBAExecutor.IsAvailable())
		{
			throw new BuildLogEventException("UBA is not available - please ensure the UBA binaries exist for your host platform");
		}

		UnrealBuildAcceleratorConfig Config = UBAExecutor.GetAppliedConfig(targetDescriptors);
		// A platform whose link reads the objects outside UBA cannot have them stored compressed (UEBuildPlatform.SupportsUbaObjectFileCompression).
		// Compression is per session, so a build of only such targets stores objects uncompressed; a build that mixes them with targets
		// that keep compression would leave one side unreadable (compressed objects outside UBA, or another target's existing compressed
		// objects with reads off), so it stops with what to do instead
		if (Config.bStoreObjFilesCompressed)
		{
			List<UnrealTargetPlatform> uncompressedPlatforms = [];
			List<UnrealTargetPlatform> compressedPlatforms = [];
			foreach (TargetDescriptor targetDescriptor in targetDescriptors)
			{
				bool bSupports = !UEBuildPlatform.TryGetBuildPlatform(targetDescriptor.Platform, out UEBuildPlatform? buildPlatform) || buildPlatform.SupportsUbaObjectFileCompression();
				(bSupports ? compressedPlatforms : uncompressedPlatforms).Add(targetDescriptor.Platform);
			}
			if (uncompressedPlatforms.Count > 0 && compressedPlatforms.Count > 0)
			{
				throw new BuildLogEventException("UBA object file compression (bStoreObjFilesCompressed) is on, and this build mixes {Uncompressed}, whose link reads its objects outside UBA, with {Compressed}. Build them in separate invocations, or turn the compression off (-UBADisableStoreObjFilesCompressed).",
					String.Join(", ", uncompressedPlatforms.Distinct()), String.Join(", ", compressedPlatforms.Distinct()));
			}
			if (uncompressedPlatforms.Count > 0)
			{
				logger.LogInformation("UBA object file compression is off for this build: {Platform} links its objects outside UBA", uncompressedPlatforms[0]);
				Config.bStoreObjFilesCompressed = false;
			}
		}
		// We always use the UBA executor, but we disable detouring to mirror legacy behaviour if the config disables it.
		if (!buildConfiguration.bAllowUBAExecutor)
		{
			Config.bAllowDetour = false;
		}

		return new UBAExecutor(
			Config,
			buildConfiguration.MaxParallelActions,
			buildConfiguration.bAllCores,
			buildConfiguration.bCompactOutput,
			logger,
			targetDescriptors);
	}

	public ActionExecutor? PrecreateExecutor(BuildConfiguration buildConfiguration, IEnumerable<TargetDescriptor> targetDescriptors, ILogger logger)
	{
		foreach (string name in buildConfiguration.RemoteExecutorPriority)
		{
			switch (name)
			{
				case XGE.ExecutorName:
					if (buildConfiguration.bAllowXGE && XGE.IsAvailable(logger))
					{
						return null;
					}
					break;
				case SNDBS.ExecutorName:
					if (buildConfiguration.bAllowSNDBS && SNDBS.IsAvailable(logger))
					{
						return null;
					}
					break;
				case FASTBuild.ExecutorName:
					if (buildConfiguration.bAllowFASTBuild && FASTBuild.IsAvailable(logger))
					{
						return null;
					}
					break;
				case UBAExecutor.ExecutorName:
					if (buildConfiguration.bAllowUBAExecutor)
					{
						return GetUBAExecutor(buildConfiguration, targetDescriptors, logger);
					}
					break;
			}
		}

		return GetUBAExecutor(buildConfiguration, targetDescriptors, logger);
	}

	private ActionExecutor? GetRemoteExecutorByName(
		string name,
		BuildConfiguration buildConfiguration,
		int actionCount,
		int minActionsForRemote,
		IEnumerable<TargetDescriptor> targetDescriptors,
		ILogger logger)
	{
		switch (name)
		{
			case XGE.ExecutorName:
				{
					if (actionCount >= minActionsForRemote && buildConfiguration.bAllowXGE && XGE.IsAvailable(logger) && actionCount >= XGE.MinActions)
					{
						return new XGE(logger);
					}
					return null;
				}
			case SNDBS.ExecutorName:
				{
					if (actionCount >= minActionsForRemote && buildConfiguration.bAllowSNDBS && SNDBS.IsAvailable(logger))
					{
						return new SNDBS(targetDescriptors, logger);
					}
					return null;
				}
			case FASTBuild.ExecutorName:
				{
					if (actionCount >= minActionsForRemote && buildConfiguration.bAllowFASTBuild && FASTBuild.IsAvailable(logger))
					{
						return new FASTBuild(buildConfiguration, logger, targetDescriptors);
					}
					return null;
				}
			case UBAExecutor.ExecutorName:
				{
					// Intentionally not checking MinActionsForRemote
					if (buildConfiguration.bAllowUBAExecutor)
					{
						return GetUBAExecutor(buildConfiguration, targetDescriptors, logger);
					}
					return null;
				}
			default:
				{
					logger.LogWarning("Unknown remote executor {Name}", name);
					return null;
				}
		}
	}
}
