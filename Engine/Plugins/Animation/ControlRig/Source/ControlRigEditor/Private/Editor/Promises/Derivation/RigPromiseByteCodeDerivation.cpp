// Copyright Epic Games, Inc. All Rights Reserved.

#include "Promises/Derivation/RigPromiseByteCodeDerivation.h"

#include "Misc/AssertionMacros.h"
#include "RigVMCore/RigVMByteCode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMPin.h"
#include "RigVMStringUtils.h"
#include "UObject/StructOnScope.h"
#include "Units/Execution/RigUnit_DynamicHierarchy.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

namespace UE::ControlRigEditor::Promises::Private
{
	/** 
	 * Holds the bounds of a contiguous block of bytecode instructions that form one 
	 * logical unit (a construction event or callable body). 
	 */
	struct FRigPromiseInstructionRegion
	{
		int32 FirstInstruction = INDEX_NONE;
		int32 LastInstruction = INDEX_NONE;

		bool Contains(const int32 InInstructionIndex) const
		{
			return InInstructionIndex >= FirstInstruction && InInstructionIndex <= LastInstruction;
		}
	};

	/** A call path with its execution constraints */
	struct FRigPromiseSpawnChain
	{
		/** The model objects reaching the spawn, which the route is built from. */
		TArray<TWeakObjectPtr<UObject>> CallSubjects;

		/** The instructions reaching the spawn, construction entry first. */
		TArray<int32> CallPathInstructions;

		bool bConditional = false;
		bool bRepeatable = false;
	};

	using FRigPromiseInstructionSuccessors = TArray<int32, TInlineAllocator<2>>;

	/** Returns the Name pin's default value if it holds a static name, NAME_None otherwise. */
	static FName FindStaticNamePinValue(const URigVMPin* InNamePin)
	{
		if (!InNamePin || 
			!InNamePin->GetSourceLinks(true).IsEmpty() ||
			InNamePin->IsBoundToVariable())
		{
			return NAME_None;
		}
		const FName Name(*InNamePin->GetDefaultValue());
		return Name.IsNone() ? NAME_None : Name;
	}

	/** Returns a label for a spawn whose element name is generated, built from the nodes reaching it. */
	static FName BuildGeneratedSpawnLabel(
		const TConstArrayView<TWeakObjectPtr<UObject>> InCallSubjects,
		const URigVMNode& InSpawnNode)
	{
		TArray<FString> Parts;
		Parts.Reserve(InCallSubjects.Num() + 1);

		for (const TWeakObjectPtr<UObject>& Entry : InCallSubjects)
		{
			const URigVMNode* const Node = Cast<URigVMNode>(Entry.Get());
			if (!Node || Node == &InSpawnNode)
			{
				continue;
			}

			const URigVMGraph* const OwningGraph = Node->GetGraph();
			if (OwningGraph && OwningGraph->IsA<URigVMFunctionLibrary>())
			{
				continue;
			}

			// A node reached twice in one chain contributes nothing the first occurrence did not.
			const FString NodeName = Node->GetName();
			if (Parts.IsEmpty() || Parts.Last() != NodeName)
			{
				Parts.Add(NodeName);
			}
		}

		Parts.Add(InSpawnNode.GetName());

		return FName(*RigVMStringUtils::JoinNodePath(Parts));
	}

	/** Walks bytecode regions and derives spawn promises from hierarchy add units and conditional/repeatable execution paths. */
	class FRigPromiseByteCodeWalker
	{
	public:
		FRigPromiseByteCodeWalker(const FRigVMByteCode& InByteCode, const FRigVMInstructionArray& InInstructions)
			: ByteCode(InByteCode)
			, Instructions(InInstructions)
		{
		}

		/** Walks from each entry instruction and returns all derived promises. */
		FRigPromiseByteCodeDerivationResult WalkEntries(TConstArrayView<int32> InEntryInstructions)
		{
			for (const int32 EntryInstruction : InEntryInstructions)
			{
				// Contains is the only filter on a successor, so the entry bounds what the walk may index.
				if (!Instructions.IsValidIndex(EntryInstruction))
				{
					continue;
				}

				// The entry opens every call path, so a spawn reached from two events stays two promises
				FRigPromiseSpawnChain EntryChain;
				EntryChain.CallPathInstructions.Add(EntryInstruction);

				WalkRegion(FRigPromiseInstructionRegion{ EntryInstruction, Instructions.Num() - 1 }, EntryChain);
			}
			return Result;
		}

