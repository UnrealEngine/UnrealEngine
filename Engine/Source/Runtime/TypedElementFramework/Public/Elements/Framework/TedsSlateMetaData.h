// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Types/ISlateMetaData.h"

#define UE_API TYPEDELEMENTFRAMEWORK_API

namespace UE::Editor::DataStorage
{
	/*
	 * FSlateTedsRowMetaData can be used to register external slate widgets that are not directly created using TEDS UI with TEDS. This allows users
	 * to attach arbitrary data to existing slate widgets as an opt-in mechanism without requiring any major modifications to the slate widget's interface.
	 * The widget can then query for this metadata to find the TEDS row (if present) and access data on it.
	 * 
	 * The row is automatically cleaned up when the widget is destructed.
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
		
		UE_API FSlateTedsRowMetaData();
		
		// Add data to the widget row right after it is created. Useful if you need to access Teds data from SMyCustomWidget::Construct since
		// metadata is initialized before widget construction
		UE_API explicit FSlateTedsRowMetaData(RowCreationCallbackRef RowCreationCallback);
		
		UE_API virtual ~FSlateTedsRowMetaData() override;
		
		UE_API RowHandle GetWidgetRow() const;
	
	protected:
		
		ICoreProvider* Storage = nullptr;
		RowHandle WidgetRow = InvalidRowHandle;
	};
}

#undef UE_API

