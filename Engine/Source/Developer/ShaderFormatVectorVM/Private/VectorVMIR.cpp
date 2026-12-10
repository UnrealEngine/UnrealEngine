// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMIR.h"

// ---------------------------------------------------------------------------
// FIrNodePayload / FIrNode / FIrFunction - out-of-line member functions
// ---------------------------------------------------------------------------

FIrNodePayload::FIrNodePayload()
{
	FMemory::Memzero(this, sizeof(*this));
}

FIrNode::FIrNode()
{
	AllocatedReg.Init(0xFFFF, 8);
}

int32 FIrNode::UseCount() const
{
	return CachedUseCount;
}

bool FIrNode::IsDead() const
{
	return CachedUseCount == 0 && !bAlwaysLive;
}

FIrBlock* FIrFunction::EntryBlock() const
{
	return Blocks.IsEmpty() ? nullptr : Blocks[0];
}

// ---------------------------------------------------------------------------
// FIrModule - graph construction and mutation
// ---------------------------------------------------------------------------

bool FIrModule::IsConstantOp(EVvmIrOp Op)
{
	return Op == EVvmIrOp::Literal
	    || Op == EVvmIrOp::CbufferLoad;
}

FIrNode* FIrModule::MakeNode(EVvmIrOp Op, EIrScalarKind Kind, uint32 SpvId, bool bInAlwaysLive)
{
	TUniquePtr<FIrNode>& Owned = NodePool.Emplace_GetRef(MakeUnique<FIrNode>());
	FIrNode* Node = Owned.Get();
	Node->Op           = Op;
	Node->Kind         = Kind;
	Node->SpvId        = SpvId;
	Node->bAlwaysLive  = bInAlwaysLive || IsAlwaysLiveOp(Op);
	Node->StatScopeIdx = CurrentStatScopeIdx;
	return Node;
}

FIrNode* FIrModule::MakeLiteral(EIrScalarKind Kind, uint32 RawBits)
{
	const uint64 Key = ((uint64)(uint8)Kind << 32) | (uint64)RawBits;
	if (FIrNode** Existing = LiteralNodeByKey.Find(Key))
	{
		return *Existing;
	}

	FIrNode* Node = MakeNode(EVvmIrOp::Literal, Kind, 0, false);
	Node->Payload.Literal.Bits = RawBits;
	Node->Payload.Literal.Kind = Kind;
	LiteralNodeByKey.Add(Key, Node);
	return Node;
}

FIrNode* FIrModule::MakeLiteralFloat(float Value)
{
	uint32 Bits;
	FMemory::Memcpy(&Bits, &Value, 4);
	return MakeLiteral(EIrScalarKind::Float, Bits);
}

FIrNode* FIrModule::MakeLiteralInt(int32 Value)
{
	uint32 Bits;
	FMemory::Memcpy(&Bits, &Value, 4);
	return MakeLiteral(EIrScalarKind::Int, Bits);
}

FIrBlock* FIrModule::MakeBlock(uint32 LabelSpvId)
{
	TUniquePtr<FIrBlock>& Owned = BlockPool.Emplace_GetRef(MakeUnique<FIrBlock>());
	FIrBlock* Block = Owned.Get();
	Block->LabelSpvId = LabelSpvId;
	return Block;
}

FIrFunction* FIrModule::MakeFunction(uint32 SpvFuncId, const FString& Name)
{
	TUniquePtr<FIrFunction>& Owned = FuncPool.Emplace_GetRef(MakeUnique<FIrFunction>());
	FIrFunction* Func = Owned.Get();
	Func->SpvFuncId = SpvFuncId;
	Func->Name      = Name;
	return Func;
}

