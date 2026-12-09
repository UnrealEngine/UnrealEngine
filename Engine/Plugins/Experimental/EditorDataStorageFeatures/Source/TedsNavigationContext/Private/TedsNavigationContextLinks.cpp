// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsNavigationContextLinks.h"

#include "TedsNavigationContext.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::DataStorage::NavigationContext
{

ELinkDirectionSet DirectionToDirections(ELinkDirection Direction)
{
	switch (Direction)
	{
	case ELinkDirection::Previous:
		return ELinkDirectionSet::Previous;
	case ELinkDirection::Next:
		return ELinkDirectionSet::Next;
	default:
		return ELinkDirectionSet::None;
	}
}

int32 ForEachLinkedRow(RowHandle StartRow, const FLinkResolver& Resolver, const FLinkVisitor& Visitor, const FLinkTraversalOptions& Options)
{
	TOptional<FNavigationHistoryLinkColumn> StartLink = Resolver(StartRow);
	if (!StartLink.IsSet())
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Could not find a FNavigationHistoryLinkColumn on %llu", StartRow.AsNumber());
		return 0;
	}

	int32 VisitCount = 0;

	if (Options.bIncludeStartRow)
	{
		Visitor(StartRow);
		++VisitCount;
	}

	auto Walk = [&Resolver, &Visitor, &VisitCount](RowHandle Row, bool bFollowNext)
	{
		TOptional<FNavigationHistoryLinkColumn> Link;
		
		auto Update = [&Link, &Resolver](RowHandle Row)
		{
			Link = Resolver(Row);
			return Link.IsSet();
		};
		
		while (Row != InvalidRowHandle && Update(Row))
		{
			Visitor(Row);
			++VisitCount;

			Row = bFollowNext ? Link->Next : Link->Previous;
		}
	};

	if (EnumHasAnyFlags(Options.Directions, ELinkDirectionSet::Previous))
	{
		Walk(StartLink->Previous, /*bFollowNext*/ false);
	}

	if (EnumHasAnyFlags(Options.Directions, ELinkDirectionSet::Next))
	{
		Walk(StartLink->Next, /*bFollowNext*/ true);
	}

	return VisitCount;
}

int32 RemoveLinkedRows(ICoreProvider& DataStorage, RowHandle StartRow, const FLinkTraversalOptions& Options)
{
	if (!DataStorage.IsRowAvailable(StartRow))
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Requested removal of linked rows from an invalid starting place.");
		return INDEX_NONE;
	}
	
	return ForEachLinkedRow(StartRow,
		[&DataStorage](RowHandle Row) -> TOptional<FNavigationHistoryLinkColumn>
		{
			if (!DataStorage.IsRowAvailable(Row))
			{
				return {};
			}
			if (const FNavigationHistoryLinkColumn* Link = DataStorage.GetColumn<FNavigationHistoryLinkColumn>(Row))
			{
				return *Link;
			}
			return {};
		},
		[&DataStorage](RowHandle Row)
		{
			UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Removing linked view scope %llu", Row.AsNumber());
			DataStorage.RemoveRow(Row);
		},
		Options
	);
}

RowHandle GetLinkedRow(ICoreProvider& DataStorage, RowHandle Row, ELinkDirection Direction)
{
	if (!DataStorage.IsRowAvailable(Row))
	{
		return InvalidRowHandle;
	}

	if (const FNavigationHistoryLinkColumn* Link = DataStorage.GetColumn<FNavigationHistoryLinkColumn>(Row))
	{
		const RowHandle Result = Direction == ELinkDirection::Previous ? Link->Previous : Link->Next;
		if (DataStorage.IsRowAvailable(Result))
		{
			return Result;
		}
	}

	return InvalidRowHandle;
}

}
