// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class uLangCore_Wasm : uLangCore
{
	public uLangCore_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDefinitions.Add("ULANG_PLATFORM_EXTENSION=1");
		PublicDefinitions.Add("ULANG_PLATFORM=Wasm");
	}
}
