// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// IWYU pragma: begin_exports

#include "VerseVM/VVMNativeTuple.h"

namespace verse {

template<typename... Types>
using tuple = ::Verse::TNativeTuple<Types...>;

}  // namespace verse

// IWYU pragma: end_exports
