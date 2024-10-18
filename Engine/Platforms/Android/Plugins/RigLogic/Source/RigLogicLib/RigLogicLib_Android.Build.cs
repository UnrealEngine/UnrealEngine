// Copyright Epic Games, Inc. All Rights Reserved.
namespace UnrealBuildTool.Rules
{
	public class RigLogicLib_Android : RigLogicLib
	{
		public RigLogicLib_Android(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDefinitions.Add("RL_BUILD_WITH_NEON=1");
			PrivateDefinitions.Add("RL_USE_HALF_FLOATS=1");
		}
	}
}