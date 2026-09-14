// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntitySkeletalAnimationEditor : ModuleRules
{
	public EntitySkeletalAnimationEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"EntityEditor",
				"EntitySkeletalAnimation",
				"PropertyEditor",
				"Persona",
				"Slate",
				"SlateCore",
				"TedsAssetData",
				"TedsEverythingPicker",
				"TedsQueryStack",
				"TedsTableViewer",
				"TedsTypeInfo",
				"ToolWidgets", 
				"TypedElementFramework",
				"UAF",
				"UnrealEd",
				"Verse",
				"VerseAssets",
				"VerseModifier",
				"VerseModifierEditor",
				"VerseNative",
				"EntityModifiers",
				"Entity",
				"Component",
			});
	}
}