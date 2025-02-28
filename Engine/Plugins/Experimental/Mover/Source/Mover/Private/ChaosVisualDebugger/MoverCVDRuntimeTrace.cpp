// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVisualDebugger/MoverCVDRuntimeTrace.h"

#if WITH_CHAOS_VISUAL_DEBUGGER

#include "MoverCVDDataWrappers.h"
#include "MoverSimulationTypes.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "ChaosVisualDebugger/ChaosVisualDebuggerTrace.h"
#include "MoverComponent.h"
#include "Chaos/PhysicsObjectInterface.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "ChaosVisualDebugger/ChaosVDTraceMacros.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Interfaces/IPhysicsComponent.h"
#include "Engine/World.h"

CVD_DEFINE_OPTIONAL_DATA_CHANNEL(MoverData, EChaosVDDataChannelInitializationFlags::CanChangeEnabledState)

// FSkipObjectRefsMemoryWriter and FSkipObjectRefsMemoryReader are a 
// workaround for serializing mover info structs with object references in them, such as the mover base
// Ultimately we might want to attempt to translate the object to a particle ID and resolve that on the CVD side
// by customizing the display and show the particle ID instead
class FSkipObjectRefsMemoryWriter : public FMemoryWriter
{
public:
	FSkipObjectRefsMemoryWriter(TArray<uint8, TSizedDefaultAllocator<32>>& InBytes, bool bIsPersistent = false, bool bSetOffset = false, const FName InArchiveName = NAME_None)
		: FMemoryWriter(InBytes, bIsPersistent, bSetOffset, InArchiveName)
	{
	}

	virtual FArchive& operator<<(struct FObjectPtr& Value)
	{
		return *this;
	}
};
class FSkipObjectRefsMemoryReader : public FMemoryReader
{
public:
	FSkipObjectRefsMemoryReader(const TArray<uint8, TSizedDefaultAllocator<32>>& InBytes, bool bIsPersistent = false)
		: FMemoryReader(InBytes, bIsPersistent)
	{
	}

	virtual FArchive& operator<<(struct FObjectPtr& Value)
	{
		return *this;
	}
};

void FMoverCVDRuntimeTrace::UnwrapSimData(const FMoverCVDSimDataWrapper& InSimDataWrapper, TSharedPtr<FMoverInputCmdContext>& OutInputCmd, TSharedPtr<FMoverSyncState>& OutSyncState)
{
	// Consider using Chaos::VisualDebugger::FChaosVDMemoryReader

	// Input Cmd
	{
		// Deserialize into a new struct allocated dynamically
		FMemoryReader ArReader(InSimDataWrapper.InputCmdBytes, true);
		FMoverInputCmdContext* NewStruct = new FMoverInputCmdContext;
		FMoverInputCmdContext::StaticStruct()->SerializeBin(ArReader, NewStruct);
		// Input cmd's Collection of Custom Input Structs
		FSkipObjectRefsMemoryReader ArInputCollectionReader(InSimDataWrapper.InputMoverDataCollectionBytes, true);
		NewStruct->InputCollection.SerializeDebugData(ArInputCollectionReader);
		OutInputCmd = TSharedPtr<FMoverInputCmdContext>(NewStruct);
	}

	// Sync State
	{
		// Deserialize into a new struct allocated dynamically
		FMemoryReader ArReader(InSimDataWrapper.SyncStateBytes, true);
		FMoverSyncState* NewStruct = new FMoverSyncState;
		FMoverSyncState::StaticStruct()->SerializeBin(ArReader, NewStruct);
		OutSyncState = TSharedPtr<FMoverSyncState>(NewStruct);
	}
}

void FMoverCVDRuntimeTrace::WrapSimData(uint32 SolverID, uint32 ParticleID, const FMoverInputCmdContext& InInputCmd, const FMoverSyncState& InSyncState, FMoverCVDSimDataWrapper& OutSimDataWrapper)
{
	OutSimDataWrapper.SolverID = SolverID;
	OutSimDataWrapper.ParticleID = ParticleID;

	// Consider using Chaos::VisualDebugger::FChaosVDMemoryWriter

	// Input Cmd
	{
		FMemoryWriter ArWriter(OutSimDataWrapper.InputCmdBytes, true);
		// This is not version friendly, we need to instead use SerializeTagParticles. Slower and Sergio is working on a faster version, but it's not available yet.
		InInputCmd.StaticStruct()->SerializeBin(ArWriter, &const_cast<FMoverInputCmdContext&>(InInputCmd));
	}

	// Input cmd's Collection of Custom Input Structs
	{
		FSkipObjectRefsMemoryWriter ArWriter(OutSimDataWrapper.InputMoverDataCollectionBytes, true);
		const_cast<FMoverInputCmdContext&>(InInputCmd).InputCollection.SerializeDebugData(ArWriter);
	}

	// Sync State
	{
		FMemoryWriter ArWriter(OutSimDataWrapper.SyncStateBytes, true);
		// This is not version friendly, we need to instead use SerializeTagParticles. Slower and Sergio is working on a faster version, but it's not available yet.
		InSyncState.StaticStruct()->SerializeBin(ArWriter, &const_cast<FMoverSyncState&>(InSyncState));
	}
}

void FMoverCVDRuntimeTrace::TraceMoverData(UMoverComponent* MoverComponent, const FMoverInputCmdContext* InputCmd, const FMoverSyncState* SyncState)
{
	if (!FChaosVisualDebuggerTrace::IsTracing())
	{
		return;
	}

	if (!CVDDC_MoverData->IsChannelEnabled())
	{
		return;
	}
	
	if (!InputCmd || !SyncState)
	{
		return;
	}

	if (UWorld* World = MoverComponent->GetWorld())
	{
		int32 ParticleID = INDEX_NONE;
		if (const IPhysicsComponent* PhysicsComponent = Cast<IPhysicsComponent>(MoverComponent->GetUpdatedComponent()))
		{
			Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
			const Chaos::FPhysicsObject* PhysicsObject = PhysicsComponent ? PhysicsComponent->GetPhysicsObjectById(0) : nullptr; // get the root physics object
			const Chaos::FGeometryParticleHandle* ParticleHandle = PhysicsObject? Interface.GetParticle(PhysicsObject) : nullptr;
			ParticleID = ParticleHandle ? ParticleHandle->UniqueIdx().Idx : INDEX_NONE;
		}

		int32 SolverID = CVD_TRACE_GET_SOLVER_ID_FROM_WORLD(World);
		TraceMoverDataPrivate(SolverID, ParticleID, InputCmd, SyncState);
	}
}

void FMoverCVDRuntimeTrace::TraceMoverDataPrivate(uint32 SolverID, uint32 ParticleID, const FMoverInputCmdContext* InputCmd, const FMoverSyncState* SyncState)
{
	FMoverCVDSimDataWrapper SimDataWrapper;
	WrapSimData(SolverID, ParticleID, *InputCmd, *SyncState, SimDataWrapper);
	SimDataWrapper.MarkAsValid();

	FChaosVDScopedTLSBufferAccessor TLSDataBuffer;
	Chaos::VisualDebugger::WriteDataToBuffer(TLSDataBuffer.BufferRef, SimDataWrapper);

	FChaosVisualDebuggerTrace::TraceBinaryData(TLSDataBuffer.BufferRef, FMoverCVDSimDataWrapper::WrapperTypeName);
}

#endif // WITH_CHAOS_VISUAL_DEBUGGER
