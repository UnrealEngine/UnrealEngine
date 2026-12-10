// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Rich, real and indexed curves with their key handles, the curve asset base and the linear color and float curves, on the object system alone.
public class Curves : ModuleRules
{
	public Curves(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
		]);
	}

	// The tests create, save and load objects, which needs the object system that Tests/CurvesTestSetup.cpp starts
	public override void PrepareModuleForImplicitTests(TestModuleRules TestModule)
	{
		TestModule.PrivateDependencyModuleNames.AddRange(["ApplicationCore", "MainLoop"]);
	}
}
