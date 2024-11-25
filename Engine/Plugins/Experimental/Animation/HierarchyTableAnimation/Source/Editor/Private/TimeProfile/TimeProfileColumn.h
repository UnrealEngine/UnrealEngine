// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IHierarchyTableColumn.h"

#define LOCTEXT_NAMESPACE "HierarchyTableColumn_TimeProfile"

struct FHierarchyTableColumn_TimeProfile_StartTime : public IHierarchyTableColumn
{
public:
	virtual FName GetColumnId() const override { return FName("TimeProfile_StartTime"); }
	virtual FText GetColumnLabel() const override { return LOCTEXT("StartTimeLabel", "Start Time"); }
	virtual float GetColumnSize() const override { return 0.25f; }

	virtual TSharedRef<SWidget> CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex);
	virtual TSharedRef<SWidget> CreateHeaderWidget();
};

struct FHierarchyTableColumn_TimeProfile_EndTime : public IHierarchyTableColumn
{
public:
	virtual FName GetColumnId() const override { return FName("TimeProfile_EndTime"); }
	virtual FText GetColumnLabel() const override { return LOCTEXT("EndTimeLabel", "End Time"); }
	virtual float GetColumnSize() const override { return 0.25f; }

	virtual TSharedRef<SWidget> CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex);
	virtual TSharedRef<SWidget> CreateHeaderWidget();
};

struct FHierarchyTableColumn_TimeProfile_TimeFactor : public IHierarchyTableColumn
{
public:
	virtual FName GetColumnId() const override { return FName("TimeProfile_TimeFactor"); }
	virtual FText GetColumnLabel() const override { return LOCTEXT("TimeFactorLabel", "Time Factor"); }
	virtual float GetColumnSize() const override { return 0.25f; }

	virtual TSharedRef<SWidget> CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex);
	virtual TSharedRef<SWidget> CreateHeaderWidget();
};

struct FHierarchyTableColumn_TimeProfile_Preview : public IHierarchyTableColumn
{
public:
	virtual FName GetColumnId() const override { return FName("TimeProfile_Preview"); }
	virtual FText GetColumnLabel() const override { return LOCTEXT("StartTimeLabel", "Preview"); }
	virtual float GetColumnSize() const override { return 0.25f; }

	virtual TSharedRef<SWidget> CreateEntryWidget(TObjectPtr<UHierarchyTable> HierarchyTable, int32 EntryIndex);
	virtual TSharedRef<SWidget> CreateHeaderWidget();
};

#undef LOCTEXT_NAMESPACE