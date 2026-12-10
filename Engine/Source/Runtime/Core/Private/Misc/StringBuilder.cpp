// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/StringBuilder.h"

#include "CoreGlobals.h"
#include "HAL/UnrealMemory.h"
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"

template <typename C>
TStringBuilderBase<C>::~TStringBuilderBase()
{
	if (bIsDynamic)
	{
		FreeBuffer(Base);
	}
}

template <typename C>
void TStringBuilderBase<C>::Extend(int32 ExtraCapacity)
{
	UE_CLOGFMT(bIsExternal, LogCore, Fatal,
		"Extending the capacity of an external string builder is not supported. "
		"Size = {Size:L} Capacity = {Capacity:L} ExtraCapacity = {ExtraCapacity:L}.",
		Len(), int32(End - Base), ExtraCapacity);

	const int32 Pos = Len();
	UE_CLOGFMT(ExtraCapacity > MAX_int32 - Pos, LogCore, Fatal,
		"String builder exceeded the maximum capacity of {MaxCapacity:L} characters. Size = {Size:L} ExtraCapacity = {ExtraCapacity:L}.",
		int32(MAX_int32), Pos, ExtraCapacity);

	const int32 NewCapacity = (int32)FMath::Clamp<uint64>(FMath::RoundUpToPowerOfTwo64(Pos + ExtraCapacity), 32, MAX_int32);

	C* NewBase = (C*)AllocBuffer(NewCapacity);

	if (Pos)
	{
		FMemory::Memcpy(NewBase, Base, Pos * sizeof(C));
	}

	if (bIsDynamic)
	{
		FreeBuffer(Base);
	}

	Base		= NewBase;
	CurPos		= NewBase + Pos;
	End			= NewBase + NewCapacity;
	bIsDynamic	= true;
}

template <typename C>
inline void* TStringBuilderBase<C>::AllocBuffer(SIZE_T CharCount)
{
	return FMemory::Malloc(CharCount * sizeof(C), alignof(C));
}

template <typename C>
inline void TStringBuilderBase<C>::FreeBuffer(void* Buffer)
{
	FMemory::Free(Buffer);
}

template <typename C>
TStringBuilderBase<C>& TStringBuilderBase<C>::AppendV(const C* Fmt, va_list Args)
{
	for (;;)
	{
		const int32 RemainingSize = (int32)(End - CurPos);

		va_list ArgPack;
		va_copy(ArgPack, Args);
		const int32 RequiredSize = TCString<C>::FormatV(CurPos, RemainingSize, Fmt, ArgPack);
		va_end(ArgPack);

		if (RequiredSize < 0)
		{
			UE_DEBUG_BREAK();
			return *this;
		}

		if (RequiredSize < RemainingSize)
		{
			CurPos += RequiredSize;
			return *this;
		}

		// Space is needed for the null terminator, which is not included in RequiredSize.
		UE_CLOGFMT(RequiredSize >= MAX_int32 - Len(), LogCore, Fatal,
			"String builder exceeded the maximum capacity of {MaxCapacity:L} characters. Size = {Size:L} ExtraCapacity = {ExtraCapacity:L}.",
			int32(MAX_int32), Len(), int64(RequiredSize) + 1);

		// Total size will be rounded up to the next power of two.
		Extend(RequiredSize + 1);
	}
}

template <typename C>
TStringBuilderBase<C>& TStringBuilderBase<C>::AppendfImpl(BuilderType& Self, const C* Fmt, ...)
{
	va_list ArgPack;
	va_start(ArgPack, Fmt);
	ON_SCOPE_EXIT { va_end(ArgPack); };
	return Self.AppendV(Fmt, ArgPack);
}

// Instantiate templates once

template class TStringBuilderBase<ANSICHAR>;
template class TStringBuilderBase<UTF8CHAR>;
template class TStringBuilderBase<WIDECHAR>;
