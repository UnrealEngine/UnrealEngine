// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformTime.h"
#include "TedsRowQueryResultsNode.h"

namespace TedsContentBrowser::Private
{
	/**
	 * The results of a query of the rows of all the levels below a folder, which can hold every row of a content source. The query
	 * runs again when its tables change, on RequestRefresh, and every RefreshIntervalSeconds: a row which moves to another parent
	 * keeps its table, but can enter or leave the results. A query of millions of rows takes seconds, so the interval grows with the
	 * time of the last run, to keep the runs which no change asks for under one twentieth of the time
	 */
	class FAllLevelQueryResultsNode final : public UE::Editor::DataStorage::QueryStack::FRowQueryResultsNode
	{
	public:
		FAllLevelQueryResultsNode(UE::Editor::DataStorage::ICoreProvider& InStorage, TSharedPtr<UE::Editor::DataStorage::QueryStack::IQueryNode> InQueryNode)
			: FRowQueryResultsNode(InStorage, MoveTemp(InQueryNode), ESyncActions::None)
		{
		}

		/** Run the query again on the next update */
		void RequestRefresh()
		{
			bIsRefreshRequested = true;
		}

		UE::Editor::DataStorage::QueryHandle GetQuery() const
		{
			return QueryNode->GetQuery();
		}

		/** The number of times the query ran */
		uint32 GetRefreshCount() const
		{
			return RefreshCount;
		}

		static constexpr double RefreshIntervalSeconds = 0.5;

	protected:
		virtual void Update(FTimespan AllottedTime) override
		{
			const uint64 NewTopologyHash = Storage.CalculateQueryTablesTopologyHash(QueryNode->GetQuery());
			const double NowSeconds = FPlatformTime::Seconds();
			const double IntervalSeconds = FMath::Max(RefreshIntervalSeconds, 20.0 * LastRefreshDurationSeconds);
			if (bIsRefreshRequested || NewTopologyHash != TopologyHash || NowSeconds - LastRefreshSeconds >= IntervalSeconds)
			{
				Refresh(AllottedTime);
				TopologyHash = NewTopologyHash;
				LastRefreshSeconds = FPlatformTime::Seconds();
				LastRefreshDurationSeconds = LastRefreshSeconds - NowSeconds;
				bIsRefreshRequested = false;
				++RefreshCount;
			}
		}

	private:
		double LastRefreshSeconds = 0.0;
		double LastRefreshDurationSeconds = 0.0;
		uint32 RefreshCount = 0;
		bool bIsRefreshRequested = true;
	};
} // namespace TedsContentBrowser::Private
