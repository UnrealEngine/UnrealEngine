// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/NotNull.h"

#include "CoreGlobals.h"
#include "Serialization/Archive.h"

#include <type_traits>
#include <utility>

namespace UE::NotNull::Private::Tests
{
	struct FMoveOnly
	{
		FMoveOnly(FMoveOnly&&) = default;
		FMoveOnly(const FMoveOnly&) = delete;
	};
}

// NotNullGet returns a const reference to the inner value for lvalues and the inner value by value for rvalues, whether
// or not the wrapper is enabled, so that move-only types can be accessed and binding the result to a reference never
// refers to an expiring argument.
static_assert(std::is_same_v<decltype(NotNullGet(std::declval<      TNotNull<int*>& >())), int* const&>);
static_assert(std::is_same_v<decltype(NotNullGet(std::declval<const TNotNull<int*>& >())), int* const&>);
static_assert(std::is_same_v<decltype(NotNullGet(std::declval<      TNotNull<int*>&&>())), int*>);
static_assert(std::is_same_v<decltype(NotNullGet(std::declval<const TNotNull<int*>&&>())), int*>);
static_assert(std::is_same_v<decltype(NotNullGet(std::declval<TNotNull<UE::NotNull::Private::Tests::FMoveOnly>& >())), const UE::NotNull::Private::Tests::FMoveOnly&>);
static_assert(std::is_same_v<decltype(NotNullGet(std::declval<TNotNull<UE::NotNull::Private::Tests::FMoveOnly>&&>())), UE::NotNull::Private::Tests::FMoveOnly>);

#if UE_ENABLE_NOTNULL_WRAPPER && DO_CHECK

FORCENOINLINE void UE::NotNull::Private::ReportNotNullPtr()
{
	UE_LOGF(LogCore, Fatal, "Null assigned to TNotNull");
	for (;;);
}

FORCENOINLINE void UE::NotNull::Private::CheckLoadingNotNullPtr(FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		UE_LOGF(LogCore, Fatal, "Null assigned to TNotNull while reading from archive '%ls'", *Ar.GetArchiveName());
	}
}

#endif // UE_ENABLE_NOTNULL_WRAPPER && DO_CHECK
