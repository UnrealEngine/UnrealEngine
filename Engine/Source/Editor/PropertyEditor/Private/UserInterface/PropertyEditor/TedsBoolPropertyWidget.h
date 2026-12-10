// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#include "TedsBoolPropertyWidget.generated.h"

class IPropertyHandle;
class SCheckBox;

/**
 * TEDS UI widget for bool properties in the property editor. Replaces SPropertyEditorBool when the TEDS UI property
 * override is enabled.
 */
class STedsBoolPropertyWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STedsBoolPropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Forward keyboard focus to the checkbox
	virtual bool SupportsKeyboardFocus() const override;
	virtual bool HasKeyboardFocus() const override;
	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override;

private:
	TSharedPtr<IPropertyHandle> GetPropertyHandle() const;
	ECheckBoxState GetCheckState() const;
	void ToggleValue() const;
	void HandleCheckStateChanged(ECheckBoxState NewState) const;
	bool IsPropertyEditable() const;

	UE::Editor::DataStorage::ICoreProvider* DataStorage = nullptr;
	UE::Editor::DataStorage::RowHandle WidgetRow = UE::Editor::DataStorage::InvalidRowHandle;
	TSharedPtr<SCheckBox> CheckBox;
};

USTRUCT()
struct FTedsBoolPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FTedsBoolPropertyWidgetConstructor();
	virtual ~FTedsBoolPropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
