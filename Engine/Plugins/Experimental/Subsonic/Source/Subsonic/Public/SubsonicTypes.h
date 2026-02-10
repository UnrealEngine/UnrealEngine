// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "SubsonicTypes.generated.h"


namespace UE::Subsonic
{
	/**
	* Handle to a playing instance of a Subsonic event.
	*/
	USTRUCT(BlueprintType)
	struct FSubsonicEventInstance final
	{
		GENERATED_USTRUCT_BODY();

		bool operator==(const FSubsonicEventInstance& Other) const
		{
			return RawHandle == Other.RawHandle;
		}

	private:
		uint32 RawHandle = 0;

		friend class FSubsonicSubsystemImpl;
		friend uint32 GetTypeHash(FSubsonicEventInstance Instance)
		{
			return GetTypeHash(Instance.RawHandle);
		}
	};
} // namespace UE::Subsonic