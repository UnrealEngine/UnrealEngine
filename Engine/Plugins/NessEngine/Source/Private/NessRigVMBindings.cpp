// Copyright Epic Games, Inc. All Rights Reserved.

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
