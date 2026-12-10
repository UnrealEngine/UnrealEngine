// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointer.h"

class FUniqueNetId;
struct FUniqueNetIdWrapper;

using FUniqueNetIdPtr = TSharedPtr<const FUniqueNetId>;
using FUniqueNetIdRef = TSharedRef<const FUniqueNetId>;
using FUniqueNetIdWeakPtr = TWeakPtr<const FUniqueNetId>;

struct FUniqueNetIdKeyFuncs;
using FUniqueNetIdSet = TSet<FUniqueNetIdRef, FUniqueNetIdKeyFuncs>;

template <typename ValueType>
struct TUniqueNetIdMapKeyFuncs;
template <typename ValueType>
using TUniqueNetIdMap = TMap<FUniqueNetIdRef, ValueType, FDefaultSetAllocator, TUniqueNetIdMapKeyFuncs<ValueType>>;
