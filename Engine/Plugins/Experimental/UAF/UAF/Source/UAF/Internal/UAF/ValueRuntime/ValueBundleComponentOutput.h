// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Misc/NotNull.h"

class USkeletalMeshComponent;
struct FUAFValueBundle;

namespace UE::UAF
{

// Sets the bundle to a virtual one that reads a legacy skeletal mesh component's evaluated pose, so an Animation
// Blueprint can act as a pose source for a UAF system. The component is held weakly and read on demand, so it must
// be evaluated earlier in the frame than whatever consumes the bundle.
// Internal on purpose: a bridge helper (UE-391671) while legacy actor components and UAF coexist. It is not part
// of the value runtime's supported API.
UE_EXPERIMENTAL(5.8, "SetValueBundleAsComponentOutput is a temporary legacy-actor bridge helper. It may change or be removed without deprecation.")
UAF_API void SetValueBundleAsComponentOutput(FUAFValueBundle& InOutBundle, TNotNull<USkeletalMeshComponent*> InSkeletalMeshComponent);

}
