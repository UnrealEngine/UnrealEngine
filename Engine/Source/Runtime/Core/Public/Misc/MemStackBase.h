// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformMath.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/UnrealTemplate.h"

// Enums for specifying memory allocation type.
enum EMemZeroed
{
	MEM_Zeroed = 1
};


enum EMemOned
{
	MEM_Oned = 1
};


/**
 * Simple linear-allocation memory stack.
 * Items are allocated via PushBytes() or the specialized operator new()s.
 * Items are freed en masse by using FMemMark to Pop() them.
 **/
class FMemStackBase
{
public:
	enum class EPageSize : uint8
	{
		// Small pages are allocated unless the allocation requires a larger page.
		Small,

		// Large pages are always allocated.
		Large
	};

	CORE_API FMemStackBase(EPageSize PageSize = EPageSize::Small);

	FMemStackBase(const FMemStackBase&) = delete;
	FMemStackBase(FMemStackBase&& Other)
	{
		*this = MoveTemp(Other);
	}

	FMemStackBase& operator=(FMemStackBase&& Other)
	{
		FreeChunks(nullptr);
		Top = Other.Top;
		End = Other.End;
		TopChunk = Other.TopChunk;
		TopMark = Other.TopMark;
		NumMarks = Other.NumMarks;
		bShouldEnforceAllocMarks = Other.bShouldEnforceAllocMarks;
		Other.Top = nullptr;
		Other.End = nullptr;
		Other.TopChunk = nullptr;
		Other.NumMarks = 0;
		Other.bShouldEnforceAllocMarks = false;
		return *this;
	}

	~FMemStackBase()
	{
		check((GIsCriticalError || !NumMarks));
		FreeChunks(nullptr);
	}

	UE_FORCEINLINE_HINT uint8* PushBytes(size_t AllocSize, size_t Alignment)
	{
		return (uint8*)Alloc(AllocSize, FMath::Max(AllocSize >= 16 ? (size_t)16 : (size_t)8, Alignment));
	}

	inline bool CanFitInPage(size_t AllocSize, size_t Alignment) const
	{
		const uint8* Result = Align(Top, Alignment);
		const uint8* NewTop = Result + AllocSize;
		return NewTop <= End;
	}

	inline void* Alloc(size_t AllocSize, size_t Alignment)
	{
		// Debug checks.
		checkSlow(AllocSize>=0);
		checkSlow((Alignment&(Alignment-1))==0);
		checkSlow(Top<=End);
		check(!bShouldEnforceAllocMarks || NumMarks > 0);

		// Try to get memory from the current chunk.
		uint8* Result = Align( Top, Alignment );
		uint8* NewTop = Result + AllocSize;

		// Make sure we didn't overflow.
		if ( NewTop <= End )
		{
			Top	= NewTop;
		}
		else
		{
			// We'd pass the end of the current chunk, so allocate a new one.
			AllocateNewChunk( AllocSize + Alignment );
			Result = Align( Top, Alignment );
			NewTop = Result + AllocSize;
			Top = NewTop;
		}
		return Result;
	}

	UE_FORCEINLINE_HINT uint8* GetTop() const
	{
		return Top;
	}

	/** return true if this stack is empty. */
	UE_FORCEINLINE_HINT bool IsEmpty() const
	{
		return TopChunk == nullptr;
	}

	inline void Flush()
	{
		check(!NumMarks);
		FreeChunks(nullptr);
	}
	UE_FORCEINLINE_HINT int32 GetNumMarks()
	{
		return NumMarks;
	}
	/** @return the number of bytes allocated for this FMemStack that are currently in use. */
	CORE_API int32 GetByteCount() const;

	// Returns true if the pointer was allocated using this allocator
	CORE_API bool ContainsPointer(const void* Pointer) const;

