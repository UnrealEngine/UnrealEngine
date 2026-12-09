// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionModifierSelectionTargetCustomization.h"

#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MeshPartitionModifierSelectionTargetCustomization"

namespace UE::MeshPartition
{

namespace MeshPartitionModifierSelectionTargetCustomizationLocals
{
	/** Horizontal offset applied per nesting level, so a cluster row reads as sitting under its layer. */
	constexpr float IndentPerDepth = 12.0f;
}

TSharedRef<IPropertyTypeCustomization> FModifierSelectionTargetCustomization::MakeInstance()
{
	return MakeShared<FModifierSelectionTargetCustomization>();
}

void FModifierSelectionTargetCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructHandle, FDetailWidgetRow& InOutHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	StructHandle = InStructHandle;
	RowFont = InCustomizationUtils.GetRegularFont();

	RefreshRows();

	InOutHeaderRow
		.NameContent()
		[
			InStructHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(180.0f)
		[
			SAssignNew(ComboBox, SComboBox<FModifierSelectionEntryPtr>)
			.OptionsSource(&Rows)
			.IsEnabled(!InStructHandle->IsEditConst())
			// The set of clusters changes as the world streams, so the list is rebuilt every time it is opened.
			.OnComboBoxOpening(FOnComboBoxOpening::CreateSPLambda(InStructHandle, [this]() { RefreshRows(); }))
			.OnGenerateWidget(SComboBox<FModifierSelectionEntryPtr>::FOnGenerateWidget::CreateSP(this, &FModifierSelectionTargetCustomization::MakeRowWidget))
			.OnSelectionChanged(SComboBox<FModifierSelectionEntryPtr>::FOnSelectionChanged::CreateSP(this, &FModifierSelectionTargetCustomization::OnRowSelected))
			[
				SNew(STextBlock)
				.Text(this, &FModifierSelectionTargetCustomization::GetSelectedRowLabel)
				.Font(RowFont)
			]
		];
}

void FModifierSelectionTargetCustomization::RefreshRows()
{
	Rows.Reset();

	TArray<UObject*> OuterObjects;
	StructHandle->GetOuterObjects(OuterObjects);

	if (OuterObjects.Num() == 1)
	{
		const USelectModifiersToolProperties* Properties = Cast<USelectModifiersToolProperties>(OuterObjects[0]);

		if (ensureMsgf(Properties, TEXT("FModifierSelectionTarget is only editable on USelectModifiersToolProperties, got '%s'."),
					   *GetFullNameSafe(OuterObjects[0])))
		{
			TArray<FModifierSelectionEntry> Entries = Properties->GetSelectionEntries();

			Rows.Reserve(Entries.Num());

			for (FModifierSelectionEntry& Entry : Entries)
			{
				Rows.Add(MakeShared<FModifierSelectionEntry>(MoveTemp(Entry)));
			}
		}
	}

	if (ComboBox)
	{
		const TOptional<FModifierSelectionTarget> CurrentTarget = GetCurrentTarget();

		ComboBox->RefreshOptions();
		ComboBox->SetSelectedItem(CurrentTarget.IsSet() ? FindSelectedRow(*CurrentTarget) : nullptr);
	}
}

TOptional<FModifierSelectionTarget> FModifierSelectionTargetCustomization::GetCurrentTarget() const
{
	TArray<void*> RawData;
	StructHandle->AccessRawData(RawData);

	if ((RawData.Num() != 1) || (RawData[0] == nullptr))
	{
		return {};
	}

	return *static_cast<const FModifierSelectionTarget*>(RawData[0]);
}

FModifierSelectionTargetCustomization::FModifierSelectionEntryPtr FModifierSelectionTargetCustomization::FindSelectedRow(const FModifierSelectionTarget& InTarget) const
{
	const FModifierSelectionEntryPtr* SelectedRow = Rows.FindByPredicate([&InTarget](const FModifierSelectionEntryPtr& InRow)
	{
		return InRow.IsValid() && RefersToSameSelection(InRow->Target, InTarget);
	});

	return SelectedRow ? *SelectedRow : nullptr;
}

FText FModifierSelectionTargetCustomization::GetSelectedRowLabel() const
{
	const TOptional<FModifierSelectionTarget> CurrentTarget = GetCurrentTarget();

	if (!CurrentTarget.IsSet())
	{
		return LOCTEXT("MultipleOwnersRow", "Multiple Values");
	}

	if (const FModifierSelectionEntryPtr SelectedRow = FindSelectedRow(*CurrentTarget))
	{
		return SelectedRow->DisplayName;
	}

	return LOCTEXT("NoSelectionRow", "<Unavailable>");
}

TSharedRef<SWidget> FModifierSelectionTargetCustomization::MakeRowWidget(FModifierSelectionEntryPtr InRow) const
{
	using namespace MeshPartitionModifierSelectionTargetCustomizationLocals;

	const float Indent = InRow.IsValid() ? (InRow->Depth * IndentPerDepth) : 0.0f;

	return SNew(SBox)
		.Padding(FMargin(Indent, 0.0f, 0.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text(InRow.IsValid() ? InRow->DisplayName : FText::GetEmpty())
			.Font(RowFont)
		];
}

void FModifierSelectionTargetCustomization::OnRowSelected(FModifierSelectionEntryPtr InRow, ESelectInfo::Type InSelectInfo)
{
	if ((InSelectInfo == ESelectInfo::Direct) || !InRow.IsValid())
	{
		return;
	}

	FString TargetText;

	// Passing the value as its own defaults forces every field out: text import is a partial update, and a null defaults
	// pointer makes ExportText skip whatever equals the zero default -- which would leave the previous Layer in place.
	FModifierSelectionTarget::StaticStruct()->ExportText(TargetText, &InRow->Target, &InRow->Target, nullptr, PPF_None, nullptr);
	StructHandle->SetValueFromFormattedString(TargetText);
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
