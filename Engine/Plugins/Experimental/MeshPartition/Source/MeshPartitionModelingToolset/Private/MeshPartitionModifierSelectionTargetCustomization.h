// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IPropertyTypeCustomization.h"
#include "MeshPartitionSelectModifiersTool.h" // FModifierSelectionEntry, FModifierSelectionTarget

template<typename OptionType> class SComboBox;

namespace UE::MeshPartition
{
/**
* Picker for FModifierSelectionTarget: a combo listing the target Mesh Partition's priority layers, each with its loaded
* clusters indented beneath it. A row carries the target it selects, so nothing is ever resolved back from a label --
* two clusters may share one, and a cluster's label may equal a layer's name.
*/
class FModifierSelectionTargetCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	// IPropertyTypeCustomization
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InStructHandle, FDetailWidgetRow& InOutHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils) override {}

private:
	using FModifierSelectionEntryPtr = TSharedPtr<FModifierSelectionEntry>;

	/** Rebuild the rows from the owning property set, then re-sync the combo to the current value. */
	void RefreshRows();

	/** @return The current value of the customized struct, or unset when it does not resolve to exactly one value (several objects edited at once). */
	TOptional<FModifierSelectionTarget> GetCurrentTarget() const;

	/** @return The row InTarget selects, or null when no row offers it. */
	FModifierSelectionEntryPtr FindSelectedRow(const FModifierSelectionTarget& InTarget) const;

	FText GetSelectedRowLabel() const;
	TSharedRef<SWidget> MakeRowWidget(FModifierSelectionEntryPtr InRow) const;
	void OnRowSelected(FModifierSelectionEntryPtr InRow, ESelectInfo::Type InSelectInfo);

private:
	TSharedPtr<IPropertyHandle> StructHandle;
	TArray<FModifierSelectionEntryPtr> Rows;
	TSharedPtr<SComboBox<FModifierSelectionEntryPtr>> ComboBox;
	FSlateFontInfo RowFont;
};
} // namespace UE::MeshPartition
