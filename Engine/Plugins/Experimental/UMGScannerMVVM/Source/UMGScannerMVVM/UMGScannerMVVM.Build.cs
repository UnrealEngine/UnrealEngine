// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class UMGScannerMVVM : ModuleRules
{
	public UMGScannerMVVM(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModelViewViewModel",
			"UMG",
			"UMGScanner",
		});

		// The tests compile a widget Blueprint with an MVVM event.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new[]
			{
				"BlueprintGraph",
				"ModelViewViewModelBlueprint",
				"ModelViewViewModelEditor",
				"SlateCore",
				"UMGEditor",
				"UnrealEd",
				"WidgetHelper",
			});
		}
	}
}
