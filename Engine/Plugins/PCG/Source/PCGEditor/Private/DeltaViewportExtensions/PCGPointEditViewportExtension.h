// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DeltaViewportExtensions/PCGDeltaViewportExtension.h"

#include "Graph/DataOverride/PCGDataOverridePoints.h"

class ITableRow;
class STableViewBase;
class SVerticalBox;
template <typename ItemType> class SListView;

struct FPCGPointEditDeltaEntry
{
	FPCGDeltaKey Key;
	int32 OriginalElementIndex = INDEX_NONE;
	FVector Location = FVector::ZeroVector;
};

/** Viewport extension for FPCGPointEditDelta: edits list + viewport drawing/gizmo policy. */
class FPCGPointEditViewportExtension : public IPCGDeltaViewportExtension
{
public:
	// ~Begin IPCGDeltaViewportExtension interface
	virtual FText GetDisplayName() const override { return NSLOCTEXT("PCGPointEditViewportExtension", "PointEditDisplayName", "Point Edit"); }
	virtual FName GetDeltaName() const override { return FPCGPointEditDelta::GetDeltaNameStatic(); }
	virtual int32 GetSortPriority() const override { return 0; }
	virtual TSharedRef<SWidget> CreateWidget(FPCGDeltaViewportCallbacks Callbacks) override;
	virtual void UpdateContext(const FPCGDeltaViewportContext& Context) override { CachedContext = Context; }
	virtual void RefreshLists(const FPCGDeltaViewportContext& Context) override;
	virtual TArray<FPCGDeltaKeyBinding> GetKeyBindings() override { return {{EKeys::Delete, [this]() { HandleDeletePressed(); }}}; }
	virtual FLinearColor GetDisplayColor(const bool bIsSelected) const override;
	virtual FTransform GetDisplayTransform(const FTransform& SourceElementTransform, const FConstStructView DeltaStruct) const override;
	virtual bool MatchesSourceElement(const FTransform& SourceElementTransform, const FConstStructView DeltaStruct, const double SpatialTolerance) const override;
	virtual bool ApplyGizmoTransform(const FTransform& NewTransform, TInstancedStruct<FPCGDeltaBase>& DeltaStruct, int32 ElementIndex) const override;
	virtual void CreateNewDelta(const FPCGDeltaKey& DeltaKey, FPCGDeltaCollection& Collection,
		const FTransform& OriginalTransform, const FTransform& NewTransform, const FPCGDeltaCreateContext& Context) const override;
	virtual FTransform GetOriginalTransform(const FConstStructView DeltaStruct) const override;
	// ~End IPCGDeltaViewportExtension interface

private:
	void HandleDeletePressed();
	TSharedRef<ITableRow> OnGenerateEditRow(TSharedPtr<FPCGPointEditDeltaEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable);
	void OnEditComponentCommitted(const FPCGDeltaKey& EntryKey, const int32 AxisIndex, const double NewValue);
	void UpdateEditDeltaLocation(const FPCGDeltaKey& DeltaKey, const FVector& NewLocation);
	void RemoveEditEntry(const FPCGDeltaKey& EntryKey);
	void RemoveAllEdits();
	void UpdateDeltaOverrideFlags();

	/** Which transform components the edit delta writes back at apply time. */
	bool bOverridePosition = true;
	bool bOverrideRotation = true;
	bool bOverrideScale = true;

	FPCGDeltaViewportContext CachedContext;
	FPCGDeltaViewportCallbacks CachedCallbacks;

	TArray<TSharedPtr<FPCGPointEditDeltaEntry>> EditEntries;
	TSharedPtr<SVerticalBox> EditListSection;
	TSharedPtr<SListView<TSharedPtr<FPCGPointEditDeltaEntry>>> EditListView;
};
