// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "Containers/StringView.h"
#include "DebugDraw.h"
#include "Math/Color.h"
#include "Math/Vector.h"

#define UE_API REWINDDEBUGGERVLOGRUNTIME_API

namespace UE::RewindDebugger::VLog
{
	/**
	 * Enqueue a world-anchored label into the module's singleton FLabelPool.
	 * Description is memcpy'd inline so its backing storage may go out of scope on return.
	 *
	 * FrustumCullPolicy controls whether the pool's IsInFrustum check (and UE::DebugDraw::Text's GT-side cull) runs for this entry. See DebugDraw::EFrustumCullPolicy.
	 *
	 * Shared pool with the live immediate-render sink: concurrent PIE + replay scrub contend for the same vislog.MaxLabelsPerFrame top-N cap.
	 */
	UE_API void EnqueueLabel(const FVector& WorldLocation, const FColor& Color, FStringView Description, DebugDraw::EFrustumCullPolicy FrustumCullPolicy = DebugDraw::EFrustumCullPolicy::Apply);
}

#undef UE_API

#endif // UE_DEBUG_RENDERING_ENABLED
