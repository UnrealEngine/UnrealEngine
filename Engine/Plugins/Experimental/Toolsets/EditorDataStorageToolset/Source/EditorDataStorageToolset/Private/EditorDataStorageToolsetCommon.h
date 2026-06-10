// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FJsonValue;
class UScriptStruct;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class IUiProvider;

	namespace Queries
	{
		class FConditions;
	}
}

namespace UE::Editor::DataStorage::Toolset
{
	class FEditorDataStorageColumnSerializer;

	// -----------------------------------------------------------------------
	// Pagination and traversal limits shared by both toolsets.
	// -----------------------------------------------------------------------
	inline constexpr int32 PaginationMinLimit    = 1;
	inline constexpr int32 PaginationMaxLimit    = 10000;
	inline constexpr int32 ExpandedRowsPageLimit = 100;
	inline constexpr int32 AncestorWalkCap       = 1000;
	inline constexpr int32 DescendantDepthMin    = 1;
	inline constexpr int32 DescendantDepthMax    = 20;
	inline constexpr int32 DescendantHardCap     = 10000;

	// -----------------------------------------------------------------------
	// JSON utilities
	// -----------------------------------------------------------------------
	FString JsonToString(const TSharedPtr<FJsonObject>& Obj);
	FString JsonError(const FString& Msg);

	// -----------------------------------------------------------------------
	// Lexers
	// -----------------------------------------------------------------------
	const TCHAR* LexTableType(ETableType Type);

	// -----------------------------------------------------------------------
	// Row handle stringification.
	// Row handles are stringified uint64 values to avoid JS number precision
	// loss when crossing the MCP boundary.
	// -----------------------------------------------------------------------
	FString HandleToStr(uint64 Handle);
	RowHandle ParseRowHandle(const FString& Str);

	// -----------------------------------------------------------------------
	// TEDS feature accessors
	// -----------------------------------------------------------------------
	ICoreProvider* GetCoreProvider();
	IUiProvider* GetUiProvider();
	FEditorDataStorageColumnSerializer& GetSerializer();

	// -----------------------------------------------------------------------
	// Column serialization
	// -----------------------------------------------------------------------
	TSharedPtr<FJsonObject> MakeColumnDataEntry(
		const UScriptStruct& ColType,
		void* ColData,
		FEditorDataStorageColumnSerializer& Serializer);

	/**
	 * Serialize a compiled FConditions tree to JSON.
	 *
	 * Returns FJsonValueNull when Conds is nullptr (used for unconditional
	 * factory registrations). Otherwise emits an object:
	 *   { "expression": "<AppendToString>",
	 *     "referencedColumns": [<dedup'd type paths>],
	 *     "minMatchRequired": <uint8> }.
	 */
	TSharedPtr<FJsonValue> SerializeConditions(const Queries::FConditions* Conds);

	// -----------------------------------------------------------------------
	// Pagination response helper.
	// Appends total/offset/limit fields to a paginated response object.
	// -----------------------------------------------------------------------
	void SetPaginationFields(FJsonObject& Root, int32 Total, int32 Offset, int32 Limit);

	// -----------------------------------------------------------------------
	// RAII wrapper that unregisters a query handle on scope exit.
	// -----------------------------------------------------------------------
	struct FScopedQuery
	{
		FScopedQuery() = default;
		FScopedQuery(ICoreProvider* InStorage, QueryHandle InHandle)
			: Storage(InStorage), Handle(InHandle)
		{
		}
		~FScopedQuery();
		FScopedQuery(const FScopedQuery&) = delete;
		FScopedQuery& operator=(const FScopedQuery&) = delete;
		FScopedQuery(FScopedQuery&&) = delete;
		FScopedQuery& operator=(FScopedQuery&&) = delete;

		bool IsValid() const { return Handle != InvalidQueryHandle; }

		ICoreProvider* Storage = nullptr;
		QueryHandle Handle = InvalidQueryHandle;
	};

	// -----------------------------------------------------------------------
	// Resolved context for hierarchy queries.
	// -----------------------------------------------------------------------
	struct FHierarchyArgs
	{
		ICoreProvider* Storage = nullptr;
		FHierarchyHandle Handle;
		RowHandle Row = InvalidRowHandle;
	};

	bool ResolveHierarchy(
		const FString& Name,
		const FString& RowStr,
		FHierarchyArgs& Out,
		FString& OutError);
}

#endif // !UE_BUILD_SHIPPING
