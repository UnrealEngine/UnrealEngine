// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class CharacterEditTools : ModuleRules
{
	public CharacterEditTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
			"ImageCore",
			"CharacterEditState",
			"MetaHumanCharacterPalette",
			"TextureSynthesis",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"IKRig",
			"ImageWrapper",
			"RenderCore",
			"SlateCore",
			"TextureSynthesisCore",
		});

		// Appearances own an editor-only bake configuration. The texture synthesis tool reads the head from the imported model
		// in the editor, which has it, and from the render data elsewhere.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("MaterialBakeTool");
			PrivateDependencyModuleNames.Add("TextureSynthesisEditor");
		}
	}
}
