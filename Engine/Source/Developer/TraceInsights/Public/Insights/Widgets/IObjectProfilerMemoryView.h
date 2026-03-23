// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/StringFwd.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API TRACEINSIGHTS_API

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Insights::ObjectProfiler
{

/** Interface for the Object Profiler Memory View. */
class IObjectProfilerMemoryView
{
public:

	/** Default constructor. */
	IObjectProfilerMemoryView() {}

	/** Virtual destructor. */
	 virtual ~IObjectProfilerMemoryView() {}

	virtual TSharedRef<SWidget> GetWidget() = 0;
	
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FGetActors, const FAssetData& Asset, TArray<FSoftObjectPath>& OutActors);
	virtual void SetGetActorsDelegate(FGetActors InDelegate) = 0;
};

} // namespace UE::Insights::ObjectProfiler

#undef UE_API
