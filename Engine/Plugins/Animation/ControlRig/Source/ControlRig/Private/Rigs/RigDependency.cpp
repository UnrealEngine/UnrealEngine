// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigDependency.h"
#include "ModularRig.h"
#include "Units/Execution/RigUnit_BeginExecution.h"

const TRigHierarchyDependencyMap& FEmptyRigDependenciesProvider::GetRigHierarchyDependencies() const
{
	static const TRigHierarchyDependencyMap Empty;
	return Empty;
}

FRigDependenciesProviderForVM::FRigDependenciesProviderForVM(UControlRig* InControlRig, FName InEventName)
	: WeakControlRig(InControlRig)
	, EventName(InEventName)
{}

// UE_DISABLE_OPTIMIZATION

const TRigHierarchyDependencyMap& FRigDependenciesProviderForVM::GetRigHierarchyDependencies() const
{
	static const TRigHierarchyDependencyMap Empty;

#if WITH_EDITOR
	UControlRig* ControlRig = GetControlRig();
	if (!ensure(ControlRig))
	{
		return Empty;
	}

	const URigHierarchy* Hierarchy = ControlRig->GetHierarchy();
	if (!ensure(ControlRig))
	{
		return Empty;
	}

	const URigVM* VM = ControlRig->GetVM();
	if (!ensure(VM))
	{
		return Empty;
	}

	uint32 NewHash = 0; 
	auto LazyGetTopologyHash = [Hierarchy, &NewHash]()
	{
		if (NewHash == 0)
		{
			// NOTE: GetTopologyVersion() is used to track simple topology changes (GetTopologyHash() is probably more complete but also slower)
			NewHash = Hierarchy->GetTopologyVersion();
		}
		return NewHash;
	};

	const FRigVMExtendedExecuteContext& ExtendedExecuteContext = ControlRig->GetRigVMExtendedExecuteContext();
	const FControlRigExecuteContext& Context = ExtendedExecuteContext.GetPublicData<FControlRigExecuteContext>();
	
	if (!CachedDependencies.IsEmpty() && TopologyHash == LazyGetTopologyHash())
	{
		return CachedDependencies;
	}
	
	FName EventNameToUse = EventName;
	if(EventNameToUse.IsNone())
	{
		EventNameToUse = FRigUnit_BeginExecution().GetEventName();
	}

	CachedDependencies.Reset();
	
	const FRigVMInstructionArray Instructions = VM->GetByteCode().GetInstructions();

	// if the VM doesn't implement the given event
	if(!VM->ContainsEntry(EventNameToUse))
	{
		return Empty;
	}

	// only represent instruction for a given event
	const int32 EntryIndex = VM->GetByteCode().FindEntryIndex(EventNameToUse);
	const int32 EntryInstructionIndex = VM->GetByteCode().GetEntry(EntryIndex).InstructionIndex;

	TMap<FRigVMOperand, TArray<int32>> OperandToInstructions;

	for(int32 InstructionIndex = EntryInstructionIndex; InstructionIndex < Instructions.Num(); InstructionIndex++)
	{
		// early exit since following instructions belong to another event
		if(Instructions[InstructionIndex].OpCode == ERigVMOpCode::Exit)
		{
			break;
		}

		const FRigVMOperandArray InputOperands = VM->GetByteCode().GetInputOperands(InstructionIndex);
		for(const FRigVMOperand InputOperand : InputOperands)
		{
			const FRigVMOperand InputOperandNoRegisterOffset(InputOperand.GetMemoryType(), InputOperand.GetRegisterIndex());
			OperandToInstructions.FindOrAdd(InputOperandNoRegisterOffset).Add(InstructionIndex);
		}
	}

	TArray<TArray<FInstructionRecord>> ReadRecordsPerInstruction, WrittenRecordsPerInstruction;
	
	// Find the max instruction index
	{
		/** TODO: UE-207320
		 * This function needs to be rewritten to account for modular rigs. Rig Hierarchies will have reads/writes coming from
		 * different VMs, so we cannot depend on the algorithm used in this function to find dependencies. */
		
		int32 MaxInstructionIndex = Instructions.Num();
		for(int32 RecordType = 0; RecordType < 2; RecordType++)
		{
			const TArray<FInstructionRecord>& Records = RecordType == 0 ? Context.ReadRecords : Context.WrittenRecords; 
			for(int32 RecordIndex = 0; RecordIndex < Records.Num(); RecordIndex++)
			{
				const FInstructionRecord& Record = Records[RecordIndex];
				MaxInstructionIndex = FMath::Max(MaxInstructionIndex, Record.InstructionIndex);
			}
		}
		ReadRecordsPerInstruction.AddZeroed(MaxInstructionIndex+1);
		WrittenRecordsPerInstruction.AddZeroed(MaxInstructionIndex+1);
	}

	// fill lookup tables per instruction / element
	for(int32 RecordType = 0; RecordType < 2; RecordType++)
	{
		const TArray<FInstructionRecord>& Records = RecordType == 0 ? Context.ReadRecords : Context.WrittenRecords; 
		TArray<TArray<FInstructionRecord>>& PerInstruction = RecordType == 0 ? ReadRecordsPerInstruction : WrittenRecordsPerInstruction;

		for(int32 RecordIndex = 0; RecordIndex < Records.Num(); RecordIndex++)
		{
			const FInstructionRecord& Record = Records[RecordIndex];
			PerInstruction[Record.InstructionIndex].Add(Record);
		}
	}

	// for each read transform on an instruction
	// follow the operands to the next instruction affected by it
	TArray<FInstructionRecord> FilteredRecords;
	TArray<int32> InstructionsToVisit;

	for(int32 InstructionIndex = EntryInstructionIndex; InstructionIndex < Instructions.Num(); InstructionIndex++)
	{
		// early exit since following instructions belong to another event
		if(Instructions[InstructionIndex].OpCode == ERigVMOpCode::Exit)
		{
			break;
		}

		const TArray<FInstructionRecord>& ReadRecords = ReadRecordsPerInstruction[InstructionIndex];
		if(ReadRecords.IsEmpty())
		{
			continue;
		}

		FilteredRecords.Reset();

		for(int32 ReadRecordIndex = 0; ReadRecordIndex < ReadRecords.Num(); ReadRecordIndex++)
		{
			InstructionsToVisit.Reset();
			InstructionsToVisit.Add(InstructionIndex);

			for(int32 InstructionToVisitIndex = 0; InstructionToVisitIndex < InstructionsToVisit.Num(); InstructionToVisitIndex++)
			{
				const int32 InstructionToVisit = InstructionsToVisit[InstructionToVisitIndex];

				const TArray<FInstructionRecord>& WrittenRecords = WrittenRecordsPerInstruction[InstructionToVisit];
				for(int32 WrittenRecordIndex = 0; WrittenRecordIndex < WrittenRecords.Num(); WrittenRecordIndex++)
				{
					const FInstructionRecord& WrittenRecord = WrittenRecords[WrittenRecordIndex];

					// for the first instruction in this pass let's only care about
					// written transforms which have not been read before
					if(InstructionToVisitIndex == 0)
					{
						if(ReadRecords.Contains(WrittenRecord))
						{
							continue;
						}
					}

					// store the filtered records for any instruction here
					// by clearing the instruction index field.
					FInstructionRecord SimplifiedRecord = WrittenRecord;
					SimplifiedRecord.InstructionIndex = INDEX_NONE;
					FilteredRecords.AddUnique(SimplifiedRecord);
				}

				FRigVMOperandArray OutputOperands = VM->GetByteCode().GetOutputOperands(InstructionToVisit);
				for(const FRigVMOperand OutputOperand : OutputOperands)
				{
					const FRigVMOperand OutputOperandNoRegisterOffset(OutputOperand.GetMemoryType(), OutputOperand.GetRegisterIndex());

					if(const TArray<int32>* InstructionsWithInputOperand = OperandToInstructions.Find(OutputOperandNoRegisterOffset))
					{
						for(int32 InstructionWithInputOperand : *InstructionsWithInputOperand)
						{
							InstructionsToVisit.AddUnique(InstructionWithInputOperand);
						}
					}
				}
			}
		}
		
		for(const FInstructionRecord& ReadRecord : ReadRecords)
		{
			for(const FInstructionRecord& FilteredRecord : FilteredRecords)
			{
				// only create dependencies for reads and writes that are on the same slice
				if(ReadRecord != FilteredRecord && ReadRecord.SliceIndex == FilteredRecord.SliceIndex)
				{
					const FRigHierarchyRecord SourceHierarchyRecord(ReadRecord.ElementIndex, ReadRecord.MetadataName);
					const FRigHierarchyRecord TargetHierarchyRecord(FilteredRecord.ElementIndex, FilteredRecord.MetadataName);
					CachedDependencies.FindOrAdd(TargetHierarchyRecord).AddUnique(SourceHierarchyRecord);
				}
			}
		}
	}

	TopologyHash = NewHash;
	
#endif

	return CachedDependencies;
}

UControlRig* FRigDependenciesProviderForVM::GetControlRig() const
{
	if (WeakControlRig.IsValid())
	{
		return WeakControlRig.Get();
	}
	return nullptr;
}

FRigDependenciesProviderForControlRig::FRigDependenciesProviderForControlRig(UControlRig* InControlRig, FName InEventName)
	: FRigDependenciesProviderForVM(InControlRig, InEventName)
{
	if (const UControlRig* ControlRig = GetControlRig())
	{
		if (ControlRig->IsA<UModularRig>())
		{
			// todo
		}
	}
}

const TRigHierarchyDependencyMap& FRigDependenciesProviderForControlRig::GetRigHierarchyDependencies() const
{
	if (const UControlRig* ControlRig = GetControlRig())
	{
		if (ControlRig->IsA<UModularRig>())
		{
			// todo
		}
	}
	return FRigDependenciesProviderForVM::GetRigHierarchyDependencies();
}

// UE_ENABLE_OPTIMIZATION
