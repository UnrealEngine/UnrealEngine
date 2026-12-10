// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CustomResourcePool.h"
#include "RenderFrameBoundary.h"
#include "RHICommandList.h"
#include "TestHarness.h"

namespace UE::RenderCore::Tests
{

namespace
{
	struct FCountingResourcePool final : ICustomResourcePool
	{
		int32 NumTicks = 0;

		virtual void Tick(FRHICommandListImmediate&) override
		{
			++NumTicks;
		}
	};
}

// EndFrameRenderThread, and loops that never end a render thread frame, age the pools with one TickResourcePools call per
// frame; each call must age every pool exactly once. (EndFrameRenderThread itself needs an RHI, which low-level tests lack.)
TEST_CASE("RenderCore::RenderFrameBoundary::PoolsAgeOncePerFrame", "[RenderCore][RenderFrameBoundary]")
{
	FCountingResourcePool Pool;
	ICustomResourcePool* const PreviousPool = GCustomResourcePool;
	GCustomResourcePool = &Pool;

	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	constexpr int32 NumFrames = 3;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		UE::RenderCore::TickResourcePools(RHICmdList);
		CHECK(Pool.NumTicks == Frame + 1);
	}

	GCustomResourcePool = PreviousPool;
}

}

#endif // WITH_LOW_LEVEL_TESTS
