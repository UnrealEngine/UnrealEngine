// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"
#include <vector>

namespace uba
{
	template<typename Value, typename Alloc = Allocator<Value>>
	using Vector = std::vector<Value, Alloc>;
}
