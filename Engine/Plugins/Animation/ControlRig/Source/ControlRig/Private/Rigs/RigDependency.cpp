// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigDependency.h"
#include "ModularRig.h"
#include "Units/Execution/RigUnit_BeginExecution.h"

const TRigHierarchyDependencyMap& FEmptyRigDependenciesProvider::GetRigHierarchyDependencies() const
{
	static const TRigHierarchyDependencyMap Empty;
	return Empty;
}

const TRigHierarchyDependencyMap& FEmptyRigDependenciesProvider::GetReverseRigHierarchyDependencies() const
{
	static const TRigHierarchyDependencyMap Empty;
	return Empty;
}

FRigDependenciesProviderForVM::FRigDependenciesProviderForVM(UControlRig* InControlRig, const FName& InEventName)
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

	const FRigVMExtendedExecuteContext& ExtendedExecuteContext = ControlRig->GetRigVMExtendedExecuteContext();
	const FControlRigExecuteContext& Context = ExtendedExecuteContext.GetPublicData<FControlRigExecuteContext>();
	const uint32 CurrentRecordsHash = Context.GetInstructionRecordsHash(); 
	if (!CachedDependencies.IsEmpty() && RecordsHash == CurrentRecordsHash)
	{
		return CachedDependencies;
	}
	
	CachedDependencies.Reset();

	ComputeDependencies(Context, VM, NAME_None, CachedDependencies);

	RecordsHash = CurrentRecordsHash;
	ReverseRecordsHash = UINT32_MAX;
	
#endif

	return CachedDependencies;
}

const TRigHierarchyDependencyMap& FRigDependenciesProviderForVM::GetReverseRigHierarchyDependencies() const
{
	const TRigHierarchyDependencyMap& Dependencies = GetRigHierarchyDependencies();
	if (ReverseRecordsHash == RecordsHash)
	{
		return CachedReverseDependencies;
	}

	CachedReverseDependencies.Reset();
	CachedReverseDependencies.Reserve(Dependencies.Num());
	for (const TPair<FRigHierarchyRecord, TSet<FRigHierarchyRecord>>& Pair : Dependencies)
	{
		for (const FRigHierarchyRecord& DependentRecord : Pair.Value)
		{
			CachedReverseDependencies.FindOrAdd(DependentRecord).Add(Pair.Key);
		}
	}

	ReverseRecordsHash = RecordsHash;
	return CachedReverseDependencies;
}

void FRigDependenciesProviderForVM::InvalidateCache()
{
	CachedDependencies.Reset();
	CachedReverseDependencies.Reset();
	RecordsHash = ReverseRecordsHash = UINT32_MAX;
}

UControlRig* FRigDependenciesProviderForVM::GetControlRig() const
{
	if (WeakControlRig.IsValid())
	{
		return WeakControlRig.Get();
	}
	return nullptr;
}

