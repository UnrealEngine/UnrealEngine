// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IImgMediaModule.h"

class FImgMediaMipMapInfo;
class UMediaSource;

/**
 * Extended Private Interface for the ImgMedia module.
 */
class IImgMediaModulePrivate
	: public IImgMediaModule
{
public:
	/**
	 * Returns a pointer to the module instance if loaded, null otherwise.
	 */
	static inline IImgMediaModulePrivate* Get()
	{
		return FModuleManager::GetModulePtr<IImgMediaModulePrivate>("ImgMedia");
	}
	
	/**
	 * Returns existing instance of the module, loads it if it was not already loaded.
	 * Beware of calling this during the shutdown phase, though. The module might have been unloaded already.
	 */
	static IImgMediaModulePrivate& GetOrLoad()
	{
		return FModuleManager::LoadModuleChecked<IImgMediaModulePrivate>("ImgMedia");
	}

	/**
	 * Get or create a shared MipMapInfo for the given media source that can be reused by different players.
	 * If the source already has an entry, returns it. Otherwise, creates a new one.
	 *
	 * @param InMediaSource Optional media source to look up. Can be null, in which case a new MipMapInfo is created but not stored in the map.
	 * @return The MipMapInfo for this source.
	 */
	virtual TSharedPtr<FImgMediaMipMapInfo, ESPMode::ThreadSafe> GetOrCreateSharedMipMapInfo(const UMediaSource* InMediaSource) = 0;
};