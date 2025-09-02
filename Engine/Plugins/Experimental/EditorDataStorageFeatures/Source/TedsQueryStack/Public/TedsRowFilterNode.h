// Copyright Epic Games, Inc. All Rights Reserved
 
#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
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
		template<typename FilterFunction>
		FRowFilterNode(ICoreProvider* Storage, const TSharedPtr<IRowNode>& ParentRowNode, ICoreProvider::EFilterOptions Options, 
			FilterFunction&& Filter)
			: Storage(Storage)
			, Filter(Queries::BuildQueryFunction<bool>(Forward<FilterFunction>(Filter)))
			, ParentRowNode(ParentRowNode)
			, CachedParentRevisionID(ParentRowNode->GetRevision())
			, Options(Options)
		{
		}

		template<typename FilterFunction>
		FRowFilterNode(ICoreProvider* Storage, const TSharedPtr<IRowNode>& ParentRowNode, FilterFunction&& Filter)
			: Storage(Storage)
			, Filter(Queries::BuildQueryFunction<bool>(Forward<FilterFunction>(Filter)))
			, ParentRowNode(ParentRowNode)
			, CachedParentRevisionID(ParentRowNode->GetRevision())
			, Options(ICoreProvider::EFilterOptions::Inclusive)
		{
		}

		virtual ~FRowFilterNode() override = default;

		TEDSQUERYSTACK_API virtual FRowHandleArrayView GetRows() const override;
		TEDSQUERYSTACK_API virtual FRowHandleArray& GetMutableRows() override;
		TEDSQUERYSTACK_API virtual RevisionId GetRevision() const override;
		TEDSQUERYSTACK_API virtual void Update() override;
		
		/** Call this when external inputs into the filter, such as search strings or filtering groups, have been updated. */
		TEDSQUERYSTACK_API void ForceRefresh();

	private:
		ICoreProvider* Storage;
		Queries::TQueryFunction<bool> Filter;
		FRowHandleArray Rows;
		TSharedPtr<IRowNode> ParentRowNode;
		RevisionId CachedParentRevisionID;
		ICoreProvider::EFilterOptions Options;
	};
}
