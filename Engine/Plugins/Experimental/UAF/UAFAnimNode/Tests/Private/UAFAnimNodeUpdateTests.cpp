// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include <catch2/catch_test_macros.hpp>

// ---------------------------------------------------------------------------
// FUAFAnimGraphUpdateContext
// ---------------------------------------------------------------------------

TEST_CASE("FUAFAnimGraphUpdateContext.TLS", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;
	float DeltaTime = 0.033f;

	CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), nullptr);

	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, DeltaTime);
		CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), &Context);

		{
			FUAFAnimGraphUpdateContext Context2(HostObject, VariablesOwner, GCReferences, DeltaTime);
			CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), &Context2);
		}

		CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), &Context);
	}

	CHECK_EQUAL(FUAFAnimGraphUpdateContext::GetCurrentFromTLS(), nullptr);
}

TEST_CASE("FUAFAnimGraphUpdateContext.PlayRate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;
	float DeltaTime = 0.033f;

	FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, DeltaTime);

	CHECK_EQUAL(Context.GetPlayRate(), 1.0f);
	CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime);

	{
		Context.PushPlayRate(2.0f);

		CHECK_EQUAL(Context.GetPlayRate(), 1.0f * 2.0f);
		CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime * 1.0f * 2.0f);

		{
			Context.PushPlayRate(0.2f);

			CHECK_EQUAL(Context.GetPlayRate(), 1.0f * 2.0f * 0.2f);
			CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime * 1.0f * 2.0f * 0.2f);

			Context.PopPlayRate();
		}

		CHECK_EQUAL(Context.GetPlayRate(), 1.0f * 2.0f);
		CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime * 1.0f * 2.0f);

		Context.PopPlayRate();
	}

	CHECK_EQUAL(Context.GetPlayRate(), 1.0f);
	CHECK_EQUAL(Context.GetDeltaTime(), DeltaTime);
}
