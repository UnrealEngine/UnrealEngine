// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Mac", "Linux", "LinuxArm64")]
public class GrpcClient : ModuleRules
{
	public GrpcClient(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"gRPC"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core"
			}
		);
	}
}
