// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CaptureUtilsEditor : ModuleRules
{
	public CaptureUtilsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"AsyncFunctionResult", // UCaptureCancellableAsyncResult base class
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetTools",
			"CaptureUtils",
			"Slate",
			"SlateCore",
			"OutputLog",
			"UnrealEd",
		});
	}
}