	private:
		/** Traverses all instructions in the region starting from the first and derives promises. */
		void WalkRegion(const FRigPromiseInstructionRegion& InRegion, const FRigPromiseSpawnChain& InChain)
		{
			TSet<int32> VisitedInstructions;
			TArray<int32> PendingInstructions({ InRegion.FirstInstruction });

			while (!PendingInstructions.IsEmpty())
			{
				const int32 InstructionIndex = PendingInstructions.Pop(EAllowShrinking::No);
				if (VisitedInstructions.Contains(InstructionIndex))
				{
					continue;
				}

				VisitedInstructions.Add(InstructionIndex);

				VisitInstruction(InRegion, InChain, InstructionIndex);

				PendingInstructions.Append(GetSuccessors(InRegion, InstructionIndex));
			}
		}

		/** Processes an instruction: walks callables or derives spawn promises from nodes that can add elements to the rig. */
		void VisitInstruction(const FRigPromiseInstructionRegion& InRegion, const FRigPromiseSpawnChain& InChain, const int32 InInstructionIndex)
		{
			if (Instructions[InInstructionIndex].OpCode == ERigVMOpCode::InvokeCallable)
			{
				WalkCallable(InRegion, InChain, InInstructionIndex);
				return;
			}

			// Skip every opcode but Execute, so one spawn yields one promise. A node is also the subject of
			// the copy ops feeding its input sub-pins and of the ops bracketing its traits.
			if (Instructions[InInstructionIndex].OpCode != ERigVMOpCode::Execute)
			{
				return;
			}

			const URigVMUnitNode* const UnitNode = Cast<URigVMUnitNode>(ByteCode.GetSubjectForInstruction(InInstructionIndex));
			const UScriptStruct* const UnitStruct = UnitNode ? UnitNode->GetScriptStruct() : nullptr;
			if (!UnitStruct || !UnitStruct->IsChildOf(FRigUnit_DynamicHierarchyBaseMutable::StaticStruct()))
			{
				return;
			}

			// Report removed spawn nodes in the result, they won't yield a promise anymore.
			const bool bCanRemoveElements = 
				UnitStruct->IsChildOf(FRigUnit_HierarchyRemoveElement::StaticStruct()) ||
				UnitStruct->IsChildOf(FRigUnit_HierarchyReset::StaticStruct());
			if (bCanRemoveElements)
			{
				Result.RemoveNodes.AddUnique(FSoftObjectPath(UnitNode));
			}

			const FStructOnScope UnitInstance(UnitStruct);
			const FRigUnit_DynamicHierarchyBaseMutable* const HierarchyUnit = reinterpret_cast<const FRigUnit_DynamicHierarchyBaseMutable*>(UnitInstance.GetStructMemory());
			if (!HierarchyUnit->CanSpawnElements())
			{
				return;
			}

			const bool bImportsFromSkeleton = UnitStruct->IsChildOf(FRigUnit_HierarchyImportFromSkeleton::StaticStruct());
			if (bImportsFromSkeleton)
			{
				Result.ImportNodes.AddUnique(FSoftObjectPath(UnitNode));
			}

			const bool bAddsElement = UnitStruct->IsChildOf(FRigUnit_HierarchyAddElement::StaticStruct());

			if (!bImportsFromSkeleton && !ensureMsgf(bAddsElement,
				TEXT("The promise derivation cannot read the spawning unit %s"), *UnitStruct->GetName()))
			{
				return;
			}

			// An import creates more than one element type and carries none of them, so it promises bones.
			const ERigElementType ElementType = bImportsFromSkeleton ?
				ERigElementType::Bone :
				static_cast<const FRigUnit_HierarchyAddElement*>(HierarchyUnit)->GetElementTypeToSpawn();

			// Report a spawning unit carrying no element type, so it fails loudly here instead of being
			// dropped by the check below with no promise and no diagnostic.
			ensureMsgf(ElementType != ERigElementType::None,
				TEXT("The spawning unit %s does not state the element type it spawns, so it cannot be promised. Override GetElementTypeToSpawn()."),
				*UnitStruct->GetName());

			if (!UE::ControlRig::Promises::IsPromisableElementType(ElementType))
			{
				return;
			}

			const FRigPromiseSpawnChain SiteChain = ExtendChain(InRegion, InChain, InInstructionIndex);

			const FRigPromiseSpawnSite SpawnSite(
				FRigSpawnCallPath(SiteChain.CallPathInstructions),
				SiteChain.bConditional,
				FRigPromiseNodePath(SiteChain.CallSubjects));

			FName ElementName = FindStaticNamePinValue(UnitNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_HierarchyAddElement, Name)));
			if (ElementName.IsNone())
			{
				// Built from the nodes reaching the spawn, not from the spawn node alone.
				ElementName = BuildGeneratedSpawnLabel(SiteChain.CallSubjects, *UnitNode);
			}

