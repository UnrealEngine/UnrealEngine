// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/Metrics.h"
#include "MetricsPriv.h"
#include "Utils.h"
#include <algorithm>  // for std::max

namespace AutoRTFM
{

#if (defined(__AUTORTFM) && __AUTORTFM)

FAutoRTFMMetrics GAutoRTFMMetrics;

void ResetAutoRTFMMetrics()
{
	GAutoRTFMMetrics = {};
}

FAutoRTFMMetrics GetAutoRTFMMetrics()
{
	return GAutoRTFMMetrics;
}

#else  // __AUTORTFM off

void ResetAutoRTFMMetrics() {}

FAutoRTFMMetrics GetAutoRTFMMetrics()
{
	return {};
}

#endif

}  // namespace AutoRTFM
