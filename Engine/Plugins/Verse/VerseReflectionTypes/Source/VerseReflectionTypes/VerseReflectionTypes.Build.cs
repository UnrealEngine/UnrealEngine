// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseReflectionTypes : ModuleRules
{
	public VerseReflectionTypes(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/Reflection", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"VerseNative",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
			});
	}
}
