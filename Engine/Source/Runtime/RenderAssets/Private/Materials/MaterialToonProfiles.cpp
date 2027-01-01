// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialToonProfiles.h"

#include "Engine/ToonProfile.h"
#include "Materials/MaterialInterfaceExtension.h"
#include "Materials/MaterialParameters.h"
#include "Templates/Casts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialToonProfiles)

TConstArrayView<FDefaultToonProfileEntry> FMaterialInterfaceEffectiveToonProfiles::GetResolvedProfiles() const
{
	checkSlow(IsInGameThread());
	if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(&GetOwner()))
	{
		return Instance->GetPartial<FMaterialInstanceToonProfiles>().MaterialInstanceToonProfiles;
	}
	return ToonProfiles;
}

void FMaterialInstanceToonProfiles::UpdateFromParent()
{
	const UMaterialInstance& Instance = GetOwner();
	MaterialInstanceToonProfiles.Empty();
	if (Instance.Parent)
	{
		// The parent's entries, each with this instance's parameter of that name applied.
		const TConstArrayView<FDefaultToonProfileEntry> ParentEntries = Instance.Parent->GetPartial<FMaterialInterfaceEffectiveToonProfiles>().GetResolvedProfiles();
		MaterialInstanceToonProfiles.Reserve(ParentEntries.Num());
		for (const FDefaultToonProfileEntry& ParentEntry : ParentEntries)
		{
			FDefaultToonProfileEntry& NewEntry = MaterialInstanceToonProfiles.Add_GetRef(ParentEntry);

			FMaterialParameterMetadata Override;
			if (Instance.GetParameterValue(EMaterialParameterType::ToonProfile, FHashedMaterialParameterInfo(ParentEntry.ParameterName), Override,
					EMaterialGetParameterValueFlags::CheckInstanceOverrides | EMaterialGetParameterValueFlags::CheckNonOverrides)
				&& Override.Value.ToonProfile != nullptr)
			{
				NewEntry.ToonProfile = Override.Value.ToonProfile;
			}
		}
	}
}

void FMaterialInterfaceExtension::PropagateInstanceToonProfiles()
{
	if (UMaterialInstance* Instance = Cast<UMaterialInstance>(&GetOwner()))
	{
		Instance->GetPartial<FMaterialInstanceToonProfiles>().UpdateFromParent();
	}
}
