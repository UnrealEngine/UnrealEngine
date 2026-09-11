// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Script/UAFScriptComponent.h"

#include "UAFCallFunctionNodeTestTypes.generated.h"

namespace UE::UAF::CallFunctionNodeTests
{
	// Ordered record of what a graph update did. The test leaf node and the script component below
	// both append to one instance of this, so a test can assert call ordering as well as call counts.
	struct FCallTrace
	{
		// Ordered events. The script component appends "Call". The test leaf appends "ChildPre" and "ChildPost".
		TArray<FString> Events;

		// Debug name of every function the script component was asked to dispatch
		TArray<FString> DispatchedFunctions;
	};
}

/** Script component that records each CallFunction dispatch instead of running a VM. */
USTRUCT()
struct FUAFCallFunctionTestScriptComponent : public FUAFScriptComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	// FUAFScriptComponent interface
	virtual void CallEventByName(TConstStructView<FUAFScriptContextData> InContextData) override
	{
	}

	virtual TConstArrayView<UE::UAF::FScriptEventInfo> GetScriptEvents() override
	{
		return TConstArrayView<UE::UAF::FScriptEventInfo>();
	}

	virtual bool CallFunction(const UE::UAF::FFunctionCall& InCall) override
	{
		if (Trace != nullptr)
		{
			Trace->Events.Add(TEXT("Call"));
			Trace->DispatchedFunctions.Add(InCall.Function.GetDebugName());
		}

		return true;
	}

	// The trace this component appends to.
	// Not a UPROPERTY: the test owns the trace and it outlives the asset instance.
	UE::UAF::CallFunctionNodeTests::FCallTrace* Trace = nullptr;
};
