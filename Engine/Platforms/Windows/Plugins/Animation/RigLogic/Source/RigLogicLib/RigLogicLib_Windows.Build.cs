// Copyright Epic Games, Inc. All Rights Reserved.
namespace UnrealBuildTool.Rules
{
	public class RigLogicLib_Windows : RigLogicLib
	{
		public RigLogicLib_Windows(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDefinitions.Add("RL_BUILD_WITH_SSE");
			PrivateDefinitions.Add("RL_BUILD_WITH_HALF_FLOATS");
		}
	}
}