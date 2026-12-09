// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertySorters/DefaultPropertySorterFactory.h"

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "PropertySorters/NumericSorters.h"
#include "PropertySorters/StringSorters.h"
#include "UObject/EnumProperty.h"
#include "UObject/StrProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DefaultPropertySorterFactory)

void UDefaultPropertySorterFactory::RegisterPropertySorters(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Sorters;

	auto RegisterCallback = [&DataStorageUi]<typename Sorter, typename PropertyType>()
	{
		DataStorageUi.RegisterSorterGeneratorForProperty(PropertyType::StaticClass(),
			[](TWeakObjectPtr<const UScriptStruct> ColumnType, const FProperty& Property)
			{
				return MakeShared<Sorter>(ColumnType, CastField<PropertyType>(&Property));
			});
	};

	auto RegisterNumericCallback = [&DataStorageUi]<typename ValueType, typename PropertyType>()
	{
		DataStorageUi.RegisterSorterGeneratorForProperty(PropertyType::StaticClass(),
			[](TWeakObjectPtr<const UScriptStruct> ColumnType, const FProperty& Property)
			{
				return MakeShared<TNumericSorter<ValueType, PropertyType>>(ColumnType, CastField<PropertyType>(&Property));
			});
	};
	
	// Strings
	RegisterCallback.operator()<FStringSorter, FStrProperty>();
	RegisterCallback.operator()<FTextSorter, FTextProperty>();
	RegisterCallback.operator()<FNameSorter, FNameProperty>();
	
	// Signed number properties
	RegisterNumericCallback.operator()<int64, FInt64Property>();
	RegisterNumericCallback.operator()<int32, FIntProperty>();
	RegisterNumericCallback.operator()<int16, FInt16Property>();
	RegisterNumericCallback.operator()<int8,  FInt8Property>();
	
	// Unsigned number properties
	RegisterNumericCallback.operator()<uint64, FUInt64Property>();
	RegisterNumericCallback.operator()<uint32, FUInt32Property>();
	RegisterNumericCallback.operator()<uint16, FUInt16Property>();
	RegisterNumericCallback.operator()<uint8,  FByteProperty>();

	// Floating point
	RegisterNumericCallback.operator()<float, FFloatProperty>();
	RegisterNumericCallback.operator()<double, FDoubleProperty>();

	// Boolean
	RegisterCallback.operator()<FBooleanSorter, FBoolProperty>();

	// Enums. The enum property carries the offset into the column while its underlying property says how the bytes at that
	// offset should be read, so an unrecognized underlying type yields no sorter rather than a misread value.
	DataStorageUi.RegisterSorterGeneratorForProperty(FEnumProperty::StaticClass(),
		[](TWeakObjectPtr<const UScriptStruct> ColumnType, const FProperty& Property)
			-> TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>
		{
			const FEnumProperty* EnumProperty = CastField<FEnumProperty>(&Property);
			const FNumericProperty* UnderlyingProperty = EnumProperty ? EnumProperty->GetUnderlyingProperty() : nullptr;
			if (UnderlyingProperty)
			{
				const FFieldClass* UnderlyingClass = UnderlyingProperty->GetClass();
				if (UnderlyingClass == FByteProperty::StaticClass())
				{
					return MakeShared<TNumericSorter<uint8, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FInt8Property::StaticClass())
				{
					return MakeShared<TNumericSorter<int8, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FUInt16Property::StaticClass())
				{
					return MakeShared<TNumericSorter<uint16, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FInt16Property::StaticClass())
				{
					return MakeShared<TNumericSorter<int16, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FUInt32Property::StaticClass())
				{
					return MakeShared<TNumericSorter<uint32, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FIntProperty::StaticClass())
				{
					return MakeShared<TNumericSorter<int32, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FUInt64Property::StaticClass())
				{
					return MakeShared<TNumericSorter<uint64, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
				else if (UnderlyingClass == FInt64Property::StaticClass())
				{
					return MakeShared<TNumericSorter<int64, FEnumProperty>>(MoveTemp(ColumnType), EnumProperty);
				}
			}
			return nullptr;
		});
}
