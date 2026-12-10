// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IasCache.h"
#include "IO/HttpIoDispatcher.h"
#include "Templates/SharedPointer.h"

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{

struct FOnDemandStreamingCacheLayout;

/** Describes the system making the request */
enum class EHttpRequestType : uint8
{
	Streaming = 0,	/** IAS */
	Installed,		/** IAD */

	NUM_SOURCES
};

/** Describes the current state of the game (at least as far as the dispatcher sees it) */
enum class EGameState : uint8
{
	Idle,
	Gameplay,
};

class IOnDemandHttpIoDispatcher
	: public IHttpIoDispatcher
{
public:
	virtual ~IOnDemandHttpIoDispatcher() = default;

#if UE_IAS_CACHE_LAYOUT_DEBUG
	/**
	 * Fills OutLayout from the IAS cache, for debug displays.
	 * @return False if there is no cache, in which case OutLayout is left invalid.
	 */
	virtual bool GetCacheDebugLayout(FOnDemandStreamingCacheLayout& OutLayout, int32 NumRegions) const = 0;
#endif
};

TSharedPtr<IOnDemandHttpIoDispatcher> MakeOnDemanHttpIoDispatcher(TUniquePtr<class IIasCache>&& Cache);

} // namespace UE::IoStore

constexpr const TCHAR* LexToString(UE::IoStore::EGameState Value)
{
	switch (Value)
	{
		case UE::IoStore::EGameState::Idle:
			return TEXT("Idle");
		case UE::IoStore::EGameState::Gameplay:
			return TEXT("Running");
		default:
			return TEXT("Unknown");
	}
}

#undef UE_API
