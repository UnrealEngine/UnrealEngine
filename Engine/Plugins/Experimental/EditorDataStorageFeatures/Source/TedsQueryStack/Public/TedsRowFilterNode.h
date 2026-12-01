// Copyright Epic Games, Inc. All Rights Reserved
 
#pragma once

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
		ICoreProvider::EFilterOptions Options;
		bool bHasDeferredFirstPass = false;
	};
}
