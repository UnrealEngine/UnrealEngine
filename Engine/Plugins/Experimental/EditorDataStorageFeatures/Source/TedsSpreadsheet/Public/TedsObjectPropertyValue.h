// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "TedsPinnedPropertyColumns.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSSPREADSHEET_API

class UObject;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;

	struct FTedsObjectPropertyValue
	{
		static UE_API UObject* ResolveSourceObject(const FTedsGetPropertySources& GetPropertySources,
			const ICoreProvider& DataStorage, RowHandle Row, FName SourceToken);
		
		static UE_API FString GetText(UObject* Object, const TArray<FName>& PropertyPath);
		// Same as GetText, but using the property's authored (un-mangled) names in a struct's exported text
		// instead of its internal ones, e.g. a Verse field's clean name rather than its "__verse_0x<hash>_" form.
		// Display only: the authored names this produces can't be parsed back by SetText's ImportText_Direct, so
		// never feed this into SetText - use it only where the text is never written back (tooltips, read-only
		// summaries), not for a cell's own displayed/edited text, which has to stay round-trip safe.
		static UE_API FString GetDisplayText(UObject* Object, const TArray<FName>& PropertyPath);
		static UE_API const FProperty* GetLeafProperty(UObject* Object, const TArray<FName>& PropertyPath);
		// The resolved property for each element of PropertyPath, from the source object down to the leaf
		static UE_API void GetPropertyChain(UObject* Object, const TArray<FName>& PropertyPath, TArray<const FProperty*>& OutProperties);
		
		static UE_API bool IsReadOnly(UObject* Object, const TArray<FName>& PropertyPath);
		// Whether a leaf property's edit flags allow it to be read/written as plain text (has CPF_Edit, no
		// CPF_EditConst, not a fixed-size array). Any property type is allowed through: GetText/SetText round-trip
		// via ExportTextItem_Direct/ImportText_Direct, which works generically for structs/arrays/sets/maps/object
		// references too, same as clipboard copy-paste of a property. Dedicated widgets for these types can later
		// register against the same "PropertyEditor"/"Cell" purpose FTedsObjectPropertyCellWidgetConstructor already
		// checks before falling back to plain text.
		static UE_API bool IsLeafTextEditable(const FProperty* Property);
		// Whether the property's own edit flags or CanEditChange forbid editing
		static UE_API bool IsEditingBlocked(UObject* Object, const TArray<FName>& PropertyPath);
		
		static UE_API bool SetText(UObject* Object, const TArray<FName>& PropertyPath, const FString& NewValue,
			const FTedsIsStructFieldWritable& IsFieldWritable = {});

		static UE_API FString GetTextForRow(const FTedsGetPropertySources& GetPropertySources,
			const ICoreProvider& DataStorage, RowHandle Row, FName SourceToken, const TArray<FName>& PropertyPath);
		static UE_API bool SetTextForRow(const FTedsGetPropertySources& GetPropertySources, ICoreProvider& DataStorage,
			RowHandle Row, FName SourceToken, const TArray<FName>& PropertyPath, const FString& NewValue,
			const FTedsIsStructFieldWritable& IsFieldWritable = {});
	};
}

#undef UE_API
