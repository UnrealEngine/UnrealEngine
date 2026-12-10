// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

struct FAssetData;

namespace NiagaraDiffAgainstFileAction
{
	/** Prompts for a .uasset file anywhere on disk and diffs it, as the old side, against the given system. */
	void ExecuteForAsset(const FAssetData& SystemAsset);
}
