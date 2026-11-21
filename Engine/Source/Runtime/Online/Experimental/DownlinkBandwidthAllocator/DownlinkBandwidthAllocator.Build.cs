// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;
using UnrealBuildTool;

public class DownlinkBandwidthAllocator : ModuleRules
{
	/**
	 * Controls whether the allocator is loaded, created and tested in this target.
	 * The default is 1 for Game, Client and Editor targets, and 0 for others.
	 * A project overrides it from its .Target.cs with GlobalDefinitions.Add("UE_USE_BANDWIDTH_ALLOCATOR=0"), which needs a unique build environment.
	 * With 0, the allocator interface is never registered, so services that read gameplay state from it (such as PSDB downloads) see the client as idle.
	 */
	public const string UseAllocatorDefineName = "UE_USE_BANDWIDTH_ALLOCATOR";

	/** Returns the value of UE_USE_BANDWIDTH_ALLOCATOR for the target, so other modules can make the same decision. */
	public static bool IsAllocatorEnabled(ReadOnlyTargetRules Target)
	{
		string ProjectDefinition = FindProjectDefinition(Target);
		if (ProjectDefinition != null)
		{
			return ProjectDefinition != UseAllocatorDefineName + "=0";
		}

		return Target.Type == TargetType.Game || Target.Type == TargetType.Client || Target.Type == TargetType.Editor;
	}

	private static string FindProjectDefinition(ReadOnlyTargetRules Target)
	{
		return Target.GlobalDefinitions.FirstOrDefault(Definition => Definition == UseAllocatorDefineName || Definition.StartsWith(UseAllocatorDefineName + "="));
	}

	public DownlinkBandwidthAllocator(ReadOnlyTargetRules Target) : base(Target)
	{
		if (FindProjectDefinition(Target) == null)
		{
			PublicDefinitions.Add($"{UseAllocatorDefineName}={(IsAllocatorEnabled(Target) ? 1 : 0)}");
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
