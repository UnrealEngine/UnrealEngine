// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedSkinnedMeshComponentDetails.h"

#include "Components/InstancedSkinnedMeshComponent.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "InstancedMeshInstanceDataSource.h"
#include "PropertyHandle.h"
#include "Templates/Casts.h"

TSharedRef<IDetailCustomization> FInstancedSkinnedMeshComponentDetails::MakeInstance()
{
	return MakeShareable(new FInstancedSkinnedMeshComponentDetails);
}

void FInstancedSkinnedMeshComponentDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
	if (ObjectsBeingCustomized.Num() != 1)
	{
		return;
	}

	UInstancedSkinnedMeshComponent* Component = Cast<UInstancedSkinnedMeshComponent>(ObjectsBeingCustomized[0].Get());
	if (!ensure(Component))
	{
		return;
	}

	// The instance array is protected, so it is looked up by name. Only used once it is too large for a row per instance.
	TSharedPtr<IPropertyHandle> InstanceDataProperty = DetailBuilder.GetProperty(TEXT("InstanceData"));
	if (IDetailPropertyRow* InstanceDataRow = DetailBuilder.EditDefaultProperty(InstanceDataProperty))
	{
		InstanceDataRow->VirtualArrayDataSource(MakeShared<FInstancedSkinnedMeshInstanceDataSource>(Component));
	}
}
