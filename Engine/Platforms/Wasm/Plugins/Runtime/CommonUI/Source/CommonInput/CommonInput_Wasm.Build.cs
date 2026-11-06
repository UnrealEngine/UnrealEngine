// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// One Wasm platform covers desktops and phones: mouse and keyboard needs an attached mouse there (FWasmApplication::IsMouseAttached:
// a fine pointer or a mouse event seen), so a phone stays on touch and a game's mouse cursor stays hidden
public class CommonInput_Wasm : CommonInput
{
	public CommonInput_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}

	protected override bool bPlatformKBMRequiresAttachedMouse { get { return true; } }
}
