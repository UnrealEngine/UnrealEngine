// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"

#if UE_AUTORTFM

namespace AutoRTFM::ForTheRuntime
{

enum class EHazardType
{
	CriticalSection,
	RWLock,
	OpenFree,
};

AUTORTFM_DISABLE void ReportAutoRTFMHazard(EHazardType HazardType);

} // namespace AutoRTFM::ForTheRuntime

#endif // UE_AUTORTFM