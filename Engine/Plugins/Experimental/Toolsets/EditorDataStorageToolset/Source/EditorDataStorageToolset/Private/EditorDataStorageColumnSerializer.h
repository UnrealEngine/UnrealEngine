// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "UObject/WeakObjectPtr.h"

class UScriptStruct;

namespace UE::Editor::DataStorage::Toolset
{
	// 3-tier JSON serializer for TEDS column data, ported from the legacy
	// TedsHttpDebugServer module without behavior change.
	//   Tier 0 (tags): null. Presence in the row is the data.
	//   Tier 1 (UStructToJsonObject): Standard UE reflection. Adds _warnings for
	//          delegates and weak refs.
	//   Tier 2 (ExportTextItem): Per-property text export fallback.
	//   Tier 3 (Type info only): _typePath, _size, _note for opaque columns.
	class FEditorDataStorageColumnSerializer
	{
	public:
		TSharedPtr<FJsonValue> SerializeColumn(const UScriptStruct* ColumnType, const void* ColumnData);
		const UScriptStruct* ResolveColumnType(const FString& TypePath);

	private:
		TSharedPtr<FJsonValue> SerializeTier1(const UScriptStruct* ColumnType, const void* ColumnData);
		TSharedPtr<FJsonValue> SerializeTier2(const UScriptStruct* ColumnType, const void* ColumnData);
		TSharedPtr<FJsonValue> SerializeTier3(const UScriptStruct* ColumnType);

		TMap<FString, TWeakObjectPtr<const UScriptStruct>> TypeCache;
	};
} // namespace UE::Editor::DataStorage::Toolset

#endif // !UE_BUILD_SHIPPING
