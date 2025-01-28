// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PhysicsSpatialReadiness : ModuleRules
{
    public PhysicsSpatialReadiness(ReadOnlyTargetRules Target) : base(Target)
    {
        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "Engine",
                "SpatialReadiness",
            });

        PublicDependencyModuleNames.AddRange(
            new string[] {
                "Core",
            }
        );

        SetupModulePhysicsSupport(Target);
    }
}
