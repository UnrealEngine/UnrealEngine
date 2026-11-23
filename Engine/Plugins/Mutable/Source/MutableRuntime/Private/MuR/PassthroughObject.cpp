// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/PassthroughObject.h"


namespace UE::Mutable::Private
{
	PASSTHROUGH_ID GetPassthroughId(const TSoftObjectPtr<UObject>& SoftObjectPtr)
	{
		PASSTHROUGH_ID Id = GetTypeHash(SoftObjectPtr.ToSoftObjectPath().ToString().ToLower());

		if (Id == PASSTHROUGH_ID_INVALID)
		{
			++Id;
		}

		return Id;
	}
}