			const bool bOpenRange = bImportsFromSkeleton || SiteChain.bRepeatable;

			FRigPromise& Promise = Result.Promises.AddDefaulted_GetRef();
			Promise.ElementType = ElementType;
			Promise.SpawnSite = SpawnSite;
			Promise.MinCount = bOpenRange ? 0 : 1;
			Promise.MaxCount = bOpenRange ? TOptional<int32>() : TOptional<int32>(1);
			Promise.Name = ElementName;
			Promise.bWithImportSkeletonNode = bImportsFromSkeleton;
		}

		/** Returns instructions reachable from this one, filtered to the region. */
		FRigPromiseInstructionSuccessors GetSuccessors(const FRigPromiseInstructionRegion& InRegion, const int32 InInstructionIndex) const
		{
			const FRigVMInstruction& Instruction = Instructions[InInstructionIndex];
			FRigPromiseInstructionSuccessors Successors;

			switch (Instruction.OpCode)
			{
				case ERigVMOpCode::Exit:
					break;
				case ERigVMOpCode::JumpAbsolute:
				case ERigVMOpCode::JumpForward:
				case ERigVMOpCode::JumpBackward:
				{
					const FRigVMJumpOp& Op = ByteCode.GetOpAt<FRigVMJumpOp>(Instruction);
					Successors.Add(FRigVMJumpOp::GetTargetInstruction(Instruction.OpCode, InInstructionIndex, Op.InstructionIndex));
					break;
				}
				case ERigVMOpCode::JumpAbsoluteIf:
				case ERigVMOpCode::JumpForwardIf:
				case ERigVMOpCode::JumpBackwardIf:
				{
					const FRigVMJumpIfOp& Op = ByteCode.GetOpAt<FRigVMJumpIfOp>(Instruction);
					Successors.Add(FRigVMJumpOp::GetTargetInstruction(Instruction.OpCode, InInstructionIndex, Op.InstructionIndex));
					Successors.Add(InInstructionIndex + 1);
					break;
				}
				case ERigVMOpCode::JumpToBranch:
				{
					// An op carrying INDEX_NONE reaches no branch, so the loop yields no successor for it.
					const FRigVMJumpToBranchOp& Op = ByteCode.GetOpAt<FRigVMJumpToBranchOp>(Instruction);
					for (int32 BranchIndex = Op.FirstBranchInfoIndex; BranchIndex >= 0 && BranchIndex < ByteCode.NumBranches(); BranchIndex++)
					{
						const FRigVMBranchInfo& Branch = ByteCode.GetBranch(BranchIndex);
						if (Branch.InstructionIndex != InInstructionIndex)
						{
							break;
						}
						Successors.Add(Branch.FirstInstruction);
					}
					break;
				}
				default:
					Successors.Add(InInstructionIndex + 1);
					break;
			}

			Successors.RemoveAll([&InRegion](const int32 InSuccessor) { return !InRegion.Contains(InSuccessor); });
			return Successors;
		}

		/** Walks into the callable invoked at this instruction and derives promises within it. */
		void WalkCallable(const FRigPromiseInstructionRegion& InRegion, const FRigPromiseSpawnChain& InChain, const int32 InInstructionIndex)
		{
			const FRigVMInvokeCallableOp& Op = ByteCode.GetOpAt<FRigVMInvokeCallableOp>(Instructions[InInstructionIndex]);
			const FRigVMCallableInfo* const Callable = ByteCode.GetCallable(Op.CallableIndex);
			if (!Callable || EnteredCallableIndices.Contains(Callable->Index))
			{
				return;
			}

			// Contains is the only filter on a successor, so both ends bound what the walk may index.
			const FRigPromiseInstructionRegion CallableRegion{ Callable->FirstInstruction, Callable->LastInstruction };
			if (!Instructions.IsValidIndex(CallableRegion.FirstInstruction) ||
				!Instructions.IsValidIndex(CallableRegion.LastInstruction))
			{
				return;
			}

			EnteredCallableIndices.Push(Callable->Index);
			WalkRegion(CallableRegion, ExtendChain(InRegion, InChain, InInstructionIndex));
			EnteredCallableIndices.Pop();
		}

		/** Extends the spawn chain with call path, and whether it's conditional and repeatable at this instruction. */
		FRigPromiseSpawnChain ExtendChain(const FRigPromiseInstructionRegion& InRegion, const FRigPromiseSpawnChain& InChain, const int32 InInstructionIndex) const
		{
			FRigPromiseSpawnChain Chain;

			// A callable's callstack is relative to the callable, so the subjects compose as the walk descends
			Chain.CallSubjects = InChain.CallSubjects;
			if (const TArray<TWeakObjectPtr<UObject>>* const Callstack = ByteCode.GetCallstackForInstruction(InInstructionIndex))
			{
				Chain.CallSubjects.Append(*Callstack);
			}

			Chain.CallPathInstructions = InChain.CallPathInstructions;
			Chain.CallPathInstructions.Add(InInstructionIndex);

			Chain.bRepeatable = InChain.bRepeatable || IsInsideLoop(InRegion, InInstructionIndex);

			Chain.bConditional = InChain.bConditional || IsConditional(InInstructionIndex);

			return Chain;
		}

		/** Returns true if a sliced block encloses the instruction. */
		bool IsInsideLoop(const FRigPromiseInstructionRegion& InRegion, const int32 InInstructionIndex) const
		{
			// Count BeginBlock against EndBlock, so an open block marks the instruction as repeating.
			// The compiler brackets a control flow block only when the block is sliced, and only a loop slices.
			int32 OpenBlockDepth = 0;

			for (int32 InstructionIndex = InRegion.FirstInstruction; InstructionIndex < InInstructionIndex; InstructionIndex++)
			{
				const ERigVMOpCode OpCode = Instructions[InstructionIndex].OpCode;
				if (OpCode == ERigVMOpCode::BeginBlock)
				{
					OpenBlockDepth++;
				}
				else if (OpCode == ERigVMOpCode::EndBlock && OpenBlockDepth > 0)
				{
					OpenBlockDepth--;
				}
			}

			return OpenBlockDepth > 0;
		}

		/** Returns true if the instruction sits in a branch block execution can skip. */
		bool IsConditional(const int32 InInstructionIndex) const
		{
			for (int32 BranchIndex = 0; BranchIndex < ByteCode.NumBranches(); BranchIndex++)
			{
				const FRigVMBranchInfo& BranchInfo = ByteCode.GetBranch(BranchIndex);
				const bool bSitsInOptionalBlock = BranchInfo.Label != FRigVMStruct::ControlFlowCompletedName &&
					InInstructionIndex >= BranchInfo.FirstInstruction &&
					InInstructionIndex <= BranchInfo.LastInstruction;
				if (bSitsInOptionalBlock)
				{
					return true;
				}
			}
			return false;
		}

		const FRigVMByteCode& ByteCode;
		const FRigVMInstructionArray& Instructions;
		FRigPromiseByteCodeDerivationResult Result;
		TArray<int32> EnteredCallableIndices;
	};
}

