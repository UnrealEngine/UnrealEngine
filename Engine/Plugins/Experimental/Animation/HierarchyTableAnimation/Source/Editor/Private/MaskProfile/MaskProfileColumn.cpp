// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaskProfile/MaskProfileColumn.h"
#include "Widgets/Input/SSpinBox.h"
#include "MaskProfile/HierarchyTableTypeMask.h"
#include "BlendProfileStandalone.h"
#include "HierarchyTable.h"
#include "Editor.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "FHierarchyTableColumn_Mask"

TSharedRef<SWidget> FHierarchyTableColumn_Mask::CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex)
{
	// Blend masks are normalised per-bone alphas, but weight and time factors are multipliers that are meaningful above 1.
	// SSpinBox clamps against MaxValue on every commit path, type-in included, so those modes leave it unset and bound only the slider.
	TOptional<float> MaxValue = 1.0f;
	float MinSliderValue = 0.0f;
	float MaxSliderValue = 1.0f;

	if (const UBlendProfileStandalone* OwningProfile = HierarchyTable->GetTypedOuter<UBlendProfileStandalone>())
	{
		if (OwningProfile->Type != EBlendProfileStandaloneType::BlendMask)
		{
			MaxValue.Reset();
			MaxSliderValue = 10.0f;

			// A weight factor below 1 leaves the bone short of full target weight when the transition ends.
			MinSliderValue = (OwningProfile->Type == EBlendProfileStandaloneType::WeightFactor) ? 1.0f : 0.0f;
		}
	}

	return SNew(SSpinBox<float>)
		.IsEnabled_Lambda([HierarchyTable, EntryIndex]() { return HierarchyTable->GetTableEntry(EntryIndex)->IsOverridden(); })
		.MinDesiredWidth(100.0f)
		.MinValue(0.0f)
		.MaxValue(MaxValue)
		.MinSliderValue(MinSliderValue)
		.MaxSliderValue(MaxSliderValue)
		.Value_Lambda([HierarchyTable, EntryIndex]()
			{
				return HierarchyTable->GetTableEntry(EntryIndex)->GetValue<FHierarchyTable_ElementType_Mask>()->Value;
			})
		.OnValueChanged_Lambda([HierarchyTable, EntryIndex](const float NewValue)
			{
				const FScopedTransaction Transaction(LOCTEXT("ModifyValue", "Modify Value"));
				HierarchyTable->Modify();
			
				// TODO: Update API to avoid having to manually regenerate guid
				HierarchyTable->GetMutableTableEntry(EntryIndex)->GetMutableValue<FHierarchyTable_ElementType_Mask>()->Value = NewValue;
				HierarchyTable->RegenerateEntriesGuid();
			})
		.OnBeginSliderMovement_Lambda([HierarchyTable]()
			{
				GEditor->BeginTransaction(LOCTEXT("SetMaskValue", "Set Mask Value"));
				HierarchyTable->Modify();
			})
		.OnEndSliderMovement_Lambda([](float)
			{
				GEditor->EndTransaction();
			});
}

TSharedRef<SWidget> FHierarchyTableColumn_Mask::CreateHeaderWidget()
{
	return SNullWidget::NullWidget;
}

#undef LOCTEXT_NAMESPACE