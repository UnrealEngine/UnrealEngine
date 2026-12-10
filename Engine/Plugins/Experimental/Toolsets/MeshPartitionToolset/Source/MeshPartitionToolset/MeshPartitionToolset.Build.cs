// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class MeshPartitionToolset : ModuleRules
{
	public MeshPartitionToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Projects",
				"ToolsetRegistry"
			}
			);

		// Agents read linked skill documents directly from disk, so preserve them as loose files.
		RuntimeDependencies.Add("$(EngineDir)/Plugins/Experimental/MeshPartition/Skills/...", StagedFileType.NonUFS);
	}
}
