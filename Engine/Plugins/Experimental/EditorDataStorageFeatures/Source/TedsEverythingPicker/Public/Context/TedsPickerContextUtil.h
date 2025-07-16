// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Context/TedsPickerContext.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include "Widgets/SCompoundWidget.h"

#define UE_API TEDSEVERYTHINGPICKER_API
namespace UE::Editor::DataStorage::Picker
{
	DECLARE_DELEGATE_OneParam(FOnSelectionChanged, RowHandle);

	class SObjectReferenceContextView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SObjectReferenceContextView)
			: _SearchingEnabled(false)
			{}
			SLATE_ARGUMENT(FQueryDescription, Query)
			SLATE_ARGUMENT(FOnSelectionChanged, OnSelectionChanged)
			SLATE_ARGUMENT(bool, SearchingEnabled);
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);
	};
}

#undef UE_API
