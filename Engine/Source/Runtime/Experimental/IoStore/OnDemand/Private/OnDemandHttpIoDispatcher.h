// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/HttpIoDispatcher.h"
#include "Templates/SharedPointer.h"

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{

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
