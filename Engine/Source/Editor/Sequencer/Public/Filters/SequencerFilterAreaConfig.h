// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SequencerFilterAreaConfig.generated.h"

#define UE_API SEQUENCER_API

/** 
 * Config data that applies the entire filter area, regardless whether the filter bar displayed is in instanced or linked mode.
 * @see FSequencerFilterBarConfig
 */
USTRUCT()
struct FSequencerFilterAreaConfig
{
	GENERATED_BODY()
	
	UE_API void SetIsFilterBarVisible(bool bNewIsVisible);
	UE_API bool IsFilterBarVisible() const;
	
	UE_API void SetPreserveFiltersOnUnlink(bool bValue);
	UE_API bool GetPreserveFiltersOnUnlink() const;
	
private:
	
	/** Whether the filter bar should be visible. */
	UPROPERTY()
	bool bIsFilterBarVisible = false;
	
	/** Whether when you unlink your filters, you want the filters in your linked filter bar to be copied into the unlinked filter bar. */
	UPROPERTY()
	bool bPreserveFiltersOnUnlink = true;
	
	// TODO UE-362150: safe whether the filter bar should be instanced or linked
};

#undef UE_API
