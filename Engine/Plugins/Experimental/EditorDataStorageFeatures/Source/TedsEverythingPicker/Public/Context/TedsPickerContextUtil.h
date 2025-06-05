// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Context/TedsPickerContext.h"
#include "Elements/Common/TypedElementCommonTypes.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include "Widgets/SCompoundWidget.h"
namespace UE::Editor::DataStorage::Picker
{
	DECLARE_DELEGATE_OneParam(FOnSelectionChanged, RowHandle);

	class TEDSEVERYTHINGPICKER_API SObjectReferenceContextView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SObjectReferenceContextView)
			{}
			SLATE_ARGUMENT(FQueryDescription, Query)
			SLATE_ARGUMENT(FOnSelectionChanged, OnSelectionChanged)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
	};
}