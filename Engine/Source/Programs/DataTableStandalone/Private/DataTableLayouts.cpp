// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTableLayouts.h"

#include "Engine/Serialization/DataTableSerialization.h"
#include "Modules/ModuleManager.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/ObjectVersion.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectThreadContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataTableLayouts)

IMPLEMENT_MODULE(FDefaultModuleImpl, DataTableStandalone);

namespace UE::DataTableStandalone::Private
{
	// UDataTable::RowStruct.
	static const TCHAR* const RowStructProperty = TEXT("RowStruct");

	// The struct a table names in its RowStruct property, or null.
	static UScriptStruct* FindRowStruct(UObject* Table)
	{
		// The tagged properties of an object whose class this process does not have are those of its instance data object.
		const UObject* Properties = UE::ResolveInstanceDataObject(Table);
		const FObjectPropertyBase* Property = CastField<FObjectPropertyBase>(Properties->GetClass()->FindPropertyByName(RowStructProperty));
		return Property ? Cast<UScriptStruct>(Property->GetObjectPropertyValue_InContainer(Properties)) : nullptr;
	}
}

bool FDataTableDataLayout::Serialize(FArchive& Ar)
{
	using namespace UE::DataTableStandalone::Private;

	if (!FObjectDataLayout::Serialize(Ar))
	{
		return false;
	}

	UScriptStruct* RowStruct = FindRowStruct(GetSerializedExport());
	if (!RowStruct)
	{
		Ar.SetError();
		return false;
	}
	// Tags saved before this version do not name the types inside a container, and a struct
	// built from them has no members for those: such rows are not read.
	if (Ar.UEVer() < EUnrealEngineObjectUE5Version::PROPERTY_TAG_COMPLETE_TYPE_NAME && UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(RowStruct))
	{
		Ar.SetError();
		return false;
	}

	FStructuredArchiveFromArchive StructuredArchive(Ar);
	int32 NumRows = Rows.Num();
	FStructuredArchiveArray RowArray = UE::DataTableSerialization::EnterRows(StructuredArchive.GetSlot(), NumRows);
	if (Ar.IsLoading())
	{
		// A row is at least its name, 8 bytes. Checked before anything allocates for the count.
		if (Ar.IsError() || NumRows < 0 || NumRows > (Ar.TotalSize() - Ar.Tell()) / 8)
		{
			Ar.SetError();
			return false;
		}
		Rows.SetNum(NumRows);
	}

	FUObjectSerializeContext* SerializeContext = FUObjectThreadContext::Get().GetSerializeContext();
	for (FDataTableRowLayout& Row : Rows)
	{
		// A row without a value has no struct to write one as.
		if (!Ar.IsLoading() && !Row.Value.IsValid())
		{
			Ar.SetError();
			return false;
		}

		FStructuredArchiveSlot ValueSlot = UE::DataTableSerialization::EnterRow(RowArray, Row.Name);
		if (Ar.IsLoading())
		{
			// A placeholder struct has no properties to load the tagged values into. A row does
			// not record how long it is.
			UScriptStruct* StructForValue = UE::CreateInstanceDataObjectStructForValue(Ar, RowStruct, {});
			if (Ar.IsError())
			{
				return false;
			}
			Row.Value.InitializeAs(StructForValue ? StructForValue : RowStruct);
		}

		UScriptStruct* ValueStruct = const_cast<UScriptStruct*>(Row.Value.GetScriptStruct());
		// A temporary struct built at load records which of its members the value held, as the
		// value of an instanced struct does in FInstancedStruct::Serialize.
		const bool bBuiltFromTags = UE::FindInstanceDataObjectStructPlaceholder(ValueStruct) != ValueStruct;
		TGuardValue<bool> TrackInitializedProperties(SerializeContext->bTrackInitializedProperties, bBuiltFromTags || SerializeContext->bTrackInitializedProperties);
		TGuardValue<bool> ImpersonateProperties(SerializeContext->bImpersonateProperties, bBuiltFromTags || SerializeContext->bImpersonateProperties);
		UE::DataTableSerialization::SerializeRowValue(ValueSlot, ValueStruct, Row.Value.GetMutableMemory());
		if (Ar.IsError())
		{
			return false;
		}
	}
	return true;
}

TConstArrayView<UE::FNativeLayoutDeclaration> UE::DataTableStandalone::GetExportDataLayouts()
{
	using UE::FNativeLayoutDeclaration;
	static const FNativeLayoutDeclaration Declarations[] =
	{
		// A table, and what derives from one, has the struct of its rows in UDataTable::RowStruct.
		FNativeLayoutDeclaration::ExportsWith(FDataTableDataLayout::StaticStruct(), UE::DataTableStandalone::Private::RowStructProperty),
	};
	return Declarations;
}
