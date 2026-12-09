// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
