// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Algo/HeapRemoveAt.h"
#include "Misc/AssertionMacros.h"

#if DO_CHECK

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnHeapPushEmptyRange()
{
	FDebug::AssertFailed("Num > 0", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Algo::HeapPush called on an empty range"));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnHeapPopEmptyRange()
{
	FDebug::AssertFailed("Num > 0", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Algo::HeapPop called on an empty range"));
}

[[noreturn]] UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static void ReportInvalidHeapRemoveAtIndex(long long Index, long long Num, const ANSICHAR* File, int32 Line, void* ProgramCounter)
{
	FDebug::AssertFailed("(Index >= 0) & (Index < Num)", File, Line, ProgramCounter, TEXT("Algo::HeapRemoveAt index out of bounds: %lld into a heap of size %lld"), Index, Num);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnHeapRemoveAtInvalidIndex(int32 Index, int32 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidHeapRemoveAtIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnHeapRemoveAtInvalidIndex(int64 Index, int64 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidHeapRemoveAtIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS());
}

#endif // DO_CHECK
