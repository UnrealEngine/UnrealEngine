// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class EpicGamesEngineRestricted : ModuleRules
{	public EpicGamesEngineRestricted(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "EGERes";
		SetupVerse("/Verse.org/Temporary", VerseScope.InternalAPI, VerseVNI.Disabled);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",
				"VerseVMCodeGen",
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"NetCore",
				"Solaris",
				"Verse",
				"uLangCore",
				// ... add private dependencies that you statically link with here ...	
			}
			);

		// This module uses neither physics nor Iris. Engine targets keep both as public dependencies, which dependents may
		// rely on transitively; programs without the engine would otherwise link all of Chaos for nothing.
		if (Target.bCompileAgainstEngine)
		{
			SetupModulePhysicsSupport(Target);

			const bool bIrisAddAsPublicDependency = true;
			SetupIrisSupport(Target, bIrisAddAsPublicDependency);
		}
	}
}
