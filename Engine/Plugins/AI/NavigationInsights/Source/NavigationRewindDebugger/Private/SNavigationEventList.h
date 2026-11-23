// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

struct FNavigationEventRow;

using SNavigationEventTableRow = STableRow<TSharedPtr<FNavigationEventRow>>;
using SNavigationEventList = SListView<TSharedPtr<FNavigationEventRow>>;
