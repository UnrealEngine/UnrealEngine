// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#pragma once

#include "Containers/Map.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
#include "Misc/Optional.h"
#include "TedsQueryStackInterfaces.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::QueryStack
{
	/**
	 * Query stack node that filters out rows based on the provided filter.
	 * Performance-wise this will be slower than using filters on queries, but this node can be used when using
	 * query level filters is not possible.
	 */
	class FRowFilterNode final : public IRowNode
	{
	public:
		FRowFilterNode(ICoreProvider* Storage, const TSharedPtr<IRowNode>& ParentRowNode, ICoreProvider::EFilterOptions Options, 
			const Queries::TConstQueryFunction<bool>& Filter)
			: Storage(Storage)
			, Filter(Filter)
			, ParentRowNode(ParentRowNode)
			, Options(Options)
		{
		}
    
		FRowFilterNode(ICoreProvider* Storage, const TSharedPtr<IRowNode>& ParentRowNode, const Queries::TConstQueryFunction<bool>& Filter)
			: FRowFilterNode(
				Storage, 
				ParentRowNode, 
				ICoreProvider::EFilterOptions::Default, 
				Filter)
		{}
            
		/*
		 * Require that the template type cannot already be a TConstQueryFunction so it will pass to the defined constructor instead of this one.
		 */
		template< typename FilterFunction UE_REQUIRES(
			!std::is_same_v<std::remove_cvref_t<FilterFunction>, Queries::TConstQueryFunction<bool>>) >
		FRowFilterNode(ICoreProvider* Storage, const TSharedPtr<IRowNode>& ParentRowNode, ICoreProvider::EFilterOptions Options, 
			FilterFunction&& Filter)
			: FRowFilterNode(
				Storage, 
				ParentRowNode, 
				Options, 
				Queries::BuildConstQueryFunction<bool>(Forward<FilterFunction>(Filter)))
		{}

		/*
		 * Require that the template type cannot already be a TConstQueryFunction so it will pass to the defined constructor instead of this one.
		 */
		template< typename FilterFunction UE_REQUIRES(
			!std::is_same_v<std::remove_cvref_t<FilterFunction>, Queries::TConstQueryFunction<bool>>) >
		FRowFilterNode(ICoreProvider* Storage, const TSharedPtr<IRowNode>& ParentRowNode, FilterFunction&& Filter)
			: FRowFilterNode(
				Storage, 
				ParentRowNode, 
				ICoreProvider::EFilterOptions::Default, 
				Queries::BuildConstQueryFunction<bool>(Forward<FilterFunction>(Filter)))
		{}

		virtual ~FRowFilterNode() override = default;

		TEDSQUERYSTACK_API virtual FRowHandleArrayView GetRows() const override;
		TEDSQUERYSTACK_API virtual FRowHandleArray& GetMutableRows() override;
		TEDSQUERYSTACK_API virtual RevisionId GetRevision() const override;
		TEDSQUERYSTACK_API virtual void VisitParents(ParentListCallback Callback) override;

		/** Call this when external inputs into the filter, such as search strings or filtering groups, have been updated. */
		TEDSQUERYSTACK_API void ForceRefresh();

		/**
		 * When incremental, a change to the parent only filters the rows that weren't in it before, instead of every row.
		 * The other rows keep the result of the last time they were filtered, so the owner has to call RefreshRows for rows whose result
		 * may have changed, or ForceRefresh when that's every row. Off by default.
		 *
		 * Each change to the parent still goes through all of the parent's rows once to carry their results over. That isn't spread over
		 * several updates (see SetMaxFrameDuration), so for a very large parent that changes often it can use up the time an update has
		 * and hold the filtering back. A warning is logged the first time that happens.
		 *
		 * The filter has to return a result for every row it's given. A filter that stops early with EFlowControl::Break leaves the rows
		 * after that one recorded as not passing, and they aren't filtered again until they're refreshed.
		 */
		TEDSQUERYSTACK_API void SetIncremental(bool bInIncremental);

		/** Filters the given rows again on the next update. Only needed when the node is incremental. */
		TEDSQUERYSTACK_API void RefreshRows(FRowHandleArrayView InRows);

		/** Whether a filtering pass spread over several updates is under way. */
		TEDSQUERYSTACK_API bool IsFiltering() const;

		/**
		 * How far the filtering spread over several updates has got, from 0 to 1.
		 */
		TEDSQUERYSTACK_API TOptional<float> GetFilterProgress() const;

		/**
		 * Spreads the filtering of the parent's rows over several updates.
		 * Zero, the default, filters every row within a single update. Can't be negative.
		 */
		TEDSQUERYSTACK_API void SetMaxFrameDuration(FTimespan InMaxFrameDuration);

		/**
		 * Sets how often the rows found so far are published while the filtering is spread over several updates.
		 * Has to be above zero. Defaults to half a second.
		 */
		TEDSQUERYSTACK_API void SetPublishInterval(FTimespan InPublishInterval);

	protected:
		TEDSQUERYSTACK_API virtual void Update(FTimespan AllottedTime) override;

	private:
		void StartSpreadPass();
		void FilterNextRows(FTimespan StepDuration, uint64 StepStartCycles);
		void ResetSpreadPass();
		// Appends the rows that pass the filter to OutPassed, in the order of InRows. When incremental, only rows without a known result are filtered.
		void FilterRows(FRowHandleArray& OutPassed, FRowHandleArrayView InRows);

		ICoreProvider* Storage;
		Queries::TConstQueryFunction<bool> Filter;
		FRowHandleArray Rows;
		// Rows accepted so far by a filtering pass that is spread over several updates.
		FRowHandleArray PendingRows;
		// The parent's rows as they were when a spread-out filtering pass started.
		FRowHandleArray ParentRowsSnapshot;
		TSharedPtr<IRowNode> ParentRowNode;
		RevisionId CachedParentRevisionID = TNumericLimits<RevisionId>::Max();
		RevisionId Revision = UninitializedRevisionId;
		FTimespan MaxFrameDuration = FTimespan::Zero();
		FTimespan PublishInterval = FTimespan::FromSeconds(0.5);
		uint64 LastPublishCycles = 0;
		// The next snapshot row to filter, or INDEX_NONE when no spread-out filtering pass is under way.
		int32 NextParentRowIndex = INDEX_NONE;
		// Whether each of the parent's rows passed the filter when it was last filtered. Only used when incremental.
		TMap<RowHandle, bool> RowResults;
		ICoreProvider::EFilterOptions Options;
		bool bHasDeferredFirstPass = false;
		bool bIncremental = false;
		bool bHasWarnedAboutSlowIncrementalUpdate = false;
	};
}
