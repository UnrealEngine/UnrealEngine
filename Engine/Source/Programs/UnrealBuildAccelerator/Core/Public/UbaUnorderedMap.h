// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"
#include <unordered_map>
#include <unordered_set>

namespace uba
{
	template<typename Key, typename Value, typename Hash = std::hash<Key>, typename EqualTo = std::equal_to<>>
	using UnorderedMap = std::unordered_map<Key, Value, Hash, EqualTo, Allocator<std::pair<const Key, Value>>>;

	template<typename Key, typename Value, typename Hash = std::hash<Key>, typename EqualTo = std::equal_to<Key>>
	using GrowingUnorderedMap = std::unordered_map<Key, Value, Hash, EqualTo, GrowingAllocator<std::pair<const Key, Value>>>;

	template<typename Key, typename Hash = std::hash<Key>, typename EqualTo = std::equal_to<>>
	using UnorderedSet = std::unordered_set<Key, Hash, EqualTo, Allocator<Key>>;
}
