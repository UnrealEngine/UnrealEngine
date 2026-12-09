// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class InputCore_Wasm : InputCore
{
	public InputCore_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.Add("ApplicationCore");
	}
}
