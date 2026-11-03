// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResultJson.h"
#include "Containers/Ticker.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"
#include "WFToolsetWaitAsyncResult.generated.h"

struct FWidgetFinderWaitResponse;

/**
 * Async result for UWidgetFinderToolset::WaitForQuery, completing exactly once with a
 * FWidgetFinderWaitResponse serialized to JSON. Schema and value are both reflection-derived from that
 * struct, so they stay in lockstep.
 */
UCLASS(MinimalAPI)
class UWidgetFinderWaitAsyncResult : public UAsyncFunctionResultJson
{
	GENERATED_BODY()

public:
	/** Complete this result, serializing the response into the JSON value the schema describes. */
	void Complete(const FWidgetFinderWaitResponse& Response);

	/**
	 * Poll the tool call for cancellation status to unregister the observer and not leave it active for the whole session.
	 * Polled because FCancellationToken is a bare flag with nothing to subscribe to, and a wait with no timeout never clears the observer.
	 */
	void WatchForCancellation(int32 InObserverId);

protected:
	virtual TSharedRef<FJsonObject> MakeJsonSchema() const override;

private:
	/** Unregisters the observer once cancelled, and stops as soon as the wait is settled either way. */
	bool TickCancellation(float DeltaTime);

	/** The query observer this result waits on, or INDEX_NONE once nothing is left to unregister. */
	int32 ObserverId = INDEX_NONE;

	FTSTicker::FDelegateHandle CancellationTickerHandle;
};
