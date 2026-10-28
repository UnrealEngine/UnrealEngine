// Copyright Epic Games, Inc. All Rights Reserved.

namespace UE::Editor::DataStorage::Queries
{
	template<int32 InlineSize>
	FRowSplit<InlineSize>::FRowSplit(const FMassEntityManager& EntityManager, FRowHandleArrayView Rows)
	{
		for (RowHandle Row : Rows)
		{
			const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(Row.AsNumber());
			if (EntityManager.IsEntityActive(Entity))
			{
				ActiveRows.Add(Row);
			}
			else if (EntityManager.IsEntityValid(Entity))
			{
				DeferredRows.Add(Row);
			}
		}
		// Partitioning preserves relative order and cannot introduce duplicates, so both claims carry
		// over to each partition.
		Flags = FRowHandleArrayView::EFlags::None;
		if (Rows.IsSorted())
		{
			Flags |= FRowHandleArrayView::EFlags::IsSorted;
		}
		if (Rows.IsUnique())
		{
			Flags |= FRowHandleArrayView::EFlags::IsUnique;
		}
	}

	template<int32 InlineSize>
	FRowHandleArrayView FRowSplit<InlineSize>::GetActiveView() const
	{
		return FRowHandleArrayView(ActiveRows.GetData(), ActiveRows.Num(), Flags);
	}

	template<int32 InlineSize>
	FRowHandleArrayView FRowSplit<InlineSize>::GetDeferredView() const
	{
		return FRowHandleArrayView(DeferredRows.GetData(), DeferredRows.Num(), Flags);
	}
} // namespace UE::Editor::DataStorage::Queries
