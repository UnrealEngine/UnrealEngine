// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimeProfileColumn.h"
#include "Widgets/Input/SSpinBox.h"
#include "TimeProfile/HierarchyTableTypeTime.h"
#include "HierarchyTable.h"

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_StartTime::CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex)
{
	return SNew(SSpinBox<float>)
		.IsEnabled_Lambda([HierarchyTable, EntryIndex]() { return HierarchyTable->GetTableEntry(EntryIndex)->IsOverridden(); })
		.MinDesiredWidth(100.0f)
		.MinValue(0.0f)
		.MaxValue(1.0f)
		.Value_Lambda([HierarchyTable, EntryIndex]()
			{
				return HierarchyTable->GetTableEntry(EntryIndex)->GetValue<FHierarchyTable_ElementType_Time>()->StartTime;
			})
		.OnValueChanged_Lambda([HierarchyTable, EntryIndex](float NewValue)
			{
				HierarchyTable->GetMutableTableEntry(EntryIndex)->GetMutableValue<FHierarchyTable_ElementType_Time>()->StartTime = NewValue;
			});
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_StartTime::CreateHeaderWidget()
{
	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_EndTime::CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex)
{
	return SNew(SSpinBox<float>)
		.IsEnabled_Lambda([HierarchyTable, EntryIndex]() { return HierarchyTable->GetTableEntry(EntryIndex)->IsOverridden(); })
		.MinDesiredWidth(100.0f)
		.MinValue(0.0f)
		.MaxValue(1.0f)
		.Value_Lambda([HierarchyTable, EntryIndex]()
			{
				return HierarchyTable->GetTableEntry(EntryIndex)->GetValue<FHierarchyTable_ElementType_Time>()->EndTime;
			})
		.OnValueChanged_Lambda([HierarchyTable, EntryIndex](float NewValue)
			{
				HierarchyTable->GetMutableTableEntry(EntryIndex)->GetMutableValue<FHierarchyTable_ElementType_Time>()->EndTime = NewValue;
			});
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_EndTime::CreateHeaderWidget()
{
	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_TimeFactor::CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex)
{
	return SNew(SSpinBox<float>)
		.IsEnabled_Lambda([HierarchyTable, EntryIndex]() { return HierarchyTable->GetTableEntry(EntryIndex)->IsOverridden(); })
		.MinDesiredWidth(100.0f)
		.MinValue(0.0f)
		.MaxValue(1.0f)
		.Value_Lambda([HierarchyTable, EntryIndex]()
			{
				return HierarchyTable->GetTableEntry(EntryIndex)->GetValue<FHierarchyTable_ElementType_Time>()->TimeFactor;
			})
		.OnValueChanged_Lambda([HierarchyTable, EntryIndex](float NewValue)
			{
				HierarchyTable->GetMutableTableEntry(EntryIndex)->GetMutableValue<FHierarchyTable_ElementType_Time>()->TimeFactor = NewValue;
			});
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_TimeFactor::CreateHeaderWidget()
{
	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_Preview::CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex)
{
	return SNew(STextBlock)
		.Text(INVTEXT("PREVIEW"));
}

TSharedRef<SWidget> FHierarchyTableColumn_TimeProfile_Preview::CreateHeaderWidget()
{
	return SNullWidget::NullWidget;
}