// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityOriginCustomization.h"

#include "DetailWidgetRow.h"
#include "IPropertyUtilities.h"
#include "Origin.h"
#include "TransformEntityComponent.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "EntityOriginCustomization"

TSharedRef<IPropertyTypeCustomization> FEntityOriginCustomization::MakeInstance()
{
	TSharedRef<FEntityOriginCustomization> Instance = MakeShared<FEntityOriginCustomization>();
	Instance.Get().AllowSelfReferencing(false);
	return Instance;
}

void FEntityOriginCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	static FName UEVerseOriginEntityName = Verse::Names::VersePropToUEFName(TEXT("Entity"));
	if (TSharedPtr<IPropertyHandle> OriginEntityPropertyHandle = PropertyHandle->GetChildHandle(UEVerseOriginEntityName))
	{
		FEntityReferenceCustomization::CustomizeHeader(OriginEntityPropertyHandle.ToSharedRef(), HeaderRow, CustomizationUtils);
	}
}

bool FEntityOriginCustomization::IsEntityInteractableWithReason(const verse::entity* InEntity, FText& OutReason) const
{
	bool bResult = FEntityReferenceCustomization::IsEntityInteractableWithReason(InEntity, OutReason);
	if (bResult)
	{
		// Filter out options that would create a circular dependency, if applicable.
		if (verse::transform_component* Transform = Cast<verse::transform_component>(GetOwningComponentFromHandle()))
		{
			if (Transform->IsOriginForEntity(InEntity, verse::transform_component::EIncludeParents::Yes))
			{
				OutReason = FText(LOCTEXT("CannotCreateCircularReference",
					"Entity reference property cannot create a reference that points back to itself."));
				return false;
			}
		}
	}
	return bResult;
}

#undef LOCTEXT_NAMESPACE
