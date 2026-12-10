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
			// Tattoo builder: FKey in the config's input settings (UCharacterTattooBuilderConfig::Input).
			"InputCore",
			"CharacterEditState",
			"MetaHumanCharacterPalette",
			"TextureSynthesis",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// Tattoo builder: TMeshAABBTree3 behind the triangle lookups (picking, UV and stamp candidates).
			"GeometryCore",
			"IKRig",
			"ImageWrapper",
			"RenderCore",
			"SlateCore",
			"TextureSynthesisCore",
			// Tattoo builder: GPU compositor (RDG, render targets) and its shaders.
			"RHI",
			"CharacterEditToolsShaders",
			// Tattoo builder: prototype recipe JSON converter (tests) and plugin paths.
			"Json",
			"Projects",
		});

		// Appearances own an editor-only bake configuration. The texture synthesis tool reads the head from the imported model
		// in the editor, which has it, and from the render data elsewhere.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("MaterialBakeTool");
			PrivateDependencyModuleNames.Add("TextureSynthesisEditor");

			// Undo/redo transactions of the tools (FScopedTransaction, editor builds only) and GEditor->UndoTransaction in the tests.
			PrivateDependencyModuleNames.Add("UnrealEd");

			// Tattoo builder tests only (MakePosedGridComponent builds a transient skeletal mesh), under WITH_EDITOR.
			PrivateDependencyModuleNames.AddRange(new string[] { "MeshDescription", "StaticMeshDescription", "SkeletalMeshDescription" });
		}
	}
}
