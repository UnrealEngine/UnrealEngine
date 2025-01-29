// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstddef>

namespace AutoRTFM
{

namespace ExternAPIDefaults
{
void* Allocate(size_t Size, size_t Alignment);
void* Reallocate(void* Pointer, size_t Size, size_t Alignment);
void* AllocateZeroed(size_t Size, size_t Alignment);
void Free(void* Pointer);
};

using FAllocateFn = decltype(ExternAPIDefaults::Allocate)*;
using FReallocateFn = decltype(ExternAPIDefaults::Reallocate)*;
using FFreeFn = decltype(ExternAPIDefaults::Free)*;

extern FAllocateFn Allocate;
extern FReallocateFn Reallocate;
extern FAllocateFn AllocateZeroed;
extern FFreeFn Free;

} // namespace AutoRTFM

