// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "UObject/SoftObjectPath.h"

#define UE_API TRACEINSIGHTS_API

class SWidget;
struct FAssetData;

namespace UE::Insights::ObjectProfiler
{

class IAssetInfoProvider;

/** Interface for the Object Profiler Memory View. */
class IObjectProfilerMemoryView
{
public:
	/** Default constructor. */
	IObjectProfilerMemoryView() {}

	/** Virtual destructor. */
	 virtual ~IObjectProfilerMemoryView() {}

	virtual TSharedRef<SWidget> GetWidget() = 0;

	// deprecated; to be removed
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FGetActors, const FAssetData& Asset, TArray<FSoftObjectPath>& OutActors);
	virtual void SetGetActorsDelegate(FGetActors InDelegate) {}

	virtual void SetAssetInfoProvider(TSharedPtr<IAssetInfoProvider> InAssetInfoProvider) = 0;
};

} // namespace UE::Insights::ObjectProfiler

#undef UE_API
