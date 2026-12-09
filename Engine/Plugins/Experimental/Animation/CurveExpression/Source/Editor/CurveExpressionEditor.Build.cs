// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool;

public class CurveExpressionEditor : ModuleRules
{
	public CurveExpressionEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"GraphEditor",
			}
		);

		PrivateDependencyModuleNames.AddAll(
			"AnimGraph",
			"AssetDefinition",
			"BlueprintGraph",
			"Core",
			"CoreUObject",
			"CurveExpression",
			"Engine", 
			"Kismet",
			"Slate",
			"SlateCore",
			"UnrealEd"
		);
	}
}
