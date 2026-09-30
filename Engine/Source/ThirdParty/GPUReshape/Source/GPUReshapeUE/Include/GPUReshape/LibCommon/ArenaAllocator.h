// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ContainerAllocationPolicies.h"

inline constexpr uint32 GBitcodeArenaNarrowAlignment = 8;

struct FBitcodeArenaBlock
{
	/** Block memory */
	uint8* Data = nullptr;

	/** Block size in bytes */
	SIZE_T Bytes = 0;
};

struct FBitcodeArenaPosition
{
	/** Block the bump pointer is in */
	int32 BlockIndex = INDEX_NONE;

	/** Bump pointer within the block */
	uint8* Top = nullptr;

	/** Bytes of the blocks consumed before the block */
	SIZE_T BytesBeforeBlock = 0;
};

struct FBitcodeArena
{
	FBitcodeArena() = default;
	GPURESHAPEUE_API ~FBitcodeArena();
	
	// No move
	FBitcodeArena(const FBitcodeArena&) = delete;
	FBitcodeArena& operator=(const FBitcodeArena&) = delete;

	/** Get the thread local arena */
	static GPURESHAPEUE_API FBitcodeArena& Get();

	UE_FORCEINLINE_HINT uint8* Allocate(SIZE_T Bytes, uint32 Alignment)
	{
		constexpr SIZE_T WideAllocationBytes = 16;
		constexpr uint32 WideAlignment = 16;
		
		Alignment = FMath::Max(Alignment, Bytes >= WideAllocationBytes ? WideAlignment : GBitcodeArenaNarrowAlignment);
		uint8* Aligned = Align(Top, Alignment);

		if (LIKELY(Aligned <= End && Bytes <= static_cast<SIZE_T>(End - Aligned)))
		{
			Top = Aligned + Bytes;
			return Aligned;
		}

		return AllocateSlow(Bytes, Alignment);
	}

	FBitcodeArenaPosition Push()
	{
		check(MarkDepth > 0 || BlockIndex == INDEX_NONE);
		MarkDepth++;

		FBitcodeArenaPosition Position;
		Position.BlockIndex = BlockIndex;
		Position.Top = Top;
		Position.BytesBeforeBlock = BytesBeforeBlock;
		return Position;
	}

	GPURESHAPEUE_API void Pop(const FBitcodeArenaPosition& Position);

	SIZE_T GetUsedBytes() const
	{
		if (BlockIndex == INDEX_NONE)
		{
			return 0;
		}

		return BytesBeforeBlock + static_cast<SIZE_T>(Top - Blocks[BlockIndex].Data);
	}

	SIZE_T GetTotalBytes() const
	{
		return TotalBytes;
	}

	SIZE_T GetLastScopeBytes() const
	{
		return LastScopeBytes;
	}

private:
	GPURESHAPEUE_API uint8* AllocateSlow(SIZE_T Bytes, uint32 Alignment);
	uint8* EnterBlock(int32 Index, SIZE_T Bytes, uint32 Alignment);
	void Rewind(const FBitcodeArenaPosition& Position);
	void Trim();

	/** Retained blocks in consumption order */
	TArray<FBitcodeArenaBlock> Blocks;

	/** Block the bump pointer is in */
	int32 BlockIndex = INDEX_NONE;

	/** Bump pointer within the current block */
	uint8* Top = nullptr;

	/** End of the current block */
	uint8* End = nullptr;

	/** Bytes of the blocks consumed before the current block */
	SIZE_T BytesBeforeBlock = 0;

	/** Bytes of all retained blocks */
	SIZE_T TotalBytes = 0;

	/** Live marks */
	int32 MarkDepth = 0;

	/** Bytes in use when the outermost mark was last released */
	SIZE_T LastScopeBytes = 0;
};

struct FBitcodeArenaMark
{
	FBitcodeArenaMark(FBitcodeArena& InArena) : Arena(InArena), Position(InArena.Push())
	{
		/** */
	}

	// No move
	FBitcodeArenaMark(const FBitcodeArenaMark&) = delete;
	FBitcodeArenaMark& operator=(const FBitcodeArenaMark&) = delete;

	~FBitcodeArenaMark()
	{
		Arena.Pop(Position);
	}

	/** Arena the mark rewinds */
	FBitcodeArena& Arena;

	/** Position at construction */
	FBitcodeArenaPosition Position;
};

template<uint32 Alignment = DEFAULT_ALIGNMENT>
class TArenaAllocator
{
public:
	using SizeType = int32;

	enum { NeedsElementType = true };
	enum { RequireRangeCheck = true };

	template<typename ElementType>
	class ForElementType
	{
	public:
		ForElementType() : Data(nullptr)
		{
		}

		UE_FORCEINLINE_HINT void MoveToEmpty(ForElementType& Other)
		{
			checkSlow(this != &Other);

			Data = Other.Data;
			Other.Data = nullptr;
		}

		UE_FORCEINLINE_HINT ElementType* GetAllocation() const
		{
			return Data;
		}

		void ResizeAllocation(SizeType CurrentNum, SizeType NewMax, SIZE_T NumBytesPerElement)
		{
			ElementType* OldData = Data;

			if (NewMax <= 0)
			{
				Data = nullptr;
				return;
			}

			Data = reinterpret_cast<ElementType*>(FBitcodeArena::Get().Allocate(
				static_cast<SIZE_T>(NewMax) * NumBytesPerElement,
				FMath::Max(Alignment, static_cast<uint32>(alignof(ElementType)))
			));

			if (OldData && CurrentNum)
			{
				const SizeType NumCopiedElements = FMath::Min(NewMax, CurrentNum);
				FMemory::Memcpy(Data, OldData, NumCopiedElements * NumBytesPerElement);
			}
		}

		UE_FORCEINLINE_HINT SizeType CalculateSlackReserve(SizeType NewMax, SIZE_T NumBytesPerElement) const
		{
			return DefaultCalculateSlackReserve(NewMax, NumBytesPerElement, false, Alignment);
		}

		UE_FORCEINLINE_HINT SizeType CalculateSlackShrink(SizeType NewMax, SizeType CurrentMax, SIZE_T NumBytesPerElement) const
		{
			return DefaultCalculateSlackShrink(NewMax, CurrentMax, NumBytesPerElement, false, Alignment);
		}

		UE_FORCEINLINE_HINT SizeType CalculateSlackGrow(SizeType NewMax, SizeType CurrentMax, SIZE_T NumBytesPerElement) const
		{
			return DefaultCalculateSlackGrow(NewMax, CurrentMax, NumBytesPerElement, false, Alignment);
		}

		UE_FORCEINLINE_HINT SIZE_T GetAllocatedSize(SizeType CurrentMax, SIZE_T NumBytesPerElement) const
		{
			return CurrentMax * NumBytesPerElement;
		}

		bool HasAllocation() const
		{
			return !!Data;
		}

		SizeType GetInitialCapacity() const
		{
			return 0;
		}

	private:
		/** Elements of the container */
		ElementType* Data;
	};

	typedef ForElementType<FScriptContainerElement> ForAnyElementType;
};

template<uint32 Alignment>
struct TAllocatorTraits<TArenaAllocator<Alignment>> : TAllocatorTraitsBase<TArenaAllocator<Alignment>>
{
	enum { IsZeroConstruct = true };
};
