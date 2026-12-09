// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindUE.h"
#include "RigVMCore/RigVMPropertyBag.h"

// No persistent members of its own, just rebuilds the transient linked-property cache once the FInstancedPropertyBag super is loaded
struct FRigVMPropertyBagSerializer
{
UE_NESS_BEGIN_MEMBERS(FRigVMPropertyBag)
UE_NESS_END_MEMBERS()

	UE_NESS_FINISH_LOAD(FLoadScope& Op) { Op.Dst.Refresh(); }
};
UE_NESS_BIND_EXTRA(FRigVMPropertyBagSerializer);
