// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "QueryStack/TedsAssetClassRowNode.h"

#include "TedsAssetDataColumns.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Elements/Framework/TypedElementConcurrentRowHandleCollector.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TedsQueryNode.h"
#include "Templates/SharedPointer.h"

namespace UE::Editor::AssetData
{
	using namespace UE::Editor::DataStorage;

	static TSharedPtr<QueryStack::IQueryNode> MakeAssetClassQuery(ICoreProvider& Storage)
	{
		using namespace UE::Editor::DataStorage::Queries;

		return MakeShared<QueryStack::FQueryNode>(Storage,
			Select()
				.ReadOnly<FAssetClassColumn>()
			.Where()
				.All<FAssetTag>()
			.Compile());
	}

	static TSet<FTopLevelAssetPath> GetClassesWithDerived(const TArray<FTopLevelAssetPath>& RootClasses)
	{
		TSet<FTopLevelAssetPath> Classes;
		if (!RootClasses.IsEmpty())
		{
			IAssetRegistry::GetChecked().GetDerivedClassNames(RootClasses, TSet<FTopLevelAssetPath>(), Classes);
		}
		return Classes;
	}

	FAssetClassRowNode::FAssetClassRowNode(ICoreProvider& Storage, const TArray<FTopLevelAssetPath>& RootClasses)
		: FRowQueryResultsNode(Storage, MakeAssetClassQuery(Storage), ESyncActions::None)
		, AssetClasses(GetClassesWithDerived(RootClasses))
	{
		Refresh();
	}

	void FAssetClassRowNode::RefreshInternal(FTimespan AllottedTime, FRowHandleArray& TargetRows)
	{
		using namespace UE::Editor::DataStorage::Queries;

		TRACE_CPUPROFILER_EVENT_SCOPE_STR("[TEDS] FAssetClassRowNode Refresh");

		if (AssetClasses.IsEmpty())
		{
			return;
		}

		// The callback runs on worker threads, so it only reads the class column against the fixed class set.
		FConcurrentRowHandleSetCollector Collector;
		Storage.RunQuery(QueryNode->GetQuery(),
			ERunQueryFlags::ParallelizeChunks | ERunQueryFlags::AutoBalanceParallelChunkProcessing |
			ERunQueryFlags::AllowBoundQueries | ERunQueryFlags::IgnoreActiveState,
			[this, &Collector](TQueryContext<CurrentBatchInfo> QueryContext)
			{
				const FAssetClassColumn* ClassColumn = static_cast<const FAssetClassColumn*>(QueryContext.GetColumnBatchAddress(FAssetClassColumn::StaticStruct()));
				if (ClassColumn == nullptr)
				{
					return;
				}

				FRowHandleArray Matches;
				for (RowHandle Row : QueryContext.GetBatchRowHandles())
				{
					if (AssetClasses.Contains(ClassColumn->ClassPath))
					{
						Matches.Add(Row, FRowHandleArray::EFlags::IsUnique);
					}
					++ClassColumn;
				}
				if (!Matches.IsEmpty())
				{
					Collector.Append(MoveTemp(Matches));
				}
			});

		Collector.Collect(TargetRows);
	}
} // namespace UE::Editor::AssetData
