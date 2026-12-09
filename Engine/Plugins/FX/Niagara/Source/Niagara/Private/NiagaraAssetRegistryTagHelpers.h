// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/AssetRegistryTagsContext.h"

namespace NiagaraAssetRegistryTagHelpers
{
	// Should we gather all tags for the asset registry or not
	// You can skip gathering tags if an in memory modified system asset registry query result does not depend on the tag data
	inline bool ShouldGatherAllTags(const FAssetRegistryTagsContext& Context)
	{
		return Context.IsFullUpdate() || Context.IsSaving();
	}
}
