// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/Browser/ViewModels/Columns/ISearchableColumnBehavior.h"
#include "Templates/SharedPointerFwd.h"

namespace UE::SandboxedEditing
{
struct FFileStateItem;

/**
 * View-model logic that is implemented by columns.
 * TODO UE-358389: Add interface for sorting
 */
class IFileStateColumnBehavior : public ISearchableColumnBehavior<TSharedPtr<FFileStateItem>>
{};
}
