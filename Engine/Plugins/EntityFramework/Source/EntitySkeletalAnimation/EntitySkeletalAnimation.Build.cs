// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntitySkeletalAnimation : ModuleRules
{
	public EntitySkeletalAnimation(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Component", 
				"Core",
				"CoreUObject",
				"ControlRig",
				"Engine",
				"Entity",
				"MassCore",
				"MassEntity",
				"NetCore",
				"RenderCore",
				"RigidPhysicsCore",
				"RigVM",
				"uLangCore",
				"VerseAssets",
				"VerseEngine",
				"VerseNative",
				"VersePredicts",
				"VerseSimulation",
				"VerseSpatialMath",
			});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"ControlRigDeveloper",
				});
		}
		
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"UAF",
				"UAFAnimGraph",
				"UAFControlRig",
				"Verse",
				"EntityModifiers", 
				"VerseModifier",
				"MassCore",
				"MassEntity",
			});
	}
}