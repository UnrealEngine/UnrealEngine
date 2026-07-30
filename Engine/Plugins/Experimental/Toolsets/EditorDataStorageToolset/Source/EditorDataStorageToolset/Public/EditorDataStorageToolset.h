// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "EditorDataStorageToolset.generated.h"

/**
 * AI toolset for inspecting and querying the Editor Data Storage (TEDS).
 *
 * All tools are static UFunctions marked AICallable. UHT generates the JSON
 * schema. Every method returns a JSON string: the payload object on success,
 * or {"error": "..."} on failure. Row handles are stringified uint64 values
 * (e.g. "4294967297") to avoid JS number precision loss.
 *
 * Registered with UToolsetRegistry in StartupModule so the MCP plugin and
 * ECABridge both pick it up automatically.
 */
UCLASS(BlueprintType, MinimalAPI)
class UEditorDataStorageToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	// -- Stats / Debug --

	/** Aggregate counts: tables, relation types, hierarchies, and TEDS availability. */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString Stats();

	/** Capture DebugPrintQueryCallbacks output (registered query callbacks dump). */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString DebugQueries();

	// -- Tables --

	/**
	 * List all TEDS tables with pagination.
	 * @param Type Filter by table type: "Declared", "Derivative", "Variant", or "Relation". Pass "" for all.
	 * @param bIncludeRowCount Include row count per table (slower). Default false.
	 * @param Offset Pagination offset. Default 0.
	 * @param Limit  Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ListTables(
		const FString& Type,
		bool bIncludeRowCount = false,
		int32 Offset = 0,
		int32 Limit = 100);

	/**
	 * Get details for a single table: type, source, variants, derivatives, columns.
	 * @param TableName Exact name of the table.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString GetTable(const FString& TableName);

	/**
	 * List columns declared on a table: typePath, isTag, size.
	 * @param TableName Exact name of the table.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ListTableColumns(const FString& TableName);

	/**
	 * List rows in a table with optional column expansion and pagination.
	 * @param TableName   Exact name of the table.
	 * @param Variants    Pass "declared" to restrict to the declared table only. Pass "" to aggregate declared + variants.
	 * @param Offset      Pagination offset. Default 0.
	 * @param Limit       Pagination limit. Capped at 100 when bExpand=true. Default 100.
	 * @param bExpand     Serialize each row's columns. Default false.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ListTableRows(
		const FString& TableName,
		const FString& Variants,
		int32 Offset = 0,
		int32 Limit = 100,
		bool bExpand = false);

	// -- Rows --

	/**
	 * Fetch a single row with all its columns serialized.
	 * @param RowHandleString Row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString GetRow(const FString& RowHandleString);

	/**
	 * List the column type paths present on a row, without serializing column data.
	 * @param RowHandleString Row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ListRowColumns(const FString& RowHandleString);

	/**
	 * Create a new row in a table.
	 * @param TableName Table to create the row in.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString CreateRow(const FString& TableName);

	/**
	 * Destroy a row.
	 * @param RowHandleString Row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString DeleteRow(const FString& RowHandleString);

	/**
	 * Add and/or remove columns on a row by typePath.
	 * @param RowHandleString Row handle as a stringified uint64.
	 * @param Add       Column type paths to add.
	 * @param Remove    Column type paths to remove.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ModifyRowColumns(
		const FString& RowHandleString,
		const TArray<FString>& Add,
		const TArray<FString>& Remove);

	/**
	 * Overwrite the UPROPERTY fields of a column on a row using a JSON object. The JSON
	 * shape should mirror the column struct's UPROPERTY layout (same field names the
	 * existing column serializer emits in GetRow/Query responses).
	 *
	 * Limitations:
	 *  - Cannot mutate non-UPROPERTY fields (they're invisible to UE reflection).
	 *  - Cannot set data on tag columns (size 0).
	 *  - Errors if the row doesn't already have the column; use ModifyRowColumns to add first.
	 *
	 * Returns JSON: { rowHandle, columnTypePath, previousData, newData }. previousData
	 * is exactly the shape needed to feed back through this tool to undo the change.
	 *
	 * @param RowHandle      Row handle as a stringified uint64.
	 * @param ColumnTypePath UScriptStruct path (e.g. "/Script/TypedElementFramework.SlateColorColumn").
	 * @param JsonData       JSON object string matching the column's UPROPERTY layout.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString SetColumnData(
		const FString& RowHandle,
		const FString& ColumnTypePath,
		const FString& JsonData);

	// -- Query --

	/**
	 * Execute a dynamic Select query with all/any/none operators and pagination.
	 * Pass an empty array for any unused filter.
	 * @param Select Column type paths to select (include in result).
	 * @param All    Required column type paths (logical AND).
	 * @param Any    Optional column type paths (logical OR).
	 * @param None   Excluded column type paths (logical NOT).
	 * @param Offset Pagination offset. Default 0.
	 * @param Limit  Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString Query(
		const TArray<FString>& Select,
		const TArray<FString>& All,
		const TArray<FString>& Any,
		const TArray<FString>& None,
		int32 Offset = 0,
		int32 Limit = 100);

	// -- Relations --

	/** List all registered TEDS relation types. */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ListRelationTypes();

	/**
	 * Get traits for a relation type: subject/object exclusivity, destruction policy, hierarchy mode.
	 * @param TypeName Name of the relation type.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString GetRelationType(const FString& TypeName);

	/**
	 * List all object rows for a given (relationType, subject) pair.
	 * @param TypeName Name of the relation type.
	 * @param Subject  Subject row handle (stringified uint64).
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString GetRelationObjects(
		const FString& TypeName,
		const FString& Subject);

	/**
	 * List all subject rows for a given (relationType, object) pair.
	 * @param TypeName Name of the relation type.
	 * @param Object   Object row handle (stringified uint64).
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString GetRelationSubjects(
		const FString& TypeName,
		const FString& Object);

	/**
	 * Create a relation between subject and object rows.
	 * @param TypeName Name of the relation type.
	 * @param Subject  Subject row handle (stringified uint64).
	 * @param Object   Object row handle (stringified uint64).
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString CreateRelation(
		const FString& TypeName,
		const FString& Subject,
		const FString& Object);

	/**
	 * Destroy a relation between subject and object rows.
	 * @param TypeName Name of the relation type.
	 * @param Subject  Subject row handle (stringified uint64).
	 * @param Object   Object row handle (stringified uint64).
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Write"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString DestroyRelation(
		const FString& TypeName,
		const FString& Subject,
		const FString& Object);

	// -- Hierarchies --

	/** List all registered TEDS hierarchy names. */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString ListHierarchies();

	/**
	 * Get the parent row for a row in a named hierarchy.
	 * @param Name Hierarchy name.
	 * @param Row  Row handle (stringified uint64).
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString HierarchyParent(
		const FString& Name,
		const FString& Row);

	/**
	 * List immediate children of a row in a named hierarchy with pagination.
	 * @param Name   Hierarchy name.
	 * @param Row    Row handle (stringified uint64).
	 * @param Offset Pagination offset. Default 0.
	 * @param Limit  Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString HierarchyChildren(
		const FString& Name,
		const FString& Row,
		int32 Offset = 0,
		int32 Limit = 100);

	/**
	 * Walk up to the root, returning all ancestor rows (capped at 1000).
	 * @param Name Hierarchy name.
	 * @param Row  Row handle (stringified uint64).
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString HierarchyAncestors(
		const FString& Name,
		const FString& Row);

	/**
	 * Depth-first descendants of a row with maxDepth and pagination. Hard cap of 10000 nodes.
	 * @param Name     Hierarchy name.
	 * @param Row      Row handle (stringified uint64).
	 * @param MaxDepth Max traversal depth (1-20). Default 10.
	 * @param Offset   Pagination offset. Default 0.
	 * @param Limit    Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString HierarchyDescendants(
		const FString& Name,
		const FString& Row,
		int32 MaxDepth = 10,
		int32 Offset = 0,
		int32 Limit = 100);

	// -- Mappings --

	/**
	 * Look up a row by (domain, key) using TEDS mapped row indexes.
	 * @param Domain Mapping domain name.
	 * @param Key    Mapping key string.
	 */
	UFUNCTION(meta=(AICallable, AIAccessMode="Read"), Category="EditorDataStorage")
	static EDITORDATASTORAGETOOLSET_API FString LookupMapping(
		const FString& Domain,
		const FString& Key);
};
