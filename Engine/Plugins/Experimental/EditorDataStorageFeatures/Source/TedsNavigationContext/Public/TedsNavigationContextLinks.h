// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Misc/EnumClassFlags.h"
#include "TedsNavigationContextColumns.h"
#include "Templates/Function.h"

#define UE_API TEDSNAVIGATIONCONTEXT_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	struct IQueryContext;
}

namespace UE::Editor::DataStorage::NavigationContext
{

enum class ELinkDirection
{
	Previous,
	Next
};

enum class ELinkDirectionSet : uint8
{
	None = 0,
	Previous = 1 << 0,
	Next = 1 << 1,
	Both = Previous | Next
};
ENUM_CLASS_FLAGS(ELinkDirectionSet)

ELinkDirectionSet DirectionToDirections(ELinkDirection Direction);

/**
 * Provides a copy of the link column present on the row, or unset if none could be found.
 */
using FLinkResolver = TFunctionRef<TOptional<FNavigationHistoryLinkColumn>(RowHandle Row)>;

/** Called once for every row a walk covers. */
using FLinkVisitor = TFunctionRef<void(RowHandle Row)>;

struct FLinkTraversalOptions
{
	ELinkDirectionSet Directions = ELinkDirectionSet::Both;
	bool bIncludeStartRow = true;
};

/**
 * Walks the view scope chain out of StartRow, following the requested link fields, and calls Visitor once per row.
 *
 * @param StartRow The row the walk starts from. Its links determine where each direction begins.
 * @return The number of rows Visitor was called for.
 */
UE_API int32 ForEachLinkedRow(RowHandle StartRow, const FLinkResolver& Resolver, const FLinkVisitor& Visitor, const FLinkTraversalOptions& Options = {});

/**
 * Removes Every view scope reachable from StartRow in the requested directions, including StartRow itself if set by Options.
 * @return The number of rows removed or INDEX_NONE on an error. 
 */
UE_API int32 RemoveLinkedRows(ICoreProvider& DataStorage, RowHandle StartRow, const FLinkTraversalOptions& Options = {});

/**
 * Returns the row a single step away from Row in the given direction, or InvalidRowHandle when there isn't one.
 */
UE_API RowHandle GetLinkedRow(ICoreProvider& DataStorage, RowHandle Row, ELinkDirection Direction);

}

#undef UE_API
