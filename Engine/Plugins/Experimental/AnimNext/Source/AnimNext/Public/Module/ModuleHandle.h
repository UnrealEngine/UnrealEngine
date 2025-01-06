// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextPoolHandle.h"

struct FAnimNextModuleInstance;

namespace UE::AnimNext
{

// Opaque handle representing a module instance
using FModuleHandle = TPoolHandle<FAnimNextModuleInstance>;

}