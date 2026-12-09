// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

struct FNavigationEventRow;

using SNavigationEventTableRow = STableRow<TSharedPtr<FNavigationEventRow>>;
using SNavigationEventList = SListView<TSharedPtr<FNavigationEventRow>>;
