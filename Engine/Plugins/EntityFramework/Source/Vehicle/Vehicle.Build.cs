// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class Vehicle : ModuleRules
{
	public Vehicle(ReadOnlyTargetRules Target) : base(Target)
	{
		// The Vehicles module is declared in Verse so it can carry @available. ModularVehicle adds the other part.
		SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Core",
				"CoreUObject",
				"Entity",
				"Execution",
				"NetCore",
				"Verse",
				"VerseEngine",
				"VerseNative",
				"VerseSimulation",
				"VerseTags",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ActorEntity",
				"Engine",
			});
	}
}
