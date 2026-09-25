// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/ContainerHelpers.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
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

static bool ReportInvalidContainerIndex(long long Index, long long Num, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format)
{
	return FDebug::DebuggableAssertFailed("(Index >= 0) & (Index < ArrayNum)", File, Line, ProgramCounter, Format, Index, Num);
}

bool FORCENOINLINE UE::Core::Private::OnInvalidArrayIndex(int32 Index, int32 Num, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld into an array of size %lld"));
}

bool FORCENOINLINE UE::Core::Private::OnInvalidArrayIndex(int64 Index, int64 Num, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld into an array of size %lld"));
}

bool FORCENOINLINE UE::Core::ArrayView::Private::OnInvalidArrayViewIndex(int32 Index, int32 Num, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld from an array of size %lld"));
}

bool FORCENOINLINE UE::Core::ArrayView::Private::OnInvalidArrayViewIndex(int64 Index, int64 Num, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidContainerIndex(Index, Num, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT("Array index out of bounds: %lld from an array of size %lld"));
}

static bool ReportInvalidArrayRange(long long Index, long long Count, long long Num, const ANSICHAR* File, int32 Line, void* ProgramCounter)
{
	return FDebug::DebuggableAssertFailed(
		"(Count >= 0) & (Index >= 0) & (Index + Count <= ArrayNum)", File, Line, ProgramCounter,
		TEXT("Array range out of bounds: index %lld and length %lld into an array of size %lld"),
		Index, Count, Num);
}

bool FORCENOINLINE UE::Core::Private::OnInvalidArrayRange(int32 Index, int32 Count, int32 Num, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidArrayRange(Index, Count, Num, File, Line, PLATFORM_RETURN_ADDRESS());
}

bool FORCENOINLINE UE::Core::Private::OnInvalidArrayRange(int64 Index, int64 Count, int64 Num, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidArrayRange(Index, Count, Num, File, Line, PLATFORM_RETURN_ADDRESS());
}

static bool ReportInvalidArrayAddress(const void* Addr, const void* Data, long long Max, long long Num, SIZE_T ElementSize, const ANSICHAR* File, int32 Line, void* ProgramCounter)
{
	return FDebug::DebuggableAssertFailed(
		"Addr < GetData() || Addr >= (GetData() + ArrayMax)", File, Line, ProgramCounter,
		TEXT("Attempting to use a container element (%p) which already comes from the container being modified (%p, ArrayMax: %lld, ArrayNum: %lld, SizeofElement: %zu)!"),
		Addr, Data, Max, Num, ElementSize);
}

bool FORCENOINLINE UE::Core::Private::OnInvalidArrayAddress(const void* Addr, const void* Data, int32 Max, int32 Num, SIZE_T ElementSize, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidArrayAddress(Addr, Data, Max, Num, ElementSize, File, Line, PLATFORM_RETURN_ADDRESS());
}

bool FORCENOINLINE UE::Core::Private::OnInvalidArrayAddress(const void* Addr, const void* Data, int64 Max, int64 Num, SIZE_T ElementSize, const ANSICHAR* File, int32 Line)
{
	return ReportInvalidArrayAddress(Addr, Data, Max, Num, ElementSize, File, Line, PLATFORM_RETURN_ADDRESS());
}

#endif // DO_CHECK