FIrEdge* FIrModule::Connect(FIrNode* Producer, uint8 OutputIdx, FIrNode* Consumer, uint8 InputIdx)
{
	check(Producer != nullptr);
	check(Consumer != nullptr);
	check(Consumer->Inputs.IsValidIndex(InputIdx));
	check(Consumer->Inputs[InputIdx] == nullptr);  // slot must be empty

	TUniquePtr<FIrEdge>& Owned = EdgePool.Emplace_GetRef(MakeUnique<FIrEdge>());
	FIrEdge* Edge = Owned.Get();
	Edge->Producer  = Producer;
	Edge->OutputIdx = OutputIdx;
	Edge->Consumer  = Consumer;
	Edge->InputIdx  = InputIdx;

	// Prepend to producer's use-list.
	Edge->NextUse       = Producer->FirstUse;
	Producer->FirstUse  = Edge;
	Producer->CachedUseCount++;

	Consumer->Inputs[InputIdx] = Edge;
	return Edge;
}

FIrEdge* FIrModule::Connect(FIrNode* Producer, FIrNode* Consumer, uint8 InputIdx)
{
	return Connect(Producer, 0, Consumer, InputIdx);
}

// Remove Edge from its Producer's intrusive use-list and decrement CachedUseCount. Edge memory stays in EdgePool (owned
// by module); only the linked-list is updated.
static void RemoveEdgeFromUseList(FIrEdge* Edge)
{
	FIrNode* Producer = Edge->Producer;
	FIrEdge** Prev = &Producer->FirstUse;
	while (*Prev != nullptr)
	{
		if (*Prev == Edge)
		{
			*Prev = Edge->NextUse;
			break;
		}
		Prev = &(*Prev)->NextUse;
	}
	Producer->CachedUseCount--;
}

void FIrModule::Disconnect(FIrEdge* Edge)
{
	if (Edge == nullptr)
	{
		return;
	}

	FIrNode* Producer = Edge->Producer;
	FIrNode* Consumer = Edge->Consumer;

	RemoveEdgeFromUseList(Edge);

	// Null the consumer's input slot.
	Consumer->Inputs[Edge->InputIdx] = nullptr;

	// If the producer is now dead, recursively disconnect its inputs.
	if (Producer->IsDead())
	{
		DisconnectRecursive(Producer);
	}
}

void FIrModule::DisconnectRecursive(FIrNode* Node)
{
	check(Node->IsDead());

	// Worklist instead of recursion: a long dead single-use chain would otherwise use one stack frame per node.
	TArray<FIrNode*, TInlineAllocator<16>> Worklist;
	Worklist.Add(Node);
	while (!Worklist.IsEmpty())
	{
		FIrNode* Dead = Worklist.Pop(EAllowShrinking::No);

		// Remove from block before disconnecting, so any downstream check of BlockPos works.
		RemoveFromBlock(Dead);

		// Disconnect all input edges; producers left without uses die too.
		for (FIrEdge* Edge : Dead->Inputs)
		{
			if (Edge != nullptr)
			{
				FIrNode* Producer = Edge->Producer;
				RemoveEdgeFromUseList(Edge);
				if (Producer->IsDead())
				{
					Worklist.Add(Producer);
				}
			}
		}
		Dead->Inputs.Empty();
	}
}

void FIrModule::DisconnectRecursive(TConstArrayView<FIrNode*> Nodes)
{
	TArray<FIrNode*> Worklist(Nodes);
	TArray<FIrBlock*, TInlineAllocator<4>> Blocks;
	while (!Worklist.IsEmpty())
	{
		FIrNode* Dead = Worklist.Pop(EAllowShrinking::No);
		check(Dead->IsDead());

		// Leave it in the block's array until the compaction below, but mark it removed before disconnecting, as
		// DisconnectRecursive does.
		if (Dead->Block != nullptr && Dead->BlockPos != INDEX_NONE)
		{
			Blocks.AddUnique(Dead->Block);
			Dead->Block    = nullptr;
			Dead->BlockPos = INDEX_NONE;
		}

		for (FIrEdge* Edge : Dead->Inputs)
		{
			if (Edge != nullptr)
			{
				FIrNode* Producer = Edge->Producer;
				RemoveEdgeFromUseList(Edge);
				if (Producer->IsDead())
				{
					Worklist.Add(Producer);
				}
			}
		}
		Dead->Inputs.Empty();
	}

	for (FIrBlock* Block : Blocks)
	{
		Block->Nodes.RemoveAll([](const FIrNode* Node)
		{
			return Node->BlockPos == INDEX_NONE;
		});
		for (int32 i = 0; i < Block->Nodes.Num(); ++i)
		{
			Block->Nodes[i]->BlockPos = i;
		}
	}
}