	// Friends.
	friend class FMemMark;
	friend void* operator new(size_t Size, FMemStackBase& Mem, int32 Count);
	friend void* operator new(size_t Size, std::align_val_t Align, FMemStackBase& Mem, int32 Count);
	friend void* operator new(size_t Size, FMemStackBase& Mem, EMemZeroed Tag, int32 Count);
	friend void* operator new(size_t Size, std::align_val_t Align, FMemStackBase& Mem, EMemZeroed Tag, int32 Count);
	friend void* operator new(size_t Size, FMemStackBase& Mem, EMemOned Tag, int32 Count);
	friend void* operator new(size_t Size, std::align_val_t Align, FMemStackBase& Mem, EMemOned Tag, int32 Count);
	friend void* operator new[](size_t Size, FMemStackBase& Mem, int32 Count);
	friend void* operator new[](size_t Size, std::align_val_t Align, FMemStackBase& Mem, int32 Count);
	friend void* operator new[](size_t Size, FMemStackBase& Mem, EMemZeroed Tag, int32 Count);
	friend void* operator new[](size_t Size, std::align_val_t Align, FMemStackBase& Mem, EMemZeroed Tag, int32 Count);
	friend void* operator new[](size_t Size, FMemStackBase& Mem, EMemOned Tag, int32 Count);
	friend void* operator new[](size_t Size, std::align_val_t Align, FMemStackBase& Mem, EMemOned Tag, int32 Count);

	// Types.
	struct FTaggedMemory
	{
		FTaggedMemory* Next;
		int32 DataSize;

		uint8 *Data() const
		{
			return ((uint8*)this) + sizeof(FTaggedMemory);
		}
	};

private:

	/**
	 * Allocate a new chunk of memory of at least MinSize size,
	 * updates the memory stack's Chunks table and ActiveChunks counter.
	 */
	CORE_API void AllocateNewChunk( int32 MinSize );

	/** Frees the chunks above the specified chunk on the stack. */
	CORE_API void FreeChunks( FTaggedMemory* NewTopChunk );

	// Variables.
	uint8*			Top = nullptr;				// Top of current chunk (Top<=End).
	uint8*			End = nullptr;				// End of current chunk.
	FTaggedMemory*	TopChunk = nullptr;			// Only chunks 0..ActiveChunks-1 are valid.

	/** The top mark on the stack. */
	class FMemMark*	TopMark = nullptr;

	/** The number of marks on this stack. */
	int32 NumMarks = 0;

	/** The page size to use when allocating. */
	EPageSize PageSize;

protected:
	bool bShouldEnforceAllocMarks = false;
};


/**
 * FMemMark marks a top-of-stack position in the memory stack.
 * When the marker is constructed or initialized with a particular memory 
 * stack, it saves the stack's current position. When marker is popped, it
 * pops all items that were added to the stack subsequent to initialization.
 */
class FMemMark
{
public:
	// Constructors.
	FMemMark(FMemStackBase& InMem)
	:	Mem(InMem)
	,	Top(InMem.Top)
	,	SavedChunk(InMem.TopChunk)
	,	bPopped(false)
	,	NextTopmostMark(InMem.TopMark)
	{
		Mem.TopMark = this;

		// Track the number of outstanding marks on the stack.
		Mem.NumMarks++;
	}

	/** Destructor. */
	~FMemMark()
	{
		Pop();
	}

	/** Free the memory allocated after the mark was created. */
	void Pop()
	{
		if(!bPopped)
		{
			check(Mem.TopMark == this);
			bPopped = true;

			// Track the number of outstanding marks on the stack.
			--Mem.NumMarks;

			// Unlock any new chunks that were allocated.
			if( SavedChunk != Mem.TopChunk )
			{
				Mem.FreeChunks( SavedChunk );
			}

			// Restore the memory stack's state.
			Mem.Top = Top;
			Mem.TopMark = NextTopmostMark;

			// Ensure that the mark is only popped once by clearing the top pointer.
			Top = nullptr;
		}
	}

private:

	// Implementation variables.
	FMemStackBase& Mem;
	uint8* Top;
	FMemStackBase::FTaggedMemory* SavedChunk;
	bool bPopped;
	FMemMark* NextTopmostMark;
};