namespace UE::ControlRigEditor::Promises
{
	FRigPromiseByteCodeDerivation::FRigPromiseByteCodeDerivation(const FRigVMByteCode& InByteCode)
		: ByteCode(InByteCode)
	{
	}

	FRigPromiseByteCodeDerivationResult FRigPromiseByteCodeDerivation::Compute() const
	{
		using namespace UE::ControlRigEditor::Promises::Private;

		const FRigVMInstructionArray Instructions = ByteCode.GetInstructions();
		FRigPromiseByteCodeWalker Walker(ByteCode, Instructions);
		return Walker.WalkEntries(CollectConstructionEntryInstructions());
	}

	TArray<int32> FRigPromiseByteCodeDerivation::CollectConstructionEntryInstructions() const
	{
		TArray<int32> EntryInstructions;

		// Only these two events build a hierarchy, matching FControlRigExecuteContext::IsRunningAConstructionEvent
		for (const FName& ConstructionEventName : { FName(FRigUnit_PrepareForExecution::EventName), FName(FRigUnit_PostPrepareForExecution::EventName) })
		{
			const int32 EntryIndex = ByteCode.FindEntryIndex(ConstructionEventName);
			if (EntryIndex != INDEX_NONE)
			{
				EntryInstructions.Add(ByteCode.GetEntry(EntryIndex).InstructionIndex);
			}
		}

		return EntryInstructions;
	}
}
