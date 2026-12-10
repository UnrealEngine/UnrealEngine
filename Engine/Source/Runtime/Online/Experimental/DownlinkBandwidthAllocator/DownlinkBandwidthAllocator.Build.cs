// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using UnrealBuildTool;

public class DownlinkBandwidthAllocator : ModuleRules
{
	/**
	 * Controls whether the downlink bandwidth tools are built, loaded, created and tested in this target.
	 * The tools are BandwidthDebugDelegates, DownlinkBandwidthMeasurementTool, ClientBandwidthDebugVisualizer and DownlinkBandwidthAllocator.
	 * The default is 1 for Game, Client and Editor targets, and 0 for others.
	 * A project overrides it from its .Target.cs with GlobalDefinitions.Add("UE_USE_DOWNLINK_BANDWIDTH_TOOLS=0"), which needs a unique build environment.
	 * With 0, the allocator interface is never registered, so services that read gameplay state from it (such as PSDB downloads) see the client as idle.
	 */
	public const string UseToolsDefineName = "UE_USE_DOWNLINK_BANDWIDTH_TOOLS";

	/** Returns the value of UE_USE_DOWNLINK_BANDWIDTH_TOOLS for the target, so other modules can make the same decision. */
	public static bool IsDownlinkBandwidthToolingEnabled(ReadOnlyTargetRules Target)
	{
		string ProjectDefinition = FindProjectDefinition(Target);
		if (ProjectDefinition != null)
		{
			return ProjectDefinition != UseToolsDefineName + "=0";
		}

		return Target.Type == TargetType.Game || Target.Type == TargetType.Client || Target.Type == TargetType.Editor;
	}

	private static string FindProjectDefinition(ReadOnlyTargetRules Target)
	{
		return Target.GlobalDefinitions.FirstOrDefault(Definition => Definition == UseToolsDefineName || Definition.StartsWith(UseToolsDefineName + "="));
	}

	public DownlinkBandwidthAllocator(ReadOnlyTargetRules Target) : base(Target)
	{
		if (FindProjectDefinition(Target) == null)
		{
			PublicDefinitions.Add($"{UseToolsDefineName}={(IsDownlinkBandwidthToolingEnabled(Target) ? 1 : 0)}");
		}

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"BandwidthDebugDelegates",
			"Core",
			"CoreUObject",
			"Engine",
		});

		// BandwidthMeasurementToolFeature.h is required without linking its implementation
		PrivateIncludePathModuleNames.AddRange(new string[] {
			"DownlinkBandwidthMeasurementTool",
		});
	}
}
