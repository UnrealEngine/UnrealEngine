// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncMessageHandle.h"
#include "EngineRuntimeTests.h"			// For AEngineTestTickActor
#include "UObject/WeakObjectPtrTemplates.h"

#include "AsyncMessageSystemPerformanceTests.generated.h"

struct FAsyncMessage;
struct FAsyncMessageBindingOptions;
struct FAsyncMessageId;

/**
* A very simple test payload referencing an actor
*/
USTRUCT(NotBlueprintType, meta=(Hidden))
struct FAsyncMessagePerfTestPayload
{
	GENERATED_BODY()
	
	TWeakObjectPtr<AEngineTestTickActor> TargetActor = nullptr;

	// If true, then the test actor will simulate less work
	bool bDoLessWork = false;
};

/**
 * A test actor class which is to be used for async mesage performance testing
 */
UCLASS(NotBlueprintable, NotBlueprintType, meta=(Hidden))
class AASyncMessagePerfTest : public AEngineTestTickActor
{
	GENERATED_BODY()
public:
	
	void SetupBindingToMessage(const FAsyncMessageId& MessageToBindTo, const FAsyncMessageBindingOptions& BindingOpts);	
	void HandleTestCallback(const FAsyncMessage& Message);
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	
	TArray<FAsyncMessageHandle> BoundHandles;

	// A function which simulates doing some CPU floating point work
	void DoTestWork();
	// Properties used in the DoTestWork function above
	float MathCounter = 0.0f;
	float MathIncrement = 0.01f;
	float MathLimit = 1.0f;

	void DoSimpleTestWork();
};