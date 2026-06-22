// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "IO/IoHash.h"
#include "Templates/TypeCompatibleBytes.h"

namespace UE::DerivedData
{

struct FCacheKey;

namespace Private
{
	struct FCacheKeyDummy
	{
		const ANSICHAR* BucketNamePtrDummy = nullptr;
		FIoHash HashDummy;
	};
} // Private

struct FCacheKeyProxy : private TAlignedBytes<sizeof(UE::DerivedData::Private::FCacheKeyDummy), alignof(UE::DerivedData::Private::FCacheKeyDummy)>
{
	/** Constructs a proxy holding an empty cache key (null bucket, zero hash). */
	ENGINE_API FCacheKeyProxy();
	ENGINE_API FCacheKeyProxy(const FCacheKey& InKey);
	ENGINE_API ~FCacheKeyProxy();
	FCacheKey* AsCacheKey() { return (FCacheKey*)this;  }
	const FCacheKey* AsCacheKey() const { return (const FCacheKey*)this; }
};

} // UE::DerivedData
