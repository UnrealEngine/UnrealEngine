// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "Catch2Includes.h"
#include "HAL/UnrealMemory.h"

#include <new>

namespace
{

UE_AUTORTFM_FORCENOINLINE void StoreAfterNestedCommit(int* Address, int Value)
{
	// The compiler cannot prove this destination is fresh.
	*Address = Value;
}

int* AllocateNestedCommitBlock()
{
	int* Block = static_cast<int*>(FMemory::Malloc(sizeof(int)));
	AutoRTFM::Open([Block]
	{
		new (Block) int(-1);
	});
	return Block;
}

}  // namespace

TEST_CASE("FreshMemoryAbort.NestedCommit")
{
	const int ParentCount = GENERATE(0, 8, 96);
	const bool bAbort = GENERATE(false, true);
	constexpr int ChildCount = 64;
	constexpr int MaxCount = 96 + ChildCount;
	const int Count = ParentCount + ChildCount;
	int Observed[MaxCount] = {};
	int* CommittedBlocks[MaxCount] = {};
	bool bChildCommitted = false;

	const auto Result = AutoRTFM::Transact([&]
	{
		int* Blocks[MaxCount];
		for (int I = 0; I < ParentCount; ++I)
		{
			Blocks[I] = AllocateNestedCommitBlock();
		}
		const auto ChildResult = AutoRTFM::Transact([&]
		{
			for (int I = ParentCount; I < Count; ++I)
			{
				Blocks[I] = AllocateNestedCommitBlock();
			}
		});
		AutoRTFM::Open([&]
		{
			bChildCommitted = ChildResult == AutoRTFM::ETransactionResult::Committed;
		});
		if (ChildResult != AutoRTFM::ETransactionResult::Committed)
		{
			AutoRTFM::AbortTransaction();
		}

		for (int I = 0; I < Count; ++I)
		{
			int* Block = Blocks[I];
			StoreAfterNestedCommit(Block, I + 10);
			AutoRTFM::Open([Block]
			{
				++*Block;
			});
			// This handler runs before the allocation's abort-time free, even for child blocks.
			AutoRTFM::OnAbort([Block, &Value = Observed[I]]
			{
				Value = *Block;
			});
			AutoRTFM::OnCommit([Block, &Slot = CommittedBlocks[I]]
			{
				Slot = Block;
			});
		}
		if (bAbort)
		{
			AutoRTFM::AbortTransaction();
		}
	});

	REQUIRE(bChildCommitted);
	REQUIRE(Result == (bAbort ? AutoRTFM::ETransactionResult::AbortedByRequest : AutoRTFM::ETransactionResult::Committed));
	for (int I = 0; I < Count; ++I)
	{
		if (bAbort)
		{
			REQUIRE(Observed[I] == I + 11);
		}
		else
		{
			REQUIRE(CommittedBlocks[I] != nullptr);
			const int Value = *CommittedBlocks[I];
			FMemory::Free(CommittedBlocks[I]);
			REQUIRE(Value == I + 11);
		}
	}
}
