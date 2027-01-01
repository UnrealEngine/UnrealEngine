// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Materials/ParameterCollectionBufferStore.h"
#include "RHICommandList.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

// The bookkeeping of the store, without an RHI: no entry here gets a uniform buffer.
TEST_CASE("RenderAssets::ParameterCollectionBufferStore::Entries", "[RenderAssets][ParameterCollectionBufferStore]")
{
	FMaterialParameterCollectionBufferStore Store;
	const FGuid First = FGuid::NewGuid();
	const FGuid Second = FGuid::NewGuid();

	CHECK(Store.Num() == 0);
	CHECK(Store.FindBuffer(First) == nullptr);

	// An invalid id or no data registers nothing.
	CHECK(Store.UpdateBuffer(FGuid(), { FVector4f(1.0f) }, true, TEXT("Collection")) == nullptr);
	CHECK(Store.UpdateBuffer(First, {}, true, TEXT("Collection")) == nullptr);
	CHECK(Store.Num() == 0);

	SECTION("Reference counted")
	{
		Store.AddRef(First);
		Store.AddRef(First);
		CHECK(Store.Num() == 1);
		CHECK(Store.FindBuffer(First) == nullptr);
		CHECK(Store.GetRegisteredCollectionsDebugString().Contains(First.ToString()));

		Store.Release(First);
		CHECK(Store.Num() == 1);
		Store.Release(First);
		CHECK(Store.Num() == 0);

		// Releasing an id that isn't there does nothing.
		Store.Release(Second);
		CHECK(Store.Num() == 0);
	}

	SECTION("Reconciled")
	{
		Store.AddRef(First);
		Store.AddRef(Second);
		CHECK(Store.Num() == 2);

		Store.RetainOnly({ Second });
		CHECK(Store.Num() == 1);
		CHECK_FALSE(Store.GetRegisteredCollectionsDebugString().Contains(First.ToString()));
		CHECK(Store.GetRegisteredCollectionsDebugString().Contains(Second.ToString()));

		Store.RetainOnly({});
		CHECK(Store.Num() == 0);
	}

	// A removed entry is freed by a command on the immediate command list. Nothing else runs the list in this process, and the
	// list asserts at exit that it has no commands left.
	FRHICommandListImmediate::Get().ImmediateFlush(EImmediateFlushType::FlushRHIThread);
}

// The store shaders fall back to when a collection has no scene is reachable without Engine.
TEST_CASE("RenderAssets::ParameterCollectionBufferStore::DefaultStore", "[RenderAssets][ParameterCollectionBufferStore]")
{
	CHECK(GDefaultParameterCollectionBufferStore.FindBuffer(FGuid::NewGuid()) == nullptr);
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS
