// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ObjectTrace.h"

#define ANIMPARITY_TRACE_ENABLED (OBJECT_TRACE_ENABLED && !(UE_BUILD_SHIPPING || UE_BUILD_TEST))

#if ANIMPARITY_TRACE_ENABLED

class UAnimParityComponent;
class USkeletalMeshComponent;

namespace UE::AnimParity
{

/** The Rewind Debugger turns the AnimParity trace channel on while it records. */
bool IsTraceChannelEnabled();
void SetTraceChannelEnabled(bool bEnabled);

/** Marks one frame of a comparison with both meshes, their LODs and the world's frame counter. */
void TraceFrameMarker(const UAnimParityComponent& InSubject, const USkeletalMeshComponent& InBaselineMesh, const USkeletalMeshComponent& InCandidateMesh);

} // namespace UE::AnimParity

#endif // ANIMPARITY_TRACE_ENABLED
