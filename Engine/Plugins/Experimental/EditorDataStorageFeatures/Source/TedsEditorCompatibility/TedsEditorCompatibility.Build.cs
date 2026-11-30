// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsEditorCompatibility : ModuleRules
{
	public TedsEditorCompatibility(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Removing an actor row during UWorld::OnActorDestroyed can invoke observers inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] { });
			PrivateIncludePaths.AddRange(new string[] { });

			PrivateDependencyModuleNames.AddRange(
				new string[] 
				{
					"Core",
					"CoreUObject",
					"Engine",
					"UnrealEd",
					"TypedElementFramework",
					"TypedElementRuntime",
					"SlateCore",
					"Slate",
				});

			DynamicallyLoadedModuleNames.AddRange(new string[] { });
		}
	}
}