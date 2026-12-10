// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// TraceInsights
#include "Insights/Table/Widgets/SSessionTableTreeView.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTable.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class SThreadTableTreeView : public SSessionTableTreeView
{
public:
	/** Default constructor. */
	SThreadTableTreeView();

	/** Virtual destructor. */
	virtual ~SThreadTableTreeView();

	SLATE_BEGIN_ARGS(SThreadTableTreeView) {}
	SLATE_END_ARGS()

	/**
	 * Construct this widget
	 * @param InArgs - The declaration data for this widget
	 */
	void Construct(const FArguments& InArgs, TSharedPtr<FThreadTable> InTablePtr);

	TSharedPtr<FThreadTable> GetThreadTable() { return StaticCastSharedPtr<FThreadTable>(GetTable()); }
	const TSharedPtr<FThreadTable> GetThreadTable() const { return StaticCastSharedPtr<FThreadTable>(GetTable()); }

	virtual void Reset() override;

	/**
	 * Ticks this widget.  Override in derived classes, but always call the parent implementation.
	 *
	 * @param  AllottedGeometry The space allotted for this widget
	 * @param  InCurrentTime  Current absolute real time
	 * @param  InDeltaTime  Real time passed since last tick
	 */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/**
	 * Rebuilds the tree (if necessary).
	 * @param bResync - If true, it forces a resync even if the list did not changed since last sync.
	 */
	virtual void RebuildTree(bool bResync) override;

	void SetTracksVisibilityForSelection(bool bVisibility);

protected:
	virtual void InternalCreateGroupings() override;

private:
	void SetTracksVisibilityForNodes(const TArray<FTableTreeNodePtr>& Nodes, bool bVisibility);

private:
	/** The value of IThreadProvider::GetModCount() at the last sync. */
	uint64 LastThreadProviderModCount = 0;

	uint64 NextTimestamp = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
