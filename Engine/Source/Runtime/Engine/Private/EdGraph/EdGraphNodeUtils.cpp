// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EdGraph/EdGraphNodeUtils.h"

#if WITH_EDITOR

/*******************************************************************************
 * FNodeTextCache
 ******************************************************************************/

void FNodeTextCache::UpdateCacheIternal(FText const& InText) const
{
	bool bShouldUseLocalizedNodeAndPinNames = false;
	GConfig->GetBool( TEXT("Internationalization"), TEXT("ShouldUseLocalizedNodeAndPinNames"), bShouldUseLocalizedNodeAndPinNames, GEditorSettingsIni );

	if (bShouldUseLocalizedNodeAndPinNames)
	{
		CachedText = InText;
	}
	else
	{
		CachedText = FText::FromString(InText.BuildSourceString());
	}
}

#endif // WITH_EDITOR
