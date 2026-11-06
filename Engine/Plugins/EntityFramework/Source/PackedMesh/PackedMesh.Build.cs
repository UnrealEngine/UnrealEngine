// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PackedMesh : ModuleRules
{
	public PackedMesh(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"VerseAssets",
				"VerseNative",
				"Solaris",		// Verse::AssetReflection::FRegistrar and the reflection base classes
				"uLangCore",	// uLang::CUTF8String in the reflector's public surface
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Entity",
				"RenderCore",
				"RHI",
			});

		SetupModulePhysicsSupport(Target);
	}
}
