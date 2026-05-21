// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/IDelegateInstance.h"
#include "IO/IoStoreOnDemand.h"
#include "UObject/GCObject.h"

class UCanvas;
class APlayerController;
class UGameViewportClient;

namespace UE::IoStore
{

class FIoStoreOnDemandHudPanel : public FGCObject
{
public:
	FIoStoreOnDemandHudPanel();
	virtual ~FIoStoreOnDemandHudPanel();

	//~ Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("FIoStoreOnDemandHudPanel");
	}
	//~ End FGCObject interface

private:
	void OnDraw(UCanvas* Canvas);

#if WITH_EDITOR
	void OnDebugDraw(UCanvas* Canvas, APlayerController* PlayerController);

	FDelegateHandle DebugDrawDelegateHandle;
#else
	void BindToViewport(UGameViewportClient* ViewportClient);
	void OnViewportCreated();
	void OnEndDraw();

	TObjectPtr<UCanvas> DrawCanvas = nullptr;
	FDelegateHandle ViewportCreatedHandle;
	FDelegateHandle EndDrawDelegateHandle;
#endif // WITH_EDITOR

	FOnDemandHttpStats HttpStats;
	uint32 ThroughputSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	uint32 PreviousThroughputSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	int32 RateLimitSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	uint32 PeakThroughputKiBps = 0;
	double LastThroughputPollTime = 0.0;
};

} // namespace UE::IoStore
