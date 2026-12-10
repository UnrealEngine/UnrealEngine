// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SFileActivityTableTreeView.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/LoadTimeProfiler.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/TimingProfiler/TimingProfilerManager.h"

#define LOCTEXT_NAMESPACE "UE::Insights::FileActivityProfiler"

namespace UE::Insights::FileActivityProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

void SFileActivityTableTreeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SUntypedTableTreeView::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (!IsRunning())
	{
		UpdateSourceTableForSelection(false);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SFileActivityTableTreeView::Reset()
{
	QueryStartTime = 0.0;
	QueryEndTime = 0.0;

	// Rows reference strings owned by the session they were built from, so drop the table before the base
	// class rebuilds from it. Reset is called on session change, when those strings are being freed.
	UpdateSourceTable(nullptr);

	SUntypedTableTreeView::Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SFileActivityTableTreeView::UpdateSourceTableForSelection(bool bForceUpdate)
{
	using namespace UE::Insights::TimingProfiler;

	const double NewQueryStartTime = FTimingProfilerManager::Get()->GetSelectionStartTime();
	const double NewQueryEndTime = FTimingProfilerManager::Get()->GetSelectionEndTime();

	if (!bForceUpdate && NewQueryStartTime == QueryStartTime && NewQueryEndTime == QueryEndTime)
	{
		return;
	}

	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	if (!Session.IsValid())
	{
		// Leave the cached range untouched so the next tick retries this selection.
		return;
	}

	TSharedPtr<TraceServices::IUntypedTable> SourceTable;
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

		const TraceServices::IFileActivityProvider* FileActivityProvider = TraceServices::ReadFileActivityProvider(*Session.Get());
		if (!FileActivityProvider)
		{
			return;
		}

		TraceServices::ITable<TraceServices::FFileActivityTableRow>* FileActivityTable =
			FileActivityProvider->CreateFileActivityTable(NewQueryStartTime, NewQueryEndTime);
		SourceTable = MakeShareable(FileActivityTable);
	}

	QueryStartTime = NewQueryStartTime;
	QueryEndTime = NewQueryEndTime;

	UpdateSourceTable(SourceTable);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::FileActivityProfiler

#undef LOCTEXT_NAMESPACE
