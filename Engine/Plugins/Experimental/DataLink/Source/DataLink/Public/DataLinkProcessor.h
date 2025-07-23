// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/StructView.h"
#include "UObject/Object.h"
#include "DataLinkProcessor.generated.h"

class FDataLinkExecutor;

/** Short-lived object wrapping its owning executor for processors to call */
struct FDataLinkProcessorContext
{
	explicit FDataLinkProcessorContext(const FDataLinkExecutor& InExecutor);

	/**
	 * Gets a brief description of the context for debugging purposes.
	 * Returns a valid context name when WITH_DATALINK_CONTEXT is true.
	 * Note: WITH_DATALINK_CONTEXT is true in builds with logging enabled.
	 */
	DATALINK_API FStringView GetContextName() const;

	/** Gets the object that is responsible for this execution */
	DATALINK_API UObject* GetContextObject() const;

private:
	/** Executor that owns this context */
	const FDataLinkExecutor& Executor;
};

/** Processors execute logic on the output data of a data link graph execution */
UCLASS(MinimalAPI, Abstract, EditInlineNew)
class UDataLinkProcessor : public UObject
{
	GENERATED_BODY()

public:
	/** Called when the data link graph execution has output data */
	void ProcessOutput(FDataLinkProcessorContext& InContext, FConstStructView InOutputDataView);

protected:
	virtual void OnProcessOutput(FDataLinkProcessorContext& InContext, FConstStructView InOutputDataView)
	{
	}
};
