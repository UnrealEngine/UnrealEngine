// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// One Wasm platform covers desktops and phones: mouse and keyboard needs an attached mouse there (FWasmApplication::IsMouseAttached:
// a fine pointer or a mouse event seen), so a phone stays on touch and a game's mouse cursor stays hidden
public class CommonUI_Wasm : CommonUI
{
	public CommonUI_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}

	protected override bool bPlatformKBMRequiresAttachedMouse { get { return true; } }
}
