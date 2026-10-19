// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstancedStaticMeshComponentDetails.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "InstancedMeshInstanceDataSource.h"
#include "PropertyHandle.h"
#include "Templates/Casts.h"

TSharedRef<IDetailCustomization> FInstancedStaticMeshComponentDetails::MakeInstance()
{
	return MakeShareable(new FInstancedStaticMeshComponentDetails);
}

void FInstancedStaticMeshComponentDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);

	TSharedPtr<IPropertyHandle> PerInstanceSMDataProperty = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UInstancedStaticMeshComponent, PerInstanceSMData));
	TSharedPtr<IPropertyHandle> PerInstanceSMCustomDataProperty = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UInstancedStaticMeshComponent, PerInstanceSMCustomData));
	if (ObjectsBeingCustomized.Num() != 1)
	{
		PerInstanceSMDataProperty->MarkHiddenByCustomization();
		PerInstanceSMCustomDataProperty->MarkHiddenByCustomization();
		return;
	}

	UInstancedStaticMeshComponent* Component = Cast<UInstancedStaticMeshComponent>(ObjectsBeingCustomized[0].Get());
	if (!ensure(Component))
	{
		return;
	}

	// Only used once the instance array is too large for a row per instance.
	if (IDetailPropertyRow* PerInstanceSMDataRow = DetailBuilder.EditDefaultProperty(PerInstanceSMDataProperty))
	{
		PerInstanceSMDataRow->VirtualArrayDataSource(MakeShared<FInstancedStaticMeshInstanceDataSource>(Component));
	}
}
