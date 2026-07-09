// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class KismetCompiler : ModuleRules
{
	public KismetCompiler(ReadOnlyTargetRules Target) : base(Target)
	{
		// Thin shim module: the compiler implementation lives in BlueprintGraph. This module
		// remains so that FModuleManager::LoadModuleChecked<IKismetCompilerInterface>("KismetCompiler")
		// keeps resolving to a live module hosting FKismet2CompilerModule.
		PublicDependencyModuleNames.AddRange([
			"BlueprintGraph",
		]);

		PrivateDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"Engine",
			"MessageLog",
			"UnrealEd",
		]);
	}
}