// Shared implementation for both ReplaceAllUsesWith overloads.
// When bUpdateOutputIdx is true, each rewired edge's OutputIdx is set to NewOutputIdx. When false, the existing
// OutputIdx is preserved.
static void ReplaceAllUsesWithImpl(
	FIrNode* OldNode,
	FIrNode* NewNode,
	bool bUpdateOutputIdx,
	uint8 NewOutputIdx)
{
	// Collect edges before traversal to avoid invalidating the use-list.
	TArray<FIrEdge*, TInlineAllocator<8>> Uses;
	for (FIrEdge* E = OldNode->FirstUse; E != nullptr; E = E->NextUse)
	{
		Uses.Add(E);
	}

	for (FIrEdge* Edge : Uses)
	{
		RemoveEdgeFromUseList(Edge);

		// Attach to NewNode's use-list.
		Edge->Producer    = NewNode;
		Edge->NextUse     = NewNode->FirstUse;
		NewNode->FirstUse = Edge;
		NewNode->CachedUseCount++;

		if (bUpdateOutputIdx)
		{
			Edge->OutputIdx = NewOutputIdx;
		}
	}
}

void FIrModule::ReplaceAllUsesWith(FIrNode* OldNode, FIrNode* NewNode)
{
	check(OldNode != nullptr);
	check(NewNode != nullptr);

	ReplaceAllUsesWithImpl(OldNode, NewNode, false, 0);

	if (OldNode->IsDead())
	{
		DisconnectRecursive(OldNode);
	}
}

void FIrModule::ReplaceAllUsesWith(FIrNode* OldNode, FIrNode* NewNode, uint8 NewOutputIdx)
{
	check(OldNode != nullptr);
	check(NewNode != nullptr);

	ReplaceAllUsesWithImpl(OldNode, NewNode, true, NewOutputIdx);

	if (OldNode->IsDead())
	{
		DisconnectRecursive(OldNode);
	}
}

void FIrModule::RemoveFromBlock(FIrNode* Node)
{
	if (Node->Block == nullptr || Node->BlockPos == INDEX_NONE)
	{
		return;
	}

	FIrBlock* Block = Node->Block;
	const int32 Pos = Node->BlockPos;
	check(Block->Nodes.IsValidIndex(Pos));
	check(Block->Nodes[Pos] == Node);

	Block->Nodes.RemoveAt(Pos, EAllowShrinking::No);

	// Fix up BlockPos for all nodes that shifted down.
	for (int32 i = Pos; i < Block->Nodes.Num(); ++i)
	{
		Block->Nodes[i]->BlockPos = i;
	}

	Node->Block    = nullptr;
	Node->BlockPos = INDEX_NONE;
}

FString FIrModule::SpvIdStr(uint32 SpvId) const
{
	if (const FString* Name = Names.Find(SpvId))
	{
		return FString::Printf(TEXT("%%%s(%u)"), **Name, SpvId);
	}
	return FString::Printf(TEXT("%%%u"), SpvId);
}

bool FIrModule::IsAlwaysLiveOp(EVvmIrOp Op)
{
	switch (Op)
	{
	case EVvmIrOp::OutputDataFloat:
	case EVvmIrOp::OutputDataInt:
	case EVvmIrOp::OutputDataHalf:
	case EVvmIrOp::AcquireIndex:
	case EVvmIrOp::AcquireID:
	case EVvmIrOp::UpdateID:
	// Random ops are deliberately not always-live: HLSLcc (VVM_1_0) also removes rand calls whose results are unused,
	// and keeping them would shift the per-instance RNG sequence relative to the HLSLcc bytecode.
	case EVvmIrOp::EnterStatScope:
	case EVvmIrOp::ExitStatScope:
	// ExternalFuncCall is NOT always live here: impure calls set bAlwaysLive via the MakeNode bAlwaysLive parameter;
	// pure external function calls may be DCE'd if unused.
	case EVvmIrOp::Branch:
		return true;
	default:
		return false;
	}
}
