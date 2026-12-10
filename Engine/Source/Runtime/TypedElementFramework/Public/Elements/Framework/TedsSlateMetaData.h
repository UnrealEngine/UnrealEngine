// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Types/ISlateMetaData.h"

#define UE_API TYPEDELEMENTFRAMEWORK_API

class SWidget;

namespace UE::Editor::DataStorage
{
	/*
	 * FSlateTedsRowMetaData can be used to register external slate widgets that are not directly created using TEDS UI with TEDS. This allows users
	 * to attach arbitrary data to existing slate widgets as an opt-in mechanism without requiring any major modifications to the slate widget's interface.
	 * The widget can then query for this metadata to find the TEDS row (if present) and access data on it.
	 * 
	 * A created row is automatically cleaned up when the widget is destructed.
	 * 
	 * E.g
	 *		return SNew(SMyCustomWidget)
	 *				.AddMetaData(MakeShared<FSlateTedsRowMetaData>());
	 */
	UE_EXPERIMENTAL(6.0, "FSlateTedsRowMetaData is an experimental way to register external slate widgets with TEDS. "
					  "API is subject to change or be removed in future releases.")
	class FSlateTedsRowMetaData : public ISlateMetaData
	{
	
	public:
	
		SLATE_METADATA_TYPE(FSlateTedsRowMetaData, ISlateMetaData)
		
		// Creates a new widget row.
		UE_API FSlateTedsRowMetaData();
		
		// Creates a new widget row and executes the callback.
		// Useful if you need to access Teds data from SMyCustomWidget::Construct since metadata is initialized before widget construction
		UE_API explicit FSlateTedsRowMetaData(RowCreationCallbackRef RowCreationCallback);
		
		// Stands up metadata with an existing WidgetRow.
		UE_API explicit FSlateTedsRowMetaData(RowHandle InWidgetRow);
		
		UE_API virtual ~FSlateTedsRowMetaData() override;
		
		UE_API RowHandle GetWidgetRow() const;
	
	protected:
		
		ICoreProvider* Storage = nullptr;
		RowHandle WidgetRow = InvalidRowHandle;
	};
	
	/** Check a widget for valid TEDS Slate Metadata. Recursively checks parents if desired. Returning a valid row from RowSelector ends the walk with the result. */
	UE_EXPERIMENTAL(6.0, "An experimental way to find metadata in the tree.")
	UE_API RowHandle FindTedsMetadata(ICoreProvider& Storage, const TSharedRef<SWidget>& Widget, TFunctionRef<RowHandle(RowHandle)> RowSelector, bool bCheckParents = true);
	
	/** Check a widget for valid TEDS Slate Metadata. Recursively checks parents if desired. Returning a valid row from RowSelector ends the walk with the result. */
	UE_EXPERIMENTAL(6.0, "An experimental way to find metadata in the tree.")
	UE_API RowHandle FindTedsMetadata(const TSharedRef<SWidget>& Widget, TFunctionRef<RowHandle(RowHandle)> RowSelector, bool bCheckParents = true);
}

#undef UE_API

