// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RewindDebugger/UAFTrace.h"

#define UE_API UAFANIMNODE_API

#if UAF_TRACE_ENABLED

struct FUAFAssetInstance;

namespace UE::UAF
{
	struct FUAFAnimOp;

	UE_API void TraceAnimOps(const TArray<FUAFAnimOp*>& AnimOps, const FUAFAssetInstance& AssetInstance, const UObject* OuterObject);
}

#define UAF_TRACE_ANIMOPS(AnimOps, AssetInstance, Object) UE::UAF::TraceAnimOps(AnimOps, AssetInstance, Object);

#else

#define UAF_TRACE_ANIMOPS(AnimOps, AssetInstance, Object)

#endif

#undef UE_API
