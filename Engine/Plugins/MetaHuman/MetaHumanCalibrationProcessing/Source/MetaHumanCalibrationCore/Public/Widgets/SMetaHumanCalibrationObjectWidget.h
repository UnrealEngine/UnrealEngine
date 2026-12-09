// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "IDetailsView.h"

#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"

#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"

template<class FObjectType>
class SMetaHumanCalibrationObjectWidget : public SCompoundWidget
{
public:

	DECLARE_DELEGATE_OneParam(FOnObjectChanged, const FPropertyChangedEvent&);
	DECLARE_DELEGATE_RetVal(TSharedRef<SWidget>, FOnGetHeaderWidget);

	SLATE_BEGIN_ARGS(SMetaHumanCalibrationObjectWidget)
		: _Object(nullptr)
		, _OnObjectChanged(nullptr)
		, _OnGetHeaderWidget(nullptr)
		{
		}

		SLATE_ARGUMENT(TWeakObjectPtr<FObjectType>, Object)
		SLATE_EVENT(FOnObjectChanged, OnObjectChanged)
		SLATE_EVENT(FOnGetHeaderWidget, OnGetHeaderWidget)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		check(InArgs._Object.Get());
		OnObjectChanged = InArgs._OnObjectChanged;
		OnGetHeaderWidget = InArgs._OnGetHeaderWidget;

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bLockable = false;
		DetailsViewArgs.bUpdatesFromSelection = false;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ENameAreaSettings::HideNameArea;
		DetailsViewArgs.bAllowMultipleTopLevelObjects = true;
		DetailsViewArgs.bShowPropertyMatrixButton = false;

		FPropertyEditorModule& PropertyEditorModule =
			FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

		TSharedRef<SWidget> HeaderWidget = OnGetHeaderWidget.IsBound()
			? OnGetHeaderWidget.Execute()
			: SNullWidget::NullWidget;

		ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					HeaderWidget
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						DetailsView->AsShared()
					]
				]
			];

		DetailsView->SetObject(InArgs._Object.Get());
		DetailsView->OnFinishedChangingProperties().AddSP(this, &SMetaHumanCalibrationObjectWidget::OnDetailsPropertyChanged);
	}

	void Reset(TWeakObjectPtr<FObjectType> InObject)
	{
		DetailsView->SetObject(InObject.Get());

		DetailsView->ForceRefresh();
	}

	void Refresh()
	{
		DetailsView->ForceRefresh();
	}

private:

	void OnDetailsPropertyChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
	{
		OnObjectChanged.ExecuteIfBound(InPropertyChangedEvent);
	}

	FOnObjectChanged OnObjectChanged;
	FOnGetHeaderWidget OnGetHeaderWidget;
	TSharedPtr<IDetailsView> DetailsView;
};