// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Class.h"

#include "VVMVerseModuleClass.generated.h"

/**
 * UClass subclass used for Verse module objects in the VVM.
 */
UCLASS(MinimalAPI, within = Package)
class UVerseModuleClass : public UClass
{
	GENERATED_BODY()

public:
	virtual void PostLoad() override;

	/** Mark this module as owning at least one persistent weak_map. */
	void SetHasPersistentMaps() { bHasPersistentMaps = true; }

private:
	/** True if this module owns persistent weak_maps */
	UPROPERTY()
	bool bHasPersistentMaps = false;
};
