// Copyright Epic Games, Inc. All Rights Reserved.

#include "Blueprint/FieldNotifyDataAsset.h"

#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FieldNotifyDataAsset)

void UFieldNotifyDataAsset::FFieldNotificationClassDescriptor::ForEachField(const UClass* Class, TFunctionRef<bool(UE::FieldNotification::FFieldId)> Callback) const
{
	// Expose every Blueprint-visible property as a notifiable field. The bit number
	// is positional and only needs to be stable; matching is by name in the delegate.
	int32 FieldIndex = 0;
	for (TFieldIterator<FProperty> PropertyIt(Class); PropertyIt; ++PropertyIt)
	{
		if (PropertyIt->HasAnyPropertyFlags(CPF_BlueprintVisible))
		{
			if (!Callback(UE::FieldNotification::FFieldId(PropertyIt->GetFName(), FieldIndex)))
			{
				return;
			}
			++FieldIndex;
		}
	}
}

FDelegateHandle UFieldNotifyDataAsset::AddFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FFieldValueChangedDelegate InNewDelegate)
{
	return NotifyDelegates.Add(this, InFieldId, MoveTemp(InNewDelegate));
}

bool UFieldNotifyDataAsset::RemoveFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FDelegateHandle InHandle)
{
	return NotifyDelegates.RemoveFrom(this, InFieldId, InHandle).bRemoved;
}

int32 UFieldNotifyDataAsset::RemoveAllFieldValueChangedDelegates(FDelegateUserObjectConst InUserObject)
{
	return NotifyDelegates.RemoveAll(this, InUserObject).RemoveCount;
}

int32 UFieldNotifyDataAsset::RemoveAllFieldValueChangedDelegates(UE::FieldNotification::FFieldId InFieldId, FDelegateUserObjectConst InUserObject)
{
	return NotifyDelegates.RemoveAll(this, InFieldId, InUserObject).RemoveCount;
}

const UE::FieldNotification::IClassDescriptor& UFieldNotifyDataAsset::GetFieldNotificationDescriptor() const
{
	static FFieldNotificationClassDescriptor Local;
	return Local;
}

void UFieldNotifyDataAsset::BroadcastFieldValueChanged(UE::FieldNotification::FFieldId InFieldId)
{
	NotifyDelegates.Broadcast(this, InFieldId);
}

void UFieldNotifyDataAsset::K2_BroadcastFieldValueChanged(FFieldNotificationId FieldId)
{
	const UE::FieldNotification::FFieldId Field = GetFieldNotificationDescriptor().GetField(GetClass(), FieldId.GetFieldName());
	if (Field.IsValid())
	{
		BroadcastFieldValueChanged(Field);
	}
}

void UFieldNotifyDataAsset::BroadcastAllFieldValuesChanged()
{
	GetFieldNotificationDescriptor().ForEachField(GetClass(), [this](UE::FieldNotification::FFieldId FieldId)
	{
		BroadcastFieldValueChanged(FieldId);
		return true;
	});
}

#if WITH_EDITOR
void UFieldNotifyDataAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// An edit can change any number of dependent properties (subclasses may derive values from
	// the edited one), so broadcast every field so listeners re-read all bindings and any
	// design-time preview refreshes. Editor-only cost.
	BroadcastAllFieldValuesChanged();
}
#endif // WITH_EDITOR
