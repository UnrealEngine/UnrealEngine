// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FAssetData;

namespace NiagaraDiffAgainstFileAction
{
	/** Prompts for a .uasset file anywhere on disk and diffs it, as the old side, against the given system. */
	void ExecuteForAsset(const FAssetData& SystemAsset);
}
