// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterface/PropertyInterface.h"
#include "VerseAssetsModule.h"

#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PropertyInterface)

void UPropertyInterface::FFieldNotificationClassDescriptor::ForEachField(const UClass* Class, TFunctionRef<bool(::UE::FieldNotification::FFieldId FieldId)> Callback) const
{
	if (const UBlueprintGeneratedClass* ViewModelBPClass = Cast<const UBlueprintGeneratedClass>(Class))
	{
		ViewModelBPClass->ForEachFieldNotify(Callback, true);
	}
}

FDelegateHandle UPropertyInterface::AddFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FFieldValueChangedDelegate InNewDelegate)
{
	return (InFieldId.IsValid()) ? Delegates.Add(this, InFieldId, MoveTemp(InNewDelegate)) : FDelegateHandle();
}

bool UPropertyInterface::RemoveFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FDelegateHandle InHandle)
{
	if (InFieldId.IsValid() && InHandle.IsValid())
	{
		return Delegates.RemoveFrom(this, InFieldId, InHandle).bRemoved;
	}
	return false;
}

int32 UPropertyInterface::RemoveAllFieldValueChangedDelegates(FDelegateUserObjectConst InUserObject)
{
	if (InUserObject)
	{
		return Delegates.RemoveAll(this, InUserObject).RemoveCount;
	}
	return false;
}

int32 UPropertyInterface::RemoveAllFieldValueChangedDelegates(UE::FieldNotification::FFieldId InFieldId, FDelegateUserObjectConst InUserObject)
{
	if (InFieldId.IsValid() && InUserObject)
	{
		return Delegates.RemoveAll(this, InFieldId, InUserObject).RemoveCount;
	}
	return false;
}

const UE::FieldNotification::IClassDescriptor& UPropertyInterface::GetFieldNotificationDescriptor() const
{
	static FFieldNotificationClassDescriptor Local;
	return Local;
}

void UPropertyInterface::BroadcastFieldValueChanged(UE::FieldNotification::FFieldId InFieldId)
{
	if (InFieldId.IsValid())
	{
		Delegates.Broadcast(this, InFieldId);
	}
}

FLazyName UPropertyInterfaceGeneratedClass::PropertyInterfaceVariableAssetRegistryTag = "EditableVariables";
const FName UPropertyInterfaceGeneratedClass::MD_HasDefaultValue = "ParameterCollection_HasDefaultValue";
const FName UPropertyInterfaceGeneratedClass::MD_IsSubscribable = "ParameterCollection_IsSubscribable";

UObject::FAssetRegistryTag UPropertyInterfaceGeneratedClass::GetPropertiesAssetRegistryTag() const
{
	const FName NAME_Tooltip = "Tooltip";

	TArray<FPropertyInterface_VariableTag> NewTagVariables;
	for (TFieldIterator<FProperty> PropertyIt(this); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		FPropertyInterface_VariableTag NewTagVariable;
		NewTagVariable.Name = Property->GetFName();
#if WITH_EDITORONLY_DATA
		NewTagVariable.Description = Property->GetMetaData(NAME_Tooltip);
		NewTagVariable.bIsSubscribable = Property->GetBoolMetaData(MD_IsSubscribable);
		NewTagVariable.bDefaultValueSet = Property->HasMetaData(MD_HasDefaultValue);
		if (NewTagVariable.bDefaultValueSet)
		{
			const FString& HasDefaultValue = Property->GetMetaData(MD_HasDefaultValue);
			NewTagVariable.bDefaultValueSet = (HasDefaultValue.Len() == 0 || HasDefaultValue == "true");
		}
#endif

		{
			const FProperty* ExportProperty = Property;
			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ExportProperty))
			{
				ExportProperty = ArrayProperty->Inner;
				NewTagVariable.bIsArray = true;
			}

			if (CastField<FInt64Property>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Integer;
			}
			else if (CastField<FDoubleProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Floating;
			}
			else if (CastField<FBoolProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Boolean;
			}
			else if (CastField<FStrProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::String;
			}
			else if (CastField<FTextProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Message;
				NewTagVariable.bDefaultValueSet = false;
			}
			else if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Asset;
				NewTagVariable.TypeUE5Class = SoftObjectProperty->PropertyClass->GetPathName();
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Structure;
				NewTagVariable.TypeUE5Class = StructProperty->Struct->GetPathName();
			}
			else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(ExportProperty))
			{
				NewTagVariable.Type = EPropertyInterface_VariableType::Object;
				NewTagVariable.TypeUE5Class = ObjectProperty->PropertyClass->GetPathName();
			}
			else
			{
				UE_LOGF(LogVerseAssets, Error, "The type %ls is not recognized.", *Property->GetCPPType());
				continue;
			}
		}

		if (NewTagVariable.bDefaultValueSet)
		{
			UObject* Container = GetDefaultObject(false);
			Property->ExportTextItem_InContainer(NewTagVariable.DefaultValue, Container, nullptr, Container, 0);

			if (NewTagVariable.DefaultValue.IsEmpty() && NewTagVariable.Type != EPropertyInterface_VariableType::String) //It's valid for the string type to be empty.
			{
				NewTagVariable.bDefaultValueSet = false;
			}
			if (NewTagVariable.DefaultValue == TEXT("None") &&
				(NewTagVariable.Type == EPropertyInterface_VariableType::Asset || NewTagVariable.Type == EPropertyInterface_VariableType::Object)
				)
			{
				NewTagVariable.bDefaultValueSet = false;
			}
		}

		NewTagVariables.Add(MoveTemp(NewTagVariable));
	}

	TStringBuilder<512> Builder;
	for (FPropertyInterface_VariableTag& Tag : NewTagVariables)
	{
		FString Value;
		FPropertyInterface_VariableTag::StaticStruct()->ExportText(Value, &Tag, &Tag, nullptr, 0, nullptr);
		Builder << Value;
	}
	return FAssetRegistryTag(PropertyInterfaceVariableAssetRegistryTag.Resolve(), Builder.ToString(), FAssetRegistryTag::TT_Hidden);
}

void UPropertyInterfaceGeneratedClass::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);
	Context.AddTag(GetPropertiesAssetRegistryTag());
}
