// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMTrace.h"
#include "ObjectTrace.h"
#include "RigVMCore/RigVMObjectArchive.h"
#include "RigVMHost.h"
#include "RigVMCore/RigVMExecuteContext.h"

#if RIGVM_TRACE_ENABLED

UE_TRACE_CHANNEL_DEFINE(RigVMChannel)
UE_TRACE_EVENT_DEFINE(RigVM, Literals);
UE_TRACE_EVENT_DEFINE(RigVM, Execute);

TAutoConsoleVariable<bool> CVarRigVMEnableRewindDebuggerTracing(TEXT("RigVM.EnableRewindDebugger"), 0, TEXT("Enable tracing of RigVM instances in RewindDebugger"));

void FRigVMTrace::RecordingStarted()
{
	if (!CVarRigVMEnableRewindDebuggerTracing.GetValueOnAnyThread())
	{
		return;
	}
	UE::Trace::ToggleChannel(TEXT("RigVM"), true);
}

void FRigVMTrace::RecordingStopped()
{
	UE::Trace::ToggleChannel(TEXT("RigVM"), false);
}

void FRigVMTrace::TraceRigVMEvaluation(const FRigVMExtendedExecuteContext& InContext)
{
	URigVM* VM = InContext.VM;
	
	bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(RigVMChannel);
	if (!bChannelEnabled || VM == nullptr)
	{
		return;
	}

	URigVMHost* Host = InContext.Host;
	if (!Host || CANNOT_TRACE_OBJECT(Host))
	{
		return;
	}
	
	// determine the world this host is using within.
	// for control rig this funnels through the object
	// binding and will find the level this is instantiated within.
	UWorld* World = Host->GetWorld();
	if (!World || CANNOT_TRACE_OBJECT(VM))
	{
		return;
	}

	TRACE_OBJECT(Host);

	const bool bTraceLiterals = TRACE_OBJECT(VM);
	constexpr bool bTraceExecute = true; 

	FRigVMTraceArchive LiteralMemoryArchive;
	if (bTraceLiterals)
	{
		FRigVMTraceArchiveWriter LiteralMemoryWriter(LiteralMemoryArchive);
		LiteralMemoryWriter << VM->GetDefaultLiteralMemory();
	}

	FRigVMTraceArchive WorkMemoryArchive;
	if(bTraceExecute)
	{
		FRigVMTraceArchiveWriter WorkMemoryWriter(WorkMemoryArchive);
		WorkMemoryWriter << const_cast<FRigVMMemoryStorageStruct&>(InContext.WorkMemoryStorage);
	}

	FRigVMTraceArchive DebugMemoryArchive;
	if(bTraceExecute)
	{
		FRigVMTraceArchiveWriter DebugMemoryWriter(DebugMemoryArchive);
		DebugMemoryWriter << const_cast<FRigVMMemoryStorageStruct&>(InContext.DebugMemoryStorage);
	}

	FRigVMTraceArchive ExternalMemoryArchive;
	if (bTraceExecute)
	{
		FRigVMTraceArchiveWriter ExternalMemoryWriter(ExternalMemoryArchive);
		{
			FBinaryArchiveFormatter BinaryArchiveFormatter(ExternalMemoryWriter);
			{
				FStructuredArchive StructuredArchive(BinaryArchiveFormatter);
				{
					FStructuredArchive::FRecord RootRecord = StructuredArchive.Open().EnterRecord();
					{
						const TArray<FRigVMExternalVariable> ExternalVariables = VM->GetExternalVariables(InContext);
						TArray<FRigVMExternalVariable> FilteredExternalVariables;
						for (const FRigVMExternalVariable& ExternalVariable : ExternalVariables)
						{
							if (ExternalVariable.GetProperty() && ExternalVariable.GetMemory())
							{
								FilteredExternalVariables.Add(ExternalVariable);
							}
						}
						
						int32 NumFilteredExternalVariables = FilteredExternalVariables.Num();
						ExternalMemoryWriter << NumFilteredExternalVariables;
						for (FRigVMExternalVariable& FilteredExternalVariable : FilteredExternalVariables)
						{
							check (FilteredExternalVariable.GetProperty() && FilteredExternalVariable.GetMemory())

							FStructuredArchiveSlot PropertyField = RootRecord.EnterField(*FilteredExternalVariable.GetProperty()->GetName());
							FilteredExternalVariable.GetProperty()->SerializeItem(PropertyField, FilteredExternalVariable.GetMemory());
						}
					}
				}
			}
		}
	}

	FRigVMTraceArchive DrawInterfaceArchive;
	if (bTraceExecute)
	{
		FRigVMTraceArchiveWriter DrawInterfaceWriter(DrawInterfaceArchive);
		{
			FBinaryArchiveFormatter BinaryArchiveFormatter(DrawInterfaceWriter);
			{
				FStructuredArchive StructuredArchive(BinaryArchiveFormatter);
				{
					FStructuredArchive::FRecord RootRecord = StructuredArchive.Open().EnterRecord();
					{
						if (const FProperty* DrawInterfaceProperty = URigVMHost::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(URigVMHost, DrawInterface)))
						{
							FStructuredArchiveSlot PropertyField = RootRecord.EnterField(*DrawInterfaceProperty->GetName());
							DrawInterfaceProperty->SerializeItem(PropertyField, &Host->GetDrawInterface());
						}
						if (const FProperty* DrawContainerProperty = URigVMHost::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(URigVMHost, DrawContainer)))
						{
							FStructuredArchiveSlot PropertyField = RootRecord.EnterField(*DrawContainerProperty->GetName());
							DrawContainerProperty->SerializeItem(PropertyField, &Host->GetDrawContainer());
						}
					}
				}
			}
		}
	}

	FRigVMTraceArchive HostConstantDataArchive;
	if (bTraceLiterals)
	{
		FRigVMTraceArchiveWriter HostConstantDataWriter(HostConstantDataArchive);
		Host->TraceConstantData(HostConstantDataWriter);
	}

	FRigVMTraceArchive HostExecuteDataArchive;
	if (bTraceExecute)
	{
		FRigVMTraceArchiveWriter HostExecuteDataWriter(HostExecuteDataArchive);
		Host->TraceExecuteData(HostExecuteDataWriter);
	}

	FString JoinedEntries;
	if (bTraceExecute)
	{
		TArray<FString> Entries;
		for (const int32& EntryIndex : InContext.EntriesBeingExecuted)
		{
			if (EntryIndex >= 0 && EntryIndex < VM->GetByteCode().NumEntries())
			{
				Entries.AddUnique(VM->GetByteCode().GetEntry(EntryIndex).Name.ToString());
			}
		}
		if (Entries.Num() > 0)
		{
			JoinedEntries = RigVMStringUtils::JoinStrings(Entries, TEXT(","));
		}
	}

	static const TArray<int32> EmptyInt32Array;
	static const TArray<uint64> EmptyUInt64Array;

#if WITH_EDITOR
	FRigVMInstructionVisitInfo* InstructionVisitInfo = InContext.GetRigVMInstructionVisitInfo();
	const TArray<int32>& VisitedInstructions = InstructionVisitInfo ? InstructionVisitInfo->GetInstructionVisitOrder() : EmptyInt32Array;

	FRigVMProfilingInfo* ProfilingInfo = InContext.GetRigVMProfilingInfo();
	uint64 OverallCycles = ProfilingInfo ? ProfilingInfo->GetOverallCycles() : 0;
	const TArray<uint64>& InstructionCycles = ProfilingInfo ? ProfilingInfo->InstructionCyclesDuringLastRun : EmptyUInt64Array;
#else
	const TArray<int32>& VisitedInstructions = EmptyInt32Array;
	uint64 OverallCycles = 0;
	const TArray<uint64>& InstructionCycles = EmptyUInt64Array;
#endif

	if (bTraceLiterals)
	{
		LiteralMemoryArchive.Compress();
		HostConstantDataArchive.Compress();

		FString HostGeneratedBy;
#if WITH_EDITOR
		if (const UClass* Class = Host->GetClass())
		{
			if (const UObject* GeneratedBy = Class->ClassGeneratedBy.Get())
			{
				if (const UPackage* Package = GeneratedBy->GetOutermost())
				{
					HostGeneratedBy = Package->GetPathName();
				}
			}
		}
#endif

		UE_TRACE_LOG(RigVM, Literals, RigVMChannel)
		<< Literals.Cycles(FPlatformTime::Cycles64())
		<< Literals.RecordingTime(FObjectTrace::GetObjectWorldElapsedTime(World))
		<< Literals.RigVMObjectVersion(FRigVMObjectVersion::LatestVersion)
		<< Literals.HostId(FObjectTrace::GetObjectId(Host))
		<< Literals.VMHash(InContext.VMHash)
		<< Literals.ByteCodeHash(VM->GetByteCode().GetByteCodeHash())
		<< Literals.LiteralMemory(LiteralMemoryArchive.GetOverallData(), LiteralMemoryArchive.OverallNum())
		<< Literals.HostGeneratedBy(*HostGeneratedBy, HostGeneratedBy.Len())
		<< Literals.HostConstantData(HostConstantDataArchive.GetOverallData(), HostConstantDataArchive.OverallNum());
	}

	if (bTraceExecute)
	{
		UE_TRACE_LOG(RigVM, Execute, RigVMChannel)
		<< Execute.Cycles(FPlatformTime::Cycles64())
		<< Execute.RecordingTime(FObjectTrace::GetObjectWorldElapsedTime(World))
		<< Execute.AbsoluteTime(Host->GetAbsoluteTime())
		<< Execute.DeltaTime(Host->GetDeltaTime())
		<< Execute.HostId(FObjectTrace::GetObjectId(Host))
		<< Execute.WorldId(FObjectTrace::GetObjectId(World))
		<< Execute.RigVMObjectVersion(FRigVMObjectVersion::LatestVersion)
		<< Execute.WorkMemory(WorkMemoryArchive.GetOverallData(), WorkMemoryArchive.OverallNum())
		<< Execute.DebugMemory(DebugMemoryArchive.GetOverallData(), DebugMemoryArchive.OverallNum())
		<< Execute.ExternalMemory(ExternalMemoryArchive.GetOverallData(), ExternalMemoryArchive.OverallNum())
		<< Execute.Entries(*JoinedEntries, JoinedEntries.Len())
		<< Execute.VisitedInstructions(VisitedInstructions.GetData(), VisitedInstructions.Num())
		<< Execute.OverallCycles(OverallCycles)
		<< Execute.InstructionCycles(InstructionCycles.GetData(), InstructionCycles.Num())
		<< Execute.DrawInterface(DrawInterfaceArchive.GetOverallData(), DrawInterfaceArchive.OverallNum())
		<< Execute.HostExecuteData(HostExecuteDataArchive.GetOverallData(), HostExecuteDataArchive.OverallNum());
	}
}

#endif

