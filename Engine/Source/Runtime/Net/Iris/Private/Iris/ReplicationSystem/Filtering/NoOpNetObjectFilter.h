// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Iris/ReplicationSystem/Filtering/NetObjectFilter.h"

#include "NoOpNetObjectFilter.generated.h"

// No-op filter. Used as a placeholder when a dynamic filter has been destroyed.
UCLASS(Transient)
class UNoOpNetObjectFilter : public UNetObjectFilter
{
	GENERATED_BODY()

public:
	virtual bool AddObject(uint32 ObjectIndex, FNetObjectFilterAddObjectParams&) override { return false; }
	virtual void RemoveObject(uint32 ObjectIndex, const FNetObjectFilteringInfo&) override {}

protected:
	virtual void OnInit(const FNetObjectFilterInitParams&) override {}
	virtual void OnDeinit() override {}
	virtual void OnMaxInternalNetRefIndexIncreased(uint32 NewMaxInternalIndex) override {}
};