void FRigDependenciesProviderForVM::ComputeDependencies(const FControlRigExecuteContext& InContext, const URigVM* InVM, const FName& InVMName, TRigHierarchyDependencyMap& OutDependencies) const
{
#if WITH_EDITOR
	
	FName EventNameToUse = EventName;
	if(EventNameToUse.IsNone())
	{
		EventNameToUse = FRigUnit_BeginExecution().GetEventName();
	}

	// if the VM doesn't implement the given event
	if(!InVM->ContainsEntry(EventNameToUse))
	{
		return;
	}

	const FRigVMInstructionArray Instructions = InVM->GetByteCode().GetInstructions();
	const FInstructionRecordContainer& InstructionRecords = InContext.GetInstructionRecords();
	TArray<TArray<FInstructionRecord>> ReadRecordsPerInstruction, WrittenRecordsPerInstruction;
	
	// Find the max instruction index
	{
		int32 MaxInstructionIndex = 0;
		for(int32 RecordType = 0; RecordType < 2; RecordType++)
		{
			const TArray<FInstructionRecord>& Records = RecordType == 0 ? InstructionRecords.ReadRecords : InstructionRecords.WrittenRecords; 
			for(int32 RecordIndex = 0; RecordIndex < Records.Num(); RecordIndex++)
			{
				const FInstructionRecord& Record = Records[RecordIndex];
				if (Record.VM != InVMName)
				{
					continue;
				}
				MaxInstructionIndex = FMath::Max(MaxInstructionIndex, Record.InstructionIndex);
			}
		}
		ReadRecordsPerInstruction.AddZeroed(MaxInstructionIndex+1);
		WrittenRecordsPerInstruction.AddZeroed(MaxInstructionIndex+1);
	}

	// fill lookup tables per instruction / element
	for(int32 RecordType = 0; RecordType < 2; RecordType++)
	{
		const TArray<FInstructionRecord>& Records = RecordType == 0 ? InstructionRecords.ReadRecords : InstructionRecords.WrittenRecords; 
		TArray<TArray<FInstructionRecord>>& PerInstruction = RecordType == 0 ? ReadRecordsPerInstruction : WrittenRecordsPerInstruction;

		for(int32 RecordIndex = 0; RecordIndex < Records.Num(); RecordIndex++)
		{
			const FInstructionRecord& Record = Records[RecordIndex];
			if (Record.VM != InVMName)
			{
				continue;
			}
			PerInstruction[Record.InstructionIndex].Add(Record);
		}
	}

	// for each written transform / metadata on an instruction
	TArray<int32> InstructionsToVisit;
	TArray<FInstructionRecord> FilteredReadRecords;
	TArray<TTuple<FRigHierarchyRecord,FRigHierarchyRecord>> ReadRecordsToAddAtEnd;
	TMap<FRigVMOperand, TArray<int32>> OutputOperandToInstructions;

	for(int32 InstructionIndex = 0; InstructionIndex < Instructions.Num(); InstructionIndex++)
	{
		FRigVMOperandArray Operands = InVM->GetByteCode().GetOutputOperands(InstructionIndex);
		for (const FRigVMOperand& Operand : Operands)
		{
			const FRigVMOperand OperandNoRegisterOffset(Operand.GetMemoryType(), Operand.GetRegisterIndex());
			OutputOperandToInstructions.FindOrAdd(OperandNoRegisterOffset).Add(InstructionIndex);
		}
	}

	for(int32 InstructionIndex = 0; InstructionIndex < Instructions.Num(); InstructionIndex++)
	{
		if (!WrittenRecordsPerInstruction.IsValidIndex(InstructionIndex))
		{
			continue;
		}

		const TArray<FInstructionRecord>& WrittenRecords = WrittenRecordsPerInstruction[InstructionIndex];
		if(WrittenRecords.IsEmpty())
		{
			continue;
		}

		FilteredReadRecords.Reset();

		for(int32 WrittenRecordIndex = 0; WrittenRecordIndex < WrittenRecords.Num(); WrittenRecordIndex++)
		{
			InstructionsToVisit.Reset();
			InstructionsToVisit.Add(InstructionIndex);

			for(int32 InstructionToVisitIndex = 0; InstructionToVisitIndex < InstructionsToVisit.Num(); InstructionToVisitIndex++)
			{
				const int32 InstructionToVisit = InstructionsToVisit[InstructionToVisitIndex];

				if (ReadRecordsPerInstruction.IsValidIndex(InstructionToVisit))
				{
					const TArray<FInstructionRecord>& ReadRecords = ReadRecordsPerInstruction[InstructionToVisit];
					for(int32 ReadRecordIndex = 0; ReadRecordIndex < ReadRecords.Num(); ReadRecordIndex++)
					{
						const FInstructionRecord& ReadRecord = ReadRecords[ReadRecordIndex];
						FilteredReadRecords.AddUnique(ReadRecord);
					}
				}

				FRigVMOperandArray InputOperands = InVM->GetByteCode().GetInputOperands(InstructionToVisit);
				for(const FRigVMOperand InputOperand : InputOperands)
				{
					const FRigVMOperand InputOperandNoRegisterOffset(InputOperand.GetMemoryType(), InputOperand.GetRegisterIndex());

					if(const TArray<int32>* InstructionsWithOutputOperand = OutputOperandToInstructions.Find(InputOperandNoRegisterOffset))
					{
						for(int32 InstructionWithOutputOperand : *InstructionsWithOutputOperand)
						{
							InstructionsToVisit.AddUnique(InstructionWithOutputOperand);
						}
					}
				}
			}
		}

		for(const FInstructionRecord& WrittenRecord : WrittenRecords)
		{
			const FRigHierarchyRecord TargetRecord(
				WrittenRecord.MetadataName.IsNone() ? FRigHierarchyRecord::EType_RigElement : FRigHierarchyRecord::EType_Metadata,
				WrittenRecord.ElementIndex,
				WrittenRecord.MetadataName);

			const FRigHierarchyRecord InstructionRecord(
				FRigHierarchyRecord::EType_Instruction,
				WrittenRecord.InstructionIndex,
				WrittenRecord.VM);

			OutDependencies.FindOrAdd(TargetRecord).Add(InstructionRecord);

			for(const FInstructionRecord& FilteredReadRecord : FilteredReadRecords)
			{
				const FRigHierarchyRecord SourceRecord(
					FilteredReadRecord.MetadataName.IsNone() ? FRigHierarchyRecord::EType_RigElement : FRigHierarchyRecord::EType_Metadata,
					FilteredReadRecord.ElementIndex,
					FilteredReadRecord.MetadataName);

				ReadRecordsToAddAtEnd.Emplace(InstructionRecord, SourceRecord);
			}
		}
	}

	for (const TTuple<FRigHierarchyRecord,FRigHierarchyRecord>& Pair : ReadRecordsToAddAtEnd)
	{
		const FRigHierarchyRecord& Target = Pair.Get<0>();
		const FRigHierarchyRecord& Source = Pair.Get<1>();

		if (Target.IsInstruction())
		{
			if (const TSet<FRigHierarchyRecord>* SourceToTarget = OutDependencies.Find(Source))
			{
				if (SourceToTarget->Contains(Target))
				{
					continue;
				}
			}
		}
		
		OutDependencies.FindOrAdd(Pair.Get<0>()).Add(Pair.Get<1>());
	}

#endif
}

FRigDependenciesProviderForControlRig::FRigDependenciesProviderForControlRig(UControlRig* InControlRig, const FName& InEventName)
	: FRigDependenciesProviderForVM(InControlRig, InEventName)
{
}

const TRigHierarchyDependencyMap& FRigDependenciesProviderForControlRig::GetRigHierarchyDependencies() const
{
	if (const UModularRig* ModularRig = Cast<UModularRig>(GetControlRig()))
	{
		const FRigVMExtendedExecuteContext& ExtendedExecuteContext = ModularRig->GetRigVMExtendedExecuteContext();
		const FControlRigExecuteContext& Context = ExtendedExecuteContext.GetPublicData<FControlRigExecuteContext>();
		const uint32 CurrentRecordsHash = Context.GetInstructionRecordsHash(); 
	
		if (!CachedDependencies.IsEmpty() && RecordsHash == CurrentRecordsHash)
		{
			return CachedDependencies;
		}

		CachedDependencies.Reset();
		CachedReverseDependencies.Reset();
		
		ModularRig->ForEachModule([this, Context](const FRigModuleInstance* InModule) -> bool
		{
			if (UControlRig* ModularRig = InModule->GetRig())
			{
				if (const URigVM* VM = ModularRig->GetVM())
				{
					ComputeDependencies(Context, VM, InModule->Name, CachedDependencies);
				}
			}
			return true;
		});

		RecordsHash = CurrentRecordsHash;
		ReverseRecordsHash = UINT32_MAX;
		return CachedDependencies;
	}
	return FRigDependenciesProviderForVM::GetRigHierarchyDependencies();
}

// UE_ENABLE_OPTIMIZATION
