// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ImageWriteQueue_Wasm : ImageWriteQueue
{
	protected override bool bUseGIOThreadPool => true;

	public ImageWriteQueue_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
    }
}
