// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "EditorDataStorageUIToolset.generated.h"

/**
 * AI toolset for inspecting the Editor Data Storage UI layer (widget purposes,
 * widget factories, and how they map to one another).
 *
 * Read-only inspection — none of the tools register, edit, or destroy TEDS UI
 * state. Mutation tools can be added later if a concrete need appears.
 *
 * All tools are static UFunctions marked AICallable. UHT generates the JSON
 * schema. Every method returns a JSON string: the payload object on success,
 * or {"error": "..."} on failure. Row handles are stringified uint64 values
 * (e.g. "4294967297") to avoid JS number precision loss.
 *
 * Shared file-scope helpers (JSON utilities, handle stringification, feature
 * accessors, FConditions serialization) live in EditorDataStorageToolsetCommon.h
 * and are reused with the data-storage toolset.
 */
UCLASS(BlueprintType, MinimalAPI)
class UEditorDataStorageUIToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	// -- Stats / Discovery --

	/** Aggregate counts of purposes, factories, decorator factories, and registered UI extensions. */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString Stats();

	/** List all enabled TEDS UI extensions exposed by IUiProvider. */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListExtensions();

	// -- Purposes --

	/**
	 * List all registered widget purposes with pagination.
	 * Each entry: row handle, namespace, name, frame, type, description, parent row handle.
	 * @param Offset Pagination offset. Default 0.
	 * @param Limit  Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListPurposes(int32 Offset = 0, int32 Limit = 100);

	/**
	 * Fetch a single widget purpose by its (Namespace, Name, Frame) tuple.
	 * The lookup composes FPurposeInfo(...).GeneratePurposeID() and resolves through
	 * IUiProvider::FindPurpose, sparing callers from having to compute the FMapKey.
	 * @param Namespace Purpose namespace (e.g. "SceneOutliner", "General").
	 * @param Name      Purpose name (e.g. "Cell", "Header").
	 * @param Frame     Optional frame suffix (e.g. "Large", "Default"); pass "None" or "" for NAME_None.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString GetPurpose(
		const FString& Namespace,
		const FString& Name,
		const FString& Frame);

	/**
	 * Fetch a single widget purpose by row handle.
	 * @param PurposeRowHandle Row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString GetPurposeByRow(const FString& PurposeRowHandle);

	/** Return the IDs of the built-in "default" and "general" purposes used as fallbacks. */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString GetDefaultPurposes();

	// -- Factories --

	/**
	 * List every widget factory with pagination, unfiltered.
	 * @param Offset             Pagination offset. Default 0.
	 * @param Limit              Pagination limit (1-10000). Default 100.
	 * @param bIncludeDecorators Include rows from Editor_DecoratorWidgetFactoryTable. Default false.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListAllFactories(
		int32 Offset = 0,
		int32 Limit = 100,
		bool bIncludeDecorators = false);

	/**
	 * List every widget factory registered for a given purpose.
	 * Each entry includes its column conditions.
	 * @param PurposeRowHandle   Purpose row handle (stringified uint64).
	 * @param bIncludeDecorators Include decorator factories. Default false.
	 * @param Offset             Pagination offset. Default 0.
	 * @param Limit              Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListFactoriesByPurpose(
		const FString& PurposeRowHandle,
		bool bIncludeDecorators = false,
		int32 Offset = 0,
		int32 Limit = 100);

	/**
	 * List every widget factory whose column conditions are satisfied by the given column set,
	 * across all purposes. Results are grouped by purpose in the response.
	 * @param Columns            Column type paths to feed into IUiProvider::CreateWidgetConstructors.
	 * @param MatchApproach      One of "LongestMatch", "ExactMatch", "SingleMatch" (default LongestMatch).
	 * @param bIncludeDecorators Include decorator factories. Default false.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListFactoriesByColumns(
		const TArray<FString>& Columns,
		const FString& MatchApproach,
		bool bIncludeDecorators = false);

	/**
	 * List the widget factories that match a column set within a single purpose.
	 * @param PurposeRowHandle   Purpose row handle (stringified uint64).
	 * @param Columns            Column type paths.
	 * @param MatchApproach      One of "LongestMatch", "ExactMatch", "SingleMatch" (default LongestMatch).
	 * @param bIncludeDecorators Include decorator factories. Default false.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListFactoriesByPurposeAndColumns(
		const FString& PurposeRowHandle,
		const TArray<FString>& Columns,
		const FString& MatchApproach,
		bool bIncludeDecorators = false);

	/**
	 * List every factory row whose constructor type matches the given UScriptStruct path.
	 * Catches multi-purpose registrations of the same constructor across different purposes.
	 * @param ConstructorTypePath UScriptStruct path (e.g. "/Script/TedsOutliner.OutlinerLabelWidgetConstructor").
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListFactoriesByConstructor(
		const FString& ConstructorTypePath);

	/**
	 * Fetch a single widget factory by row handle.
	 * @param FactoryRowHandle Factory row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString GetFactory(const FString& FactoryRowHandle);

	// -- Widget rows --

	/**
	 * Paginated list of every row in Editor_WidgetTable (one entry per Slate widget TEDS UI
	 * has instantiated). Each entry uses the shared widget entry shape (constructor info,
	 * target row, purpose, color, tags).
	 * @param Offset Pagination offset. Default 0.
	 * @param Limit  Pagination limit (1-10000). Default 100.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListWidgetRows(int32 Offset = 0, int32 Limit = 100);

	/**
	 * Fetch a single widget row by handle. Returns the shared widget entry plus a "columns" array
	 * with every UPROPERTY column serialized via the standard column serializer.
	 * @param WidgetRowHandle Widget row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString GetWidgetRow(const FString& WidgetRowHandle);

	/**
	 * Find every widget row whose FTypedElementRowReferenceColumn::Row matches the given
	 * target row (i.e. "what widgets are displaying this actor / asset row?").
	 * @param TargetRowHandle Target row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListWidgetRowsByTargetRow(const FString& TargetRowHandle);

	/**
	 * Find every widget row whose FWidgetPurposeReferenceColumn::PurposeRowHandle matches
	 * the given purpose. Note: widget rows only carry this column when the constructor pipeline
	 * added it; rows built via legacy paths may be missing it and won't show up here.
	 * @param PurposeRowHandle Purpose row handle as a stringified uint64.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListWidgetRowsByPurpose(const FString& PurposeRowHandle);

	/**
	 * Find every widget row whose WidgetConstructor weak ptr resolves to a constructor of the
	 * given UScriptStruct type. Dead/expired constructor weak ptrs are silently skipped.
	 * @param ConstructorTypePath UScriptStruct path (e.g. "/Script/TedsOutliner.OutlinerLabelWidgetConstructor").
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString ListWidgetRowsByConstructor(const FString& ConstructorTypePath);

	// -- Snapshots --

	/**
	 * Render the live SWidget held in a TEDS widget row to a PNG and return it base64-encoded.
	 * Pins the widget weak ptr, wraps it in a transient SVirtualWindow, draws via FWidgetRenderer,
	 * reads pixels back, encodes as PNG. Game-thread only. Static snapshot — no animation/hover state.
	 *
	 * Returns JSON:
	 *   { widgetRow, width, height, format: "png", encoding: "base64", image: "<base64>" }
	 * or { error: "..." } on failure (row not found, widget weak ptr expired, zero desired size,
	 * render failure).
	 *
	 * @param WidgetRowHandle Widget row handle as a stringified uint64.
	 * @param Width  Output pixel width.  Pass 0 to use the widget's prepass desired width.
	 * @param Height Output pixel height. Pass 0 to use the widget's prepass desired height.
	 *               Both dimensions are clamped to [1, 4096].
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString RenderWidget(
		const FString& WidgetRowHandle,
		int32 Width = 0,
		int32 Height = 0);

	// -- Hierarchy --

	/**
	 * Walk the WidgetPurposesHierarchy and return the parent/child tree.
	 * @param RootNamespace Pass "" to start from every root.
	 * @param RootName      Used only when RootNamespace is non-empty.
	 * @param RootFrame     Used only when RootNamespace is non-empty; pass "None" or "" for NAME_None.
	 * @param MaxDepth      Max traversal depth (1-20). Default 10.
	 */
	UFUNCTION(meta=(AICallable), Category="EditorDataStorageUI")
	static EDITORDATASTORAGETOOLSET_API FString GetPurposeHierarchy(
		const FString& RootNamespace,
		const FString& RootName,
		const FString& RootFrame,
		int32 MaxDepth = 10);
};
