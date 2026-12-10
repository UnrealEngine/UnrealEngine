// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReflectedArrayDataSource.h"

#include "PropertyNode.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "ReflectedArrayDataSource"

namespace UE::PropertyEditor::Private
{
	const FName ReflectedArrayValueColumnId("Value");
}

FReflectedArrayDataSource::FReflectedArrayDataSource(const TSharedRef<FPropertyNode>& InArrayNode)
	: ArrayNode(InArrayNode)
{
	const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InArrayNode->GetProperty());
	const FStructProperty* ElementStructProperty = ArrayProperty ? CastField<FStructProperty>(ArrayProperty->Inner) : nullptr;
	if (ElementStructProperty == nullptr)
	{
		return;
	}

	for (TFieldIterator<FProperty> MemberIt(ElementStructProperty->Struct); MemberIt; ++MemberIt)
	{
		if (MemberIt->HasAnyPropertyFlags(CPF_Edit))
		{
			MemberProperties.Emplace(*MemberIt);
		}
	}
}

int32 FReflectedArrayDataSource::GetNumRows() const
{
	const TSharedPtr<FPropertyNode> ArrayNodePin = ArrayNode.Pin();
	return ArrayNodePin.IsValid() ? ArrayNodePin->GetNumContainerElements() : 0;
}

void FReflectedArrayDataSource::GetColumns(TArray<FVirtualArrayColumn>& OutColumns) const
{
	if (MemberProperties.IsEmpty())
	{
		OutColumns.Add({ UE::PropertyEditor::Private::ReflectedArrayValueColumnId, LOCTEXT("ValueColumn", "Value") });
		return;
	}

	for (const TFieldPath<FProperty>& MemberProperty : MemberProperties)
	{
		if (const FProperty* Member = MemberProperty.Get())
		{
			OutColumns.Add({ Member->GetFName(), Member->GetDisplayNameText() });
		}
	}
}

FText FReflectedArrayDataSource::GetCellText(int32 RowIndex, FName ColumnId) const
{
	return FText::FromString(ExportCellText(RowIndex, ColumnId));
}

FString FReflectedArrayDataSource::GetCellCopyText(int32 RowIndex, FName ColumnId) const
{
	return ExportCellText(RowIndex, ColumnId);
}

const uint8* FReflectedArrayDataSource::GetElementData(int32 RowIndex, const FArrayProperty*& OutArrayProperty) const
{
	const TSharedPtr<FPropertyNode> ArrayNodePin = ArrayNode.Pin();
	const FArrayProperty* ArrayProperty = ArrayNodePin.IsValid() ? CastField<FArrayProperty>(ArrayNodePin->GetProperty()) : nullptr;
	if (ArrayProperty == nullptr)
	{
		return nullptr;
	}

	OutArrayProperty = ArrayProperty;

	// Resolved on every read because the array can be reallocated at any time while the panel is open.
	FReadAddressList ReadAddresses;
	if (!ArrayNodePin->GetReadAddress(ReadAddresses))
	{
		return nullptr;
	}

	const uint8* ArrayData = ReadAddresses.GetAddress(0);
	if (ArrayData == nullptr)
	{
		return nullptr;
	}

	FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayData);
	return ArrayHelper.IsValidIndex(RowIndex) ? ArrayHelper.GetRawPtr(RowIndex) : nullptr;
}

FString FReflectedArrayDataSource::ExportCellText(int32 RowIndex, FName ColumnId) const
{
	const FArrayProperty* ArrayProperty = nullptr;
	const uint8* ElementData = GetElementData(RowIndex, ArrayProperty);
	if (ElementData == nullptr)
	{
		return FString();
	}

	// ExportText_Direct is a delta export that writes nothing for values matching a null default, such as 0 or false,
	// so cells use the item export, which always writes the value.
	FString CellText;

	if (MemberProperties.IsEmpty())
	{
		ArrayProperty->Inner->ExportTextItem_Direct(CellText, ElementData, nullptr, nullptr, PPF_PropertyWindow);
		return CellText;
	}

	for (const TFieldPath<FProperty>& MemberProperty : MemberProperties)
	{
		const FProperty* Member = MemberProperty.Get();
		if (Member && Member->GetFName() == ColumnId)
		{
			Member->ExportTextItem_Direct(CellText, Member->ContainerPtrToValuePtr<void>(ElementData), nullptr, nullptr, PPF_PropertyWindow);
			break;
		}
	}

	return CellText;
}

#undef LOCTEXT_NAMESPACE
