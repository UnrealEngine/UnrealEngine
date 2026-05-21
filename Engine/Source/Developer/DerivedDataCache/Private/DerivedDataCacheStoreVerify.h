// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCache.h"

struct FDerivedDataCacheVerificationStats;

namespace UE::DerivedData
{

class IVerifyCacheStore : public ICacheEx
{
public:
	virtual void GatherVerificationStats(FDerivedDataCacheVerificationStats& OutStats) const = 0;
};

} // UE::DerivedData
