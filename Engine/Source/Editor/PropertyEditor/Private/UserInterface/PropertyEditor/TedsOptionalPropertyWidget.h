// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#include "TedsOptionalPropertyWidget.generated.h"

class FOptionalProperty;
class IPropertyHandle;
class SComboButton;

/**
 * TEDS UI widget for optional properties in the property editor. Replaces SPropertyEditorOptional when the TEDS UI property
 * override is enabled, and works the same regardless of the optional's value type.
 *
 * Only the unset (and multi-select mixed) states are normally shown by this widget: once an optional is set the details panel
 * hides the optional's row and shows its value's row in its place, which uses the value type's own widget and a "Clear Optional" button.
 *
 * Value types that can't be set without choosing a value (e.g. Verse objects, where null is the unset state, and Verse classes) show a combo button
 * whose menu is the value type's picker, found through the "PropertyEditor.ValuePicker" purpose.
 */
class STedsOptionalPropertyWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STedsOptionalPropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STedsOptionalPropertyWidget() override;

private:
	enum class EOptionalState : uint8
	{
		Unset,
		Set,
		Mixed
	};

	TSharedPtr<IPropertyHandle> GetPropertyHandle() const;
	const FOptionalProperty* GetOptionalProperty() const;
	EOptionalState GetOptionalState() const;

	// True if the value type has no valid default and has to be picked to set the optional
	bool RequiresPickToSet() const;

	TSharedRef<SWidget> MakeSetButton(EOptionalState State);
	TSharedRef<SWidget> MakePickComboButton(EOptionalState State);

	FReply OnSetToValueClicked();
	void OnClearClicked();

	TSharedRef<SWidget> OnGetPickerMenuContent();
	void OnPickerMenuOpenChanged(bool bOpen);

	bool IsEditable() const;

	UE::Editor::DataStorage::ICoreProvider* DataStorage = nullptr;
	UE::Editor::DataStorage::RowHandle WidgetRow = UE::Editor::DataStorage::InvalidRowHandle;
	// Row describing the optional's value type that the value picker is matched against, since an unset optional has no value node to
	// match against. Only created for value types that have to be picked, and lives as long as this widget.
	UE::Editor::DataStorage::RowHandle ValueTypeRow = UE::Editor::DataStorage::InvalidRowHandle;

	TSharedPtr<SComboButton> PickComboButton;
};

USTRUCT()
struct FTedsOptionalPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FTedsOptionalPropertyWidgetConstructor();
	virtual ~FTedsOptionalPropertyWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
