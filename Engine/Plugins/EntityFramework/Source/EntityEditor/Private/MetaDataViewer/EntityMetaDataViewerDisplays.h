// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EntityMetaDataStore.h"
#include "Templates/Function.h"

class FProperty;
class UScriptStruct;
struct FEntityMetaDataComposedRecord;

namespace UE::EntityMetaData::Editor::Viewer
{
	/** One line a display writes: a label and its value, indented by Depth under the line it details. */
	struct FDisplayLine
	{
		int32 Depth = 0;
		FString Label;
		FString Value;
		FString Tooltip;
	};

	/** What a display is asked to show: one metadata value of one entity of a store. */
	struct FDisplayContext
	{
		const FEntityMetaDataStore& Store;
		const UScriptStruct& Struct;
		const void* Memory = nullptr;
	};

	using FDisplay = TFunction<void(const FDisplayContext& Context, TArray<FDisplayLine>& OutLines)>;

	/**
	 * A metadata value as text, as ExportText writes it.
	 *
	 * Results:
	 *   - a value without Verse field names: as ExportText writes it;
	 *   - a value holding Verse field names at any depth (a Verse struct such as a transform, or a struct, array, set, map or option holding
	 *     one), written recursively:
	 *     - a struct: "(Name=Value,...)", with each field's Verse name (GetVerseNameOfRecordKey);
	 *     - an array or a set: "(Element,...)";
	 *     - a map: "((Key, Value),...)";
	 *     - a container's strings are quoted (PPF_Delimited), and a set option is written in parentheses, as ExportText writes them.
	 */
	FString ExportDisplayValue(const FProperty& InProperty, const void* InValue);

	/**
	 * How the viewer shows a metadata struct, per struct type.
	 *
	 * Results:
	 *   - a struct with a display: the display writes text lines for a value, which the details pane shows in place of the struct's generic
	 *     read-only details view;
	 *   - a struct without a display keeps the details view.
	 *
	 * Why: some metadata holds its values as bytes (FEntityMetaDataSavedRecord::ComponentsDelta) or in generated structs whose field names are
	 * mangled. A generic details view shows the bytes and the mangled names; a display shows them in a readable form.
	 *
	 * Built in (for tools and tests: the viewer's details pane leaves the saved record to the grid and never shows a composed record):
	 *   - FEntityMetaDataSavedRecord (the saved record): its own fields, and the size of its components delta instead of the delta's bytes.
	 *     What its level does to each component is shown by the grid (the levels report), level by level.
	 *   - FEntityMetaDataComposedRecord (the composed record): each component's class and values, by Verse name.
	 *
	 * Threads: game thread only, as the viewer.
	 */
	class FViewerDisplays
	{
	public:
		/** The viewer's displays, the built-in ones registered. */
		static FViewerDisplays& Get();

		/** Shows InStruct's values with InDisplay, replacing a display already registered for it. */
		void Register(const UScriptStruct* InStruct, FDisplay InDisplay);
		void Unregister(const UScriptStruct* InStruct);

		/** The display of InStruct, or null when it has none (the viewer shows a details view). Exact type: a derived struct has its own entry. */
		const FDisplay* Find(const UScriptStruct* InStruct) const;

		/** Writes InContext's value through its struct's display; false, with OutLines untouched, when the struct has none or the value is null. */
		bool Describe(const FDisplayContext& InContext, TArray<FDisplayLine>& OutLines) const;

	private:
		FViewerDisplays();

		TMap<const UScriptStruct*, FDisplay> Displays;
	};
}
