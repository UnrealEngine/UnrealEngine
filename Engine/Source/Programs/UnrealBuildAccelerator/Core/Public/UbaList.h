// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"
#include <list>

namespace uba
{
	template<typename Value, typename Alloc = Allocator<Value>>
	using List = std::list<Value, Alloc>;
}
