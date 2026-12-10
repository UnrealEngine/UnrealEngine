// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/ContainerHelpers.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/CompactHashTable.h"
#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"

void UE::Core::Private::OnInvalidArrayNum(unsigned long long NewNum)
{
	UE_LOGF(LogCore, Fatal, "Trying to resize TArray to an invalid size of %llu", NewNum);
	for (;;);
}

void UE::Core::Private::OnInvalidSetNum(unsigned long long NewNum)
{
	UE_LOGF(LogCore, Fatal, "Trying to resize TSet to an invalid size of %llu", NewNum);
	for (;;);
}

#if DO_CHECK

[[noreturn]] UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static void ReportInvalidContainerIndex(long long Index, long long Num, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format)
{
	FDebug::AssertFailed("(Index >= 0) & (Index < ArrayNum)", File, Line, ProgramCounter, Format, Index, Num);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidArrayIndex(int32 Index, int32 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld into an array of size %lld"));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidArrayIndex(int64 Index, int64 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld into an array of size %lld"));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::ArrayView::Private::OnInvalidArrayViewIndex(int32 Index, int32 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld from an array of size %lld"));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::ArrayView::Private::OnInvalidArrayViewIndex(int64 Index, int64 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld from an array of size %lld"));
}

[[noreturn]] UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static void ReportInvalidArrayViewNum(long long Num, void* ProgramCounter)
{
	FDebug::AssertFailed("(ArrayNum >= 0) & (ArrayNum <= TNumericLimits<SizeType>::Max())", __FILE__, __LINE__, ProgramCounter, TEXT("Invalid array view size: %lld"), Num);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::ArrayView::Private::OnInvalidArrayViewNum(int32 Num)
{
	ReportInvalidArrayViewNum(Num, PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::ArrayView::Private::OnInvalidArrayViewNum(int64 Num)
{
	ReportInvalidArrayViewNum(Num, PLATFORM_RETURN_ADDRESS());
}

[[noreturn]] UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static void ReportInvalidArrayRange(long long Index, long long Count, long long Num, const ANSICHAR* File, int32 Line, void* ProgramCounter)
{
	FDebug::AssertFailed(
		"(Count >= 0) & (Index >= 0) & (Index + Count <= ArrayNum)", File, Line, ProgramCounter,
		TEXT("Array range out of bounds: index %lld and length %lld into an array of size %lld"),
		Index, Count, Num);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidArrayRange(int32 Index, int32 Count, int32 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidArrayRange(Index, Count, Num, File, Line, PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidArrayRange(int64 Index, int64 Count, int64 Num, const ANSICHAR* File, int32 Line)
{
	ReportInvalidArrayRange(Index, Count, Num, File, Line, PLATFORM_RETURN_ADDRESS());
}

[[noreturn]] UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static void ReportInvalidArrayAddress(const void* Addr, const void* Data, long long Max, long long Num, SIZE_T ElementSize, const ANSICHAR* File, int32 Line, void* ProgramCounter)
{
	FDebug::AssertFailed(
		"Addr < GetData() || Addr >= (GetData() + ArrayMax)", File, Line, ProgramCounter,
		TEXT("Attempting to use a container element (%p) which already comes from the container being modified (%p, ArrayMax: %lld, ArrayNum: %lld, SizeofElement: %zu)!"),
		Addr, Data, Max, Num, ElementSize);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidArrayAddress(const void* Addr, const void* Data, int32 Max, int32 Num, SIZE_T ElementSize, const ANSICHAR* File, int32 Line)
{
	ReportInvalidArrayAddress(Addr, Data, Max, Num, ElementSize, File, Line, PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidArrayAddress(const void* Addr, const void* Data, int64 Max, int64 Num, SIZE_T ElementSize, const ANSICHAR* File, int32 Line)
{
	ReportInvalidArrayAddress(Addr, Data, Max, Num, ElementSize, File, Line, PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::CompactHashTable::Private::OnLookupEntryNotFound(const TCHAR* Context)
{
	FDebug::AssertFailed("false", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Failed to find lookup entry from set from: %s."), Context);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::CompactHashTable::Private::OnInvalidTypeSize()
{
	FDebug::AssertFailed("!\"Enclosing block should never be called\"", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Invalid compact hash table index type size."));
}

#endif // DO_CHECK
