// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealCookedEditorTarget : TargetRules
{
	public UnrealCookedEditorTarget( TargetInfo Target ) : base(Target)
	{
		Type = TargetType.Editor;
		bExplicitTargetForType = true;

		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("UnrealGame");

		SetDefaultsForCookedEditor(false, true);
	}
}
