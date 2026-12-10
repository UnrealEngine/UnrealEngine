// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"
#include "Templates/AlignmentTemplates.h"
#include "VerseVM/VVMVerse.h"

#include <cstddef>
#include <cstdint>

namespace Verse
{

// Per-context bump-pointer allocator backing VStackFrame allocations. Lifetimes are
// caller-restored: the interpreter snaps SP back on Return / failure unwind.
class FStackAllocator
{
public:
	static constexpr size_t RegionSize = 8 * 1024 * 1024;

	// VFrame::IsStackFrame relies on every allocation having this alignment.
	static constexpr size_t Alignment = 16;

	FStackAllocator()
	{
		Base = static_cast<std::byte*>(FMemory::Malloc(RegionSize, Alignment));
		End = Base + RegionSize;
		Pointer = Base;
	}

	~FStackAllocator()
	{
		if (Base)
		{
			FMemory::Free(Base);
			Base = nullptr;
			End = nullptr;
			Pointer = nullptr;
		}
	}

	FStackAllocator(const FStackAllocator&) = delete;
	FStackAllocator& operator=(const FStackAllocator&) = delete;
	FStackAllocator(FStackAllocator&&) = delete;
	FStackAllocator& operator=(FStackAllocator&&) = delete;

	V_FORCEINLINE void* Allocate(size_t Size)
	{
		Size = Align(Size, Alignment);
		if (Size > static_cast<size_t>(End - Pointer))
		{
			return nullptr;
		}
		std::byte* Result = Pointer;
		Pointer += Size;
		return Result;
	}

	V_FORCEINLINE void PopTo(void* NewSP)
	{
		std::byte* Target = static_cast<std::byte*>(NewSP);
		checkSlow(Target >= Base && Target <= End);
		checkSlow(Target <= Pointer);
		Pointer = Target;
	}

	V_FORCEINLINE void* GetPointer() const { return Pointer; }

	V_FORCEINLINE bool Contains(const void* P) const
	{
		const uintptr_t Address = reinterpret_cast<uintptr_t>(P);
		return Address >= reinterpret_cast<uintptr_t>(Base) && Address < reinterpret_cast<uintptr_t>(End);
	}

	V_FORCEINLINE size_t GetUsedBytes() const
	{
		return static_cast<size_t>(Pointer - Base);
	}

	V_FORCEINLINE bool IsEmpty() const
	{
		return Pointer == Base;
	}

private:
	std::byte* Base = nullptr;
	std::byte* End = nullptr;
	std::byte* Pointer = nullptr;
};

} // namespace Verse

#endif // WITH_VERSE_VM
