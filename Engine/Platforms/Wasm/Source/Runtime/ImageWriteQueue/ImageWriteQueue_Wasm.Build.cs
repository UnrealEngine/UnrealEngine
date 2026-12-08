// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ImageWriteQueue_Wasm : ImageWriteQueue
{
	protected override bool bUseGIOThreadPool => true;

	public ImageWriteQueue_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
    }
}
