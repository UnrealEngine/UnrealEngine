// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#define UE_API NESSENGINE_API

namespace UE::Ness
{
enum class EBindMode : uint8;
enum class EBatchType : uint8;

UE_API void BindAllTypes(EBindMode Mode, EBatchType BatchType);

}

#undef UE_API
