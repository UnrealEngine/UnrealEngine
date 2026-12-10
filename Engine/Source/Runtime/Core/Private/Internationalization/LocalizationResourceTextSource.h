// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Internationalization/LocChunkRegistry.h"
#include "Internationalization/ILocalizedTextSource.h"
#include "Internationalization/LocalizedTextSourceTypes.h"

class FTextLocalizationResource;

/**
 * Implementation of a localized text source that loads data from Localization Resource (LocRes) files.
 */
class FLocalizationResourceTextSource : public ILocalizedTextSource
{
public:
	//~ ILocalizedTextSource interface
	virtual bool GetNativeCultureName(const ELocalizedTextSourceCategory InCategory, FString& OutNativeCultureName) override;
	virtual void GetLocalizedCultureNames(const ELocalizationLoadFlags InLoadFlags, TSet<FString>& OutLocalizedCultureNames) override;
	virtual void LoadLocalizedResources(const ELocalizationLoadFlags InLoadFlags, TConstArrayView<FString> InPrioritizedCultures, FTextLocalizationResource& InOutNativeResource, FTextLocalizationResource& InOutLocalizedResource) override;

	/**
	 * Load the localized resources from the LocRes files for the given cultures at the given paths into the given maps (ELocalizationLoadFlags controls which resources should be loaded).
	 *
	 * @param OutLoadedLocalizationPaths The subset of InPrioritizedLocalizationPaths and InGameNativePaths that actually yields LocRes data, so that a caller can know what was loaded rather than having to predict it.
	 */
	void LoadLocalizedResourcesFromPaths(TConstArrayView<FString> InPrioritizedNativePaths, TConstArrayView<FString> InPrioritizedLocalizationPaths, TConstArrayView<FString> InGameNativePaths, const ELocalizationLoadFlags InLoadFlags, TConstArrayView<FString> InPrioritizedCultures, FTextLocalizationResource& InOutNativeResource, FTextLocalizationResource& InOutLocalizedResource, TArray<FString>* OutLoadedLocalizationPaths = nullptr) const;

	FLocChunkRegistry& GetLocChunkRegistry()
	{
		return ChunkRegistry;
	}

private:
	FLocChunkRegistry ChunkRegistry;
};
