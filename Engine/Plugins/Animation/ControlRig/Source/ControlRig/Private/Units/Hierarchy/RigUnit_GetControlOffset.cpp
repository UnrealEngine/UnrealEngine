// Copyright Epic Games, Inc. All Rights Reserved.

#include "Units/Hierarchy/RigUnit_GetControlOffset.h"
#include "Units/RigUnitContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_GetControlOffset)

FRigUnit_GetControlOffset_Execute()
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_RIGUNIT()

	if (URigHierarchy* Hierarchy = ExecuteContext.Hierarchy)
	{
		if (!CachedIndex.UpdateCache(FRigElementKey(Control, ERigElementType::Control), Hierarchy))
		{
			UE_CONTROLRIG_RIGUNIT_REPORT_WARNING(TEXT("Control '%s' is not valid."), *Control.ToString());
		}
		else
		{
			switch (Space)
			{
				case ERigVMTransformSpace::GlobalSpace:
				{
					OffsetTransform = Hierarchy->GetInitialGlobalTransform(CachedIndex);
					break;
				}
				case ERigVMTransformSpace::LocalSpace:
				{
					OffsetTransform = Hierarchy->GetInitialLocalTransform(CachedIndex);
					break;
				}
				default:
				{
					break;
				}
			}
		}
	}
}