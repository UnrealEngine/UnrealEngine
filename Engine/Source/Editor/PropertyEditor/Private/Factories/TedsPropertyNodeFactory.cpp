// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsPropertyNodeFactory.h"

#include "DataStorage/Queries/Conditions.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "PropertyEditorUtils.h"
#include "UObject/EnumProperty.h"
#include "UObject/PropertyOptional.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"
#include "UObject/VerseClassProperty.h"
#include "UserInterface/PropertyEditor/TedsBoolPropertyWidget.h"
#include "UserInterface/PropertyEditor/TedsOptionalPropertyWidget.h"
#include "VerseVM/VVMVerseClass.h"

#define LOCTEXT_NAMESPACE "PropertyEditorFactory"

void UTedsPropertyEditorFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	
	// Register a base table for all property node rows
	TableHandle BasePropertyTable = DataStorage.RegisterTable<FPropertyNameColumn>(FName("BasePropertyTable"));
	
	// Register individual tables for supported each property type
	{
		DataStorage.RegisterTable(TEXT("BoolPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("NumericPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("EnumPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("ObjectPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("StructPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("ArrayPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("TextPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("OptionalPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
	}
}

void UTedsPropertyEditorFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	Super::RegisterQueries(DataStorage);
}

void UTedsPropertyEditorFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	
	const IUiProvider::FPurposeInfo PropertyEditorPurpose = IUiProvider::FPurposeInfo(
		"PropertyEditor", "Cell", NAME_None,
		IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("PropertyEditorPurpose", "Widgets that are meant to be displayed in the property editor/details panel."));

	DataStorageUi.RegisterWidgetPurpose(PropertyEditorPurpose);
	
	const IUiProvider::FPurposeInfo PropertyEditorInlinePurpose = IUiProvider::FPurposeInfo(
		"PropertyEditor", "Cell", "Inline",
		IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("PropertyEditorInlinePurpose", "Widgets that are meant to be displayed as an inline version of a property editor widget. Avoid "
			"registering widgets here that wouldn't display correctly in a contained single cell format (ex: a Spreadsheet cell)"),
		PropertyEditorPurpose.GeneratePurposeID());

	DataStorageUi.RegisterWidgetPurpose(PropertyEditorInlinePurpose);

	const IUiProvider::FPurposeInfo ValuePickerPurpose = IUiProvider::FPurposeInfo(
		"PropertyEditor", "ValuePicker", NAME_None,
		IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("ValuePickerPurpose", "Picker styles widgets used to pick a default value for optional properties that cannot"
			"be set to a value without picking a valid value (e.g object references)"));

	DataStorageUi.RegisterWidgetPurpose(ValuePickerPurpose);
}

void UTedsPropertyEditorFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (const UScriptStruct* OptionalTableTag = DataStorage.GetTableInfo(FName("OptionalPropertyTable")).IdTag)
	{
		// TODO: TEDS UI currently does not have a "priority match" system, so the property editor flow uses longest match. Since we want optional
		// widgets to always take priority over any underlying property widget for now we register it against the OptionalTag && FPropertyNameColumn. 
		// But this isn't foolproof since someone could make a widget that matches with more columns.
		DataStorageUi.RegisterWidgetFactory<FTedsOptionalPropertyWidgetConstructor>(
			DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID()),
			TColumn(OptionalTableTag) && TColumn<FPropertyNameColumn>());
	}
	if (const UScriptStruct* BoolPropertyTag = DataStorage.GetTableInfo(TEXT("BoolPropertyTable")).IdTag)
	{
		// Currently turned to 'inline' so it only affects the spreadsheet
		DataStorageUi.RegisterWidgetFactory<FTedsBoolPropertyWidgetConstructor>(
			DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", "Inline").GeneratePurposeID()),
			Queries::TColumn<void>(BoolPropertyTag));
	}
}

UE::Editor::DataStorage::RowHandle UTedsPropertyEditorFactory::AddRowForProperty(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	const FProperty& Property) const
{
	using namespace UE::Editor::DataStorage;

	TableHandle PropertyTable = DataStorage.FindTable(GetPropertyTableName(Property));
	if (!DataStorage.IsTableValid(PropertyTable))
	{
		return InvalidRowHandle;
	}

	// Add the row directly to the right table and set the column values to minimize archetype moves
	RowHandle PropertyRow = DataStorage.AddRow(PropertyTable, [&DataStorage, &Property](RowHandle PropertyRow)
		{
			DataStorage.GetColumn<FPropertyNameColumn>(PropertyRow)->PropertyName = Property.GetFName();
		});

	// Batch the optional columns into a single change, so the row moves once and the observers of these columns all run on the final composition
	{
		Queries::FBuilderScope Scope = DataStorage.CreateBuilderScope(PropertyRow);

		if (UVerseClass* VerseClass = GetPropertyVerseClass(Property))
		{
			DataStorage.ChangeColumns(Scope).AddData(FPropertyVerseClassColumn{.VerseClass = VerseClass}).Commit();
		}

		if (const UClass* DeclaredClass = GetPropertyDeclaredClass(Property); DeclaredClass && HasVerseAssetType(DataStorage, *DeclaredClass))
		{
			DataStorage.ChangeColumns(Scope).AddData(FPropertyVerseAssetColumn{.BaseClass = DeclaredClass}).Commit();
		}

		// A Verse subtype holds a class rather than an object, so it gets the Verse class value widgets instead of the object ones
		if (const FVerseClassProperty* VerseClassProperty = CastField<FVerseClassProperty>(&Property))
		{
			DataStorage.ChangeColumns(Scope).AddData(FPropertyVerseClassValueColumn{.BaseClass = PropertyEditorUtils::GetClassPropertyBaseClass(*VerseClassProperty)}).Commit();
		}
	}

	return PropertyRow;
}

FName UTedsPropertyEditorFactory::GetPropertyTableName(const FProperty& Property)
{
	if (Property.IsA<FBoolProperty>())
	{
		return TEXT("BoolPropertyTable");
	}
	else if (Property.IsA<FNumericProperty>())
	{
		return TEXT("NumericPropertyTable");
	}
	else if (Property.IsA<FEnumProperty>())
	{
		return TEXT("EnumPropertyTable");
	}
	else if (Property.IsA<FObjectPropertyBase>())
	{
		return TEXT("ObjectPropertyTable");
	}
	else if (Property.IsA<FStructProperty>())
	{
		return TEXT("StructPropertyTable");
	}
	else if (Property.IsA<FArrayProperty>())
	{
		return TEXT("ArrayPropertyTable");
	}
	else if (Property.IsA<FTextProperty>())
	{
		return TEXT("TextPropertyTable");
	}
	else if (Property.IsA<FOptionalProperty>())
	{
		return TEXT("OptionalPropertyTable");
	}
	return NAME_None;
}

UVerseClass* UTedsPropertyEditorFactory::GetPropertyVerseClass(const FProperty& Property)
{
	if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&Property))
	{
		// PropertyClass is the UClass of the referenced object. A Verse-authored class is a
		// UVerseClass *instance*; walk the chain so native subclasses of Verse classes also match
		// (mirrors what FVerseClassProperty::GetVerseClass does internally).
		for (UClass* Class = ObjectProperty->PropertyClass; Class; Class = Class->GetSuperClass())
		{
			if (UVerseClass* VerseClass = Cast<UVerseClass>(Class))
			{
				return VerseClass;
			}
		}

		// A Verse interface can't be expressed through PropertyClass, so it's stored as UObject with the interface recorded in metadata
		if (ObjectProperty->PropertyClass == UObject::StaticClass())
		{
			static const FName NAME_ObjectMustImplement("ObjectMustImplement");
			if (const FProperty* OwnerProperty = ObjectProperty->GetOwnerProperty())
			{
				return Cast<UVerseClass>(OwnerProperty->GetClassMetaData(NAME_ObjectMustImplement));
			}
		}
	}

	return nullptr;
}

const UClass* UTedsPropertyEditorFactory::GetPropertyDeclaredClass(const FProperty& Property)
{
	const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&Property);
	if (!ObjectProperty)
	{
		return nullptr;
	}

	if (ObjectProperty->PropertyClass != UObject::StaticClass())
	{
		return ObjectProperty->PropertyClass;
	}

	static const FName NAME_ObjectMustImplement("ObjectMustImplement");
	return ObjectProperty->GetOwnerProperty()->GetClassMetaData(NAME_ObjectMustImplement);
}

// A Verse asset class wraps the Content Browser assets of its asset class whether Verse declares them or not; without an asset class it has none to pick.
static bool IsVerseAssetClass(const UClass* Class)
{
	static const FName AssetForEditorName = "AssetForEditor";
	static const FName VerseAssetPtrClassName = "VerseAssetPtr";
	static const FName AssetClassName = "AssetClass";
	static const FName VerseAssetClassName = "VerseAsset";
	const FSoftObjectProperty* AssetProperty = Class ? FindFProperty<FSoftObjectProperty>(Class, AssetForEditorName) : nullptr;
	const UClass* AssetPropertyOwner = AssetProperty ? AssetProperty->GetOwnerClass() : nullptr;
	if (!AssetPropertyOwner || AssetPropertyOwner->GetFName() != VerseAssetPtrClassName)
	{
		return false;
	}

	const FObjectPropertyBase* AssetClassProperty = FindFProperty<FObjectPropertyBase>(Class, AssetClassName);
	const UClass* AssetClassOwner = AssetClassProperty ? AssetClassProperty->GetOwnerClass() : nullptr;
	const UObject* DefaultObject = Class->GetDefaultObject();
	return AssetClassOwner && AssetClassOwner->GetFName() == VerseAssetClassName && DefaultObject
		&& AssetClassProperty->GetObjectPropertyValue_InContainer(DefaultObject) != nullptr;
}

bool UTedsPropertyEditorFactory::HasVerseAssetType(const UE::Editor::DataStorage::ICoreProvider& Storage, const UClass& TypeClass)
{
	using namespace UE::Editor::DataStorage;

	if (IsVerseAssetClass(&TypeClass))
	{
		return true;
	}

	// Only an interface can have Verse asset classes below it when it isn't one itself.
	if (!TypeClass.HasAnyClassFlags(CLASS_Interface))
	{
		return false;
	}

	const RowHandle TypeRow = Storage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(&TypeClass));
	const RelationTypeHandle TypeRelation = Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);
	if (!Storage.IsRowAvailable(TypeRow) || !Storage.IsValidRelationType(TypeRelation))
	{
		return false;
	}

	bool bHasAssetDescendant = false;
	Storage.TraverseDescendants(TypeRelation, TypeRow, [&Storage, &bHasAssetDescendant](RowHandle Descendant, RowHandle, int32)
		{
			if (!bHasAssetDescendant)
			{
				const FTypedElementClassTypeInfoColumn* ClassColumn = Storage.GetColumn<FTypedElementClassTypeInfoColumn>(Descendant);
				bHasAssetDescendant = ClassColumn && IsVerseAssetClass(ClassColumn->TypeInfo.Get());
			}
		});
	return bHasAssetDescendant;
}

#undef LOCTEXT_NAMESPACE