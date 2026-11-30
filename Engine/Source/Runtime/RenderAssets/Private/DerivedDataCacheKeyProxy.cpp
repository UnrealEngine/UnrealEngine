// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheKeyProxy.h"

#if WITH_EDITOR

#include "DerivedDataCacheKey.h"

namespace UE::DerivedData
{

static_assert(sizeof(FCacheKeyProxy) == sizeof(FCacheKeyProxy));
static_assert(alignof(FCacheKeyProxy) == alignof(FCacheKeyProxy));

FCacheKeyProxy::FCacheKeyProxy()
{
	new(AsCacheKey()) FCacheKey();
}

FCacheKeyProxy::FCacheKeyProxy(const FCacheKey& InKey)
{
	new(AsCacheKey()) FCacheKey(InKey);
}

FCacheKeyProxy::~FCacheKeyProxy()
{
	AsCacheKey()->~FCacheKey();
}

} // UE::DerivedData

#else

namespace UE::DerivedData
{

FCacheKeyProxy::FCacheKeyProxy()
{
	new(this) Private::FCacheKeyDummy();
}

FCacheKeyProxy::~FCacheKeyProxy() = default;

} // UE::DerivedData

#endif // WITH_EDITOR