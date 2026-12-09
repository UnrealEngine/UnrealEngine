// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosModularVehicle/ChaosSimModuleManagerAsyncCallback.h"

#include "ChaosModularVehicle/ModularVehicleBaseComponent.h"
#include "ChaosModularVehicle/ModularVehicleSimulationCU.h"
#include "ChaosModularVehicle/ModuleInputTokenStore.h"
#include "PBDRigidsSolver.h"
#include "ChaosModularVehicle/ModularVehicleBaseComponent.h"
#include "ChaosModularVehicle/ModuleInputTokenStore.h"
#include "GeometryCollection/GeometryCollectionParticlesData.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "PhysicsProxy/ClusterUnionPhysicsProxy.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "SimModule/ModuleFactoryRegister.h"
#include "Chaos/ClusterUnionManager.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Misc/Crc.h"
#include "Net/Core/NetBitArray.h"
#include "Net/Iris/ReplicationSystem/StructNetTokenDataStoreHelper.h"
#include "Physics/NetworkPhysicsSnapshotCodec.h"
#include "UObject/CoreNet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosSimModuleManagerAsyncCallback)

FSimModuleDebugParams GSimModuleDebugParams;

extern bool bModularVehicle_OutputData_Reuse;

DECLARE_CYCLE_STAT(TEXT("AsyncCallback:OnPreSimulate_Internal"), STAT_AsyncCallback_OnPreSimulate, STATGROUP_ChaosSimModuleManager);
DECLARE_CYCLE_STAT(TEXT("AsyncCallback:OnContactModification_Internal"), STAT_AsyncCallback_OnContactModification, STATGROUP_ChaosSimModuleManager);
DECLARE_CYCLE_STAT(TEXT("AsyncCallback:OnPostSolve_Internal"), STAT_AsyncCallback_OnPostSolve, STATGROUP_ChaosSimModuleManager);

namespace ChaosModularVehicleCVars
{
	bool bEnableStateReducedBandwidth = false;
	FAutoConsoleVariableRef EnableStateReducedBandwidth(TEXT("p.ModularVehicle.EnableStateReducedBandwidth"), bEnableStateReducedBandwidth, TEXT("Enable/Disable NetTokens and DeltaSerialization path for State of Modular Vehicles. Default: false"));
	bool bEnableInputReducedBandwidth = false;
	FAutoConsoleVariableRef EnableInputReducedBandwidth(TEXT("p.ModularVehicle.EnableInputReducedBandwidth"), bEnableInputReducedBandwidth, TEXT("Enable/Disable NetTokens and DeltaSerialization path for Input of Modular Vehicles. Default: false"));
	bool bEnableInputBatchDelta = false;
	FAutoConsoleVariableRef CVarEnableInputBatchDelta(TEXT("p.ModularVehicle.EnableInputBatchDelta"), bEnableInputBatchDelta, TEXT("With p.ModularVehicle.EnableInputReducedBandwidth, send an input that equals the previous input as one bit, and omit the layout token when the layout repeats. Default: false"));
	bool bEnableStateNetSerializeDebugPrinting = false;
	FAutoConsoleVariableRef EnableStateNetSerializeDebugPrinting(TEXT("p.ModularVehicle.EnableStateNetSerializeDebugPrinting"), bEnableStateNetSerializeDebugPrinting, TEXT("Enable/Disable debug logging during NetSerialization. Default: false"));
	int32 ResimOutputMode = 0;
	FAutoConsoleVariableRef CVarResimOutputMode(TEXT("p.ModularVehicle.ResimOutputMode"), ResimOutputMode, TEXT("Processing mode for sim outputs during resim. 0 = none (default), 1 = last resim frame only, 2 = all frames."));

	/** The p.ModularVehicle.ResimOutputMode values. */
	enum class EResimOutputMode : int32
	{
		None = 0,
		FinalResimFrameOnly = 1,
		AllFrames = 2,
	};
};

bool FModularVehicleSimulation::ShouldFillOutputState(const Chaos::FPBDRigidsSolver& Solver)
{
	if (Solver.GetEvolution() == nullptr)
	{
		return true;
	}

	using ChaosModularVehicleCVars::EResimOutputMode;
	switch (static_cast<EResimOutputMode>(ChaosModularVehicleCVars::ResimOutputMode))
	{
		case EResimOutputMode::None:
		{
			return !Solver.GetEvolution()->IsResimming();
		}
		case EResimOutputMode::FinalResimFrameOnly:
		{
			const Chaos::FRewindData* RewindData = Solver.GetRewindData();
			return !Solver.GetEvolution()->IsResimming() || (RewindData && RewindData->IsFinalResim());
		}
		case EResimOutputMode::AllFrames:
		{
			return true;
		}
		default:
		{
			return false;
		}
	}
}

namespace ChaosModularVehicleSnapshotCodec
{
	/** Limits for the inline layouts, which reject a corrupt count before allocating. The writer and the reader must agree. */
	constexpr uint32 MaxSnapshotModules = 256;
	constexpr uint32 MaxSnapshotInputs = 256;

	/** The full serialization of a module, from the cache when it has the module */
	static const UE::NetworkPhysics::FSnapshotBits& GetModuleBits(Chaos::FModuleNetData& Module, UE::NetworkPhysics::FSnapshotBitCache* Cache, UE::NetworkPhysics::FSnapshotBits& Scratch)
	{
		if (Cache)
		{
			if (const UE::NetworkPhysics::FSnapshotBits* Found = Cache->Find(&Module))
			{
				return *Found;
			}
		}
		// Saving does not change the module. Module Serialize may cast the archive to FNetBitWriter.
		FNetBitWriter Writer(0);
		// FBitWriter copies whole source bytes into an empty writer, and a later 1-bit write ORs into those bits.
		// The leading bit keeps the module's first write off that path, as in the snapshot stream.
		bool bLeadingBit = false;
		Writer.SerializeBits(&bLeadingBit, 1);
		Module.Serialize(Writer);
		UE::NetworkPhysics::FSnapshotBits& Bits = Cache ? Cache->Add(&Module) : Scratch;
		Bits.NumBits = Writer.GetNumBits();
		Bits.Bytes = TArray<uint8>(Writer.GetData(), static_cast<int32>(Writer.GetNumBytes()));
		// Compare only the written bits
		if (const int64 UsedBitsInLastByte = Bits.NumBits & 7)
		{
			Bits.Bytes.Last() &= static_cast<uint8>((1 << UsedBitsInLastByte) - 1);
		}
		return Bits;
	}

	/** Whether two modules write the same bits, which is the test for the snapshot's unchanged bit */
	static bool IsModuleDataEqual(Chaos::FModuleNetData& Data, Chaos::FModuleNetData& Base)
	{
		if (&Data == &Base)
		{
			return true;
		}
		// The reader copies the base with CopyFrom, which requires the same type and SimArrayIndex
		if (Data.GetSimType() != Base.GetSimType() || Data.SimArrayIndex != Base.SimArrayIndex)
		{
			return false;
		}
		const UE::NetworkPhysics::FSnapshotCodecContext& Context = UE::NetworkPhysics::GetSnapshotCodecContext();
		UE::NetworkPhysics::FSnapshotBits DataScratch;
		UE::NetworkPhysics::FSnapshotBits BaseScratch;
		const UE::NetworkPhysics::FSnapshotBits& DataBits = GetModuleBits(Data, Context.RecordBitCache, DataScratch);
		const UE::NetworkPhysics::FSnapshotBits& BaseBits = GetModuleBits(Base, Context.BaseBitCache, BaseScratch);
		return DataBits.NumBits == BaseBits.NumBits && FMemory::Memcmp(DataBits.Bytes.GetData(), BaseBits.Bytes.GetData(), DataBits.Bytes.Num()) == 0;
	}

	/**
	 * The state layout without a NetToken: one bit when the module types and indexes equal the delta source's, else the
	 * layout inline; then one bit per module for whether it is sent.
	 */
	static bool SerializeStateLayout(FArchive& Ar, FNetworkModularVehicleStateNetTokenData& Layout, const Chaos::FModuleNetDataArray& DeltaModules)
	{
		FNetworkModularVehicleStateNetTokenData DeltaLayout;
		DeltaLayout.Init(DeltaModules);

		bool bSameLayout = Ar.IsSaving() && Layout.Hashes == DeltaLayout.Hashes && Layout.Indexes == DeltaLayout.Indexes;
		Ar.SerializeBits(&bSameLayout, 1);
		uint32 NumModules = Layout.Hashes.Num();
		if (bSameLayout)
		{
			Layout.Hashes = DeltaLayout.Hashes;
			Layout.Indexes = DeltaLayout.Indexes;
			NumModules = Layout.Hashes.Num();
		}
		else
		{
			Ar.SerializeIntPacked(NumModules);
			if (NumModules > MaxSnapshotModules)
			{
				Ar.SetError();
				return false;
			}
			if (Ar.IsLoading())
			{
				Layout.Hashes.SetNum(NumModules);
				Layout.Indexes.SetNum(NumModules);
			}
			for (uint32 Index = 0; Index < NumModules; ++Index)
			{
				Ar << Layout.Hashes[Index];
				uint32 IndexPlusOne = static_cast<uint32>(Layout.Indexes[Index] + 1);
				Ar.SerializeIntPacked(IndexPlusOne);
				if (IndexPlusOne > static_cast<uint32>(MAX_int32))
				{
					Ar.SetError();
					return false;
				}
				Layout.Indexes[Index] = static_cast<int32>(IndexPlusOne) - 1;
			}
		}
		Layout.ModuleShouldSerialize.SetNum(NumModules);
		for (uint32 Index = 0; Index < NumModules; ++Index)
		{
			bool bShouldSerialize = Layout.ModuleShouldSerialize[Index];
			Ar.SerializeBits(&bShouldSerialize, 1);
			Layout.ModuleShouldSerialize[Index] = bShouldSerialize;
		}
		return !Ar.IsError();
	}

	/** The input layout without a NetToken */
	static bool SerializeInputLayout(FArchive& Ar, FModuleInputNetTokenData& Layout)
	{
		uint32 NumInputs = Layout.Types.Num();
		Ar.SerializeIntPacked(NumInputs);
		if (NumInputs > MaxSnapshotInputs)
		{
			Ar.SetError();
			return false;
		}
		if (Ar.IsLoading())
		{
			Layout.Types.SetNum(NumInputs);
			Layout.DecayValues.SetNum(NumInputs);
		}
		for (uint32 Index = 0; Index < NumInputs; ++Index)
		{
			Ar << Layout.Types[Index];
			if (Layout.Types[Index] > static_cast<uint8>(EModuleInputValueType::MInteger))
			{
				Ar.SetError();
				return false;
			}
			bool bDecay = Layout.DecayValues[Index];
			Ar.SerializeBits(&bDecay, 1);
			Layout.DecayValues[Index] = bDecay;
		}
		return !Ar.IsError();
	}

	/** Whether a layout that arrived as a NetToken meets what SerializeInputLayout enforces while it reads an inline layout */
	static bool IsValidInputLayout(const FModuleInputNetTokenData& Layout)
	{
		if (Layout.Types.Num() != Layout.DecayValues.Num() || static_cast<uint32>(Layout.Types.Num()) > MaxSnapshotInputs)
		{
			return false;
		}
		for (const uint8 Type : Layout.Types)
		{
			if (Type > static_cast<uint8>(EModuleInputValueType::MInteger))
			{
				return false;
			}
		}
		return true;
	}
}

namespace ChaosModularVehicleBatchDelta
{
	/** Compares the fields that the layout token carries */
	static bool HasSameLayout(const TArray<FModuleInputValue>& InputValues, const TArray<FModuleInputValue>& PreviousInputValues)
	{
		if (InputValues.Num() != PreviousInputValues.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < InputValues.Num(); ++Index)
		{
			if (InputValues[Index].GetValueType() != PreviousInputValues[Index].GetValueType()
				|| InputValues[Index].ShouldApplyInputDecay() != PreviousInputValues[Index].ShouldApplyInputDecay())
			{
				return false;
			}
		}
		return true;
	}

	/** The flags that the per value unchanged test of DeltaNetSerialize does not compare */
	static bool HasSameFlags(const FModuleInputValue& Value, const FModuleInputValue& PreviousValue)
	{
		return Value.ShouldApplyInputDecay() == PreviousValue.ShouldApplyInputDecay()
			&& Value.ShouldInverseInputDecay() == PreviousValue.ShouldInverseInputDecay()
			&& Value.ShouldClearAfterConsumed() == PreviousValue.ShouldClearAfterConsumed();
	}

	static bool HasSameFlags(const TArray<FModuleInputValue>& InputValues, const TArray<FModuleInputValue>& PreviousInputValues)
	{
		for (int32 Index = 0; Index < InputValues.Num(); ++Index)
		{
			if (!HasSameFlags(InputValues[Index], PreviousInputValues[Index]))
			{
				return false;
			}
		}
		return true;
	}

	/** Call only when HasSameLayout is true */
	static bool HasSameValues(FModularVehicleInputs& Inputs, FModularVehicleInputs& PreviousInputs)
	{
		if (Inputs.Reverse != PreviousInputs.Reverse || Inputs.KeepAwake != PreviousInputs.KeepAwake)
		{
			return false;
		}
		const TArray<FModuleInputValue>& InputValues = Inputs.Container.AccessInputValues();
		const TArray<FModuleInputValue>& PreviousInputValues = PreviousInputs.Container.AccessInputValues();
		for (int32 Index = 0; Index < InputValues.Num(); ++Index)
		{
			if (!InputValues[Index].IsSameForDeltaNetSerialize(PreviousInputValues[Index]))
			{
				return false;
			}
		}
		return true;
	}
}

/**
 * The compact encoding of the input relay. Both ends assume the layout of a template input: the count, and per value
 * the type and the flags. An entry carries only which values are non-zero or changed, and their payloads.
 */
namespace ChaosModularVehicleRelayCodec
{
	static TArray<FModuleInputValue>& GetValues(const FNetworkModularVehicleInputs& Inputs)
	{
		// The container has no const accessor; the callers only read
		return const_cast<FNetworkModularVehicleInputs&>(Inputs).VehicleInputs.Container.AccessInputValues();
	}

	static bool HasLayoutOf(const FModuleInputValue& Value, const FModuleInputValue& LayoutValue, const bool bWithPresence)
	{
		return Value.GetValueType() == LayoutValue.GetValueType() && (!bWithPresence || Value.HasValue() == LayoutValue.HasValue())
			&& ChaosModularVehicleBatchDelta::HasSameFlags(Value, LayoutValue);
	}

	/** The count and the types, which the compact encoding requires. The flags go out as differences. */
	static bool HasSameTypes(const TArray<FModuleInputValue>& Values, const TArray<FModuleInputValue>& LayoutValues)
	{
		if (Values.Num() != LayoutValues.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			if (Values[Index].GetValueType() != LayoutValues[Index].GetValueType())
			{
				return false;
			}
		}
		return true;
	}

	static void SerializeIndexSet(FArchive& Ar, TArray<int32>& Indices, const int32 NumValues);

	/**
	 * Writes or reads the values whose flags, and with bWithPresence the presence, differ from Base: one bit when none
	 * differ, else their indices and the bits of each. On load, Values holds a copy of Base and takes the differences.
	 */
	static void SerializeLayoutDifferences(FArchive& Ar, TArray<FModuleInputValue>& Values, const TArray<FModuleInputValue>& Base, const bool bWithPresence)
	{
		TArray<int32> Indices;
		if (Ar.IsSaving())
		{
			for (int32 Index = 0; Index < Values.Num(); ++Index)
			{
				if (!HasLayoutOf(Values[Index], Base[Index], bWithPresence))
				{
					Indices.Add(Index);
				}
			}
		}
		bool bHasDifferences = !Indices.IsEmpty();
		Ar.SerializeBits(&bHasDifferences, 1);
		if (!bHasDifferences)
		{
			return;
		}
		SerializeIndexSet(Ar, Indices, Values.Num());
		if (Ar.IsError())
		{
			return;
		}
		for (const int32 Index : Indices)
		{
			FModuleInputValue& Value = Values[Index];
			uint32 Bits = (Value.ShouldApplyInputDecay() ? 1U : 0U) | (Value.ShouldInverseInputDecay() ? 2U : 0U)
				| (Value.ShouldClearAfterConsumed() ? 4U : 0U) | (Value.HasValue() ? 8U : 0U);
			if (Ar.IsLoading())
			{
				Bits = 0;
			}
			Ar.SerializeBits(&Bits, bWithPresence ? 4 : 3);
			if (Ar.IsLoading())
			{
				Value.SetApplyInputDecay((Bits & 1U) != 0);
				Value.SetInverseInputDecay((Bits & 2U) != 0);
				Value.SetClearAfterConsumed((Bits & 4U) != 0);
				if (bWithPresence)
				{
					Value.SetHasValue((Bits & 8U) != 0);
				}
			}
		}
	}

	/** Writes or reads a set of value indices: a bit per value, or a count and the indices when that is shorter */
	static void SerializeIndexSet(FArchive& Ar, TArray<int32>& Indices, const int32 NumValues)
	{
		const uint32 IndexBits = FMath::CeilLogTwo(static_cast<uint32>(FMath::Max(NumValues, 2)));
		const uint32 CountBits = FMath::CeilLogTwo(static_cast<uint32>(NumValues + 1));
		bool bSparse = Ar.IsSaving() && CountBits + Indices.Num() * IndexBits < static_cast<uint32>(NumValues);
		Ar.SerializeBits(&bSparse, 1);
		if (bSparse)
		{
			uint32 Count = Indices.Num();
			if (Ar.IsLoading())
			{
				Count = 0;
			}
			Ar.SerializeBits(&Count, CountBits);
			if (Ar.IsLoading())
			{
				if (Count > static_cast<uint32>(NumValues))
				{
					Ar.SetError();
					return;
				}
				Indices.SetNum(Count);
			}
			for (int32& Index : Indices)
			{
				uint32 Value = Ar.IsLoading() ? 0U : static_cast<uint32>(Index);
				Ar.SerializeBits(&Value, IndexBits);
				if (Ar.IsLoading())
				{
					if (Value >= static_cast<uint32>(NumValues))
					{
						Ar.SetError();
						return;
					}
					Index = static_cast<int32>(Value);
				}
			}
			return;
		}
		if (Ar.IsLoading())
		{
			Indices.Reset();
		}
		for (int32 Index = 0; Index < NumValues; ++Index)
		{
			bool bInSet = Ar.IsSaving() && Indices.Contains(Index);
			Ar.SerializeBits(&bInSet, 1);
			if (Ar.IsLoading() && bInSet)
			{
				Indices.Add(Index);
			}
		}
	}
}

uint16 FNetworkModularVehicleInputs::GetRelayLayoutHash(const FNetworkPhysicsData& Layout, const uint8 QuantizationType)
{
	const TArray<FModuleInputValue>& Values = ChaosModularVehicleRelayCodec::GetValues(static_cast<const FNetworkModularVehicleInputs&>(Layout));
	TArray<uint8, TInlineAllocator<64>> Bytes;
	Bytes.Add(QuantizationType);
	for (const FModuleInputValue& Value : Values)
	{
		// Not the presence, which changes during play and which the first entry of a record sends
		const uint32 Bits = static_cast<uint32>(Value.GetValueType())
			| (Value.ShouldApplyInputDecay() ? 1U << 3 : 0U) | (Value.ShouldInverseInputDecay() ? 1U << 4 : 0U)
			| (Value.ShouldClearAfterConsumed() ? 1U << 5 : 0U);
		Bytes.Add(static_cast<uint8>(Bits));
	}
	return static_cast<uint16>(FCrc::MemCrc32(Bytes.GetData(), Bytes.Num()));
}

UE_NET_IMPLEMENT_NAMED_NETTOKEN_STRUCT_SERIALIZERS(ModuleInputNetTokenData)
UE_NET_IMPLEMENT_NAMED_NETTOKEN_STRUCT_SERIALIZERS(NetworkModularVehicleStateNetTokenData)


// Resolve physics-thread particle handle from proxy.
// Returns null if proxy is invalid or pending destruction.
// Mirrors ChaosVehicle's Proxy->GetPhysicsThreadAPI() pattern but handles
// both SingleParticle and ClusterUnion proxy types.
static Chaos::FPBDRigidParticleHandle* ResolveRigidParticleHandle(IPhysicsProxyBase* Proxy)
{
	using namespace Chaos;

	if (!Proxy)
	{
		return nullptr;
	}

	switch (Proxy->GetType())
	{
		case EPhysicsProxyType::SingleParticleProxy:
		{
			FSingleParticlePhysicsProxy* SPProxy = static_cast<FSingleParticlePhysicsProxy*>(Proxy);
			FGeometryParticleHandle* Handle = SPProxy->GetHandle_LowLevel();
			return Handle ? Handle->CastToRigidParticle() : nullptr;
		}
		case EPhysicsProxyType::ClusterUnionProxy:
		{
			FClusterUnionPhysicsProxy* CUProxy = static_cast<FClusterUnionPhysicsProxy*>(Proxy);
			FPBDRigidsSolver* Solver = CUProxy->GetSolver<FPBDRigidsSolver>();
			if (!Solver || !Solver->GetEvolution())
			{
				return nullptr;
			}
			FClusterUnionManager& ClusterUnionManager = Solver->GetEvolution()->GetRigidClustering().GetClusterUnionManager();
			if (FClusterUnion* CU = ClusterUnionManager.FindClusterUnion(CUProxy->GetClusterUnionIndex()))
			{
				return CU->InternalCluster;
			}
			return nullptr;
		}
		default:
		{
			return nullptr;
		}
	}
}

FName FChaosSimModuleManagerAsyncCallback::GetFNameForStatId() const
{
	const static FLazyName StaticName("FChaosSimModuleManagerAsyncCallback");
	return StaticName;
}

/**
 * Callback from Physics thread
 */

void FChaosSimModuleManagerAsyncCallback::ProcessInputs_Internal(int32 PhysicsStep)
{
	const FChaosSimModuleManagerAsyncInput* AsyncInput = GetConsumerInput_Internal();
	if (AsyncInput == nullptr)
	{
		return;
	}

	for (const TUniquePtr<FModularVehicleAsyncInput>& VehicleInput : AsyncInput->VehicleInputs)
	{
		VehicleInput->ProcessInputs();
	}
}

/**
 * Callback from Physics thread
 */
void FChaosSimModuleManagerAsyncCallback::OnPreSimulate_Internal()
{
	using namespace Chaos;

	SCOPE_CYCLE_COUNTER(STAT_AsyncCallback_OnPreSimulate);

	float DeltaTime = GetDeltaTime_Internal();
	float SimTime = GetSimTime_Internal();

	const FChaosSimModuleManagerAsyncInput* Input = GetConsumerInput_Internal();
	if (Input == nullptr)
	{
		return;
	}

	const int32 NumVehicles = Input->VehicleInputs.Num();

	UWorld* World = Input->World.Get();	//only safe to access for scene queries
	if (World == nullptr || NumVehicles == 0)
	{
		//world is gone so don't bother, or nothing to simulate.
		return;
	}

	Chaos::FPhysicsSolver* PhysicsSolver = static_cast<Chaos::FPhysicsSolver*>(GetSolver());
	if (PhysicsSolver == nullptr)
	{
		return;
	}

	FChaosSimModuleManagerAsyncOutput& Output = GetProducerOutputData_Internal();
	Output.VehicleOutputs.AddDefaulted(NumVehicles);
	Output.Timestamp = Input->Timestamp;

	const TArray<TUniquePtr<FModularVehicleAsyncInput>>& InputVehiclesBatch = Input->VehicleInputs;

	if (bModularVehicle_OutputData_Reuse)
	{
		for (const TUniquePtr<FModularVehicleAsyncInput>& VehicleInput : InputVehiclesBatch)
		{
			UModularVehicleBaseComponent* Vehicle = VehicleInput.IsValid() ? VehicleInput->GetVehicle() : nullptr;
			if (Vehicle == nullptr || !Vehicle->VehicleSimulationPT.IsValid())
			{
				continue;
			}
			for (TUniquePtr<FModularVehicleAsyncOutput>& ReusableOutput : Output.ReusableVehicleOutputs)
			{
				if (ReusableOutput.IsValid() && ReusableOutput->Vehicle == Vehicle)
				{
					Vehicle->VehicleSimulationPT->SetReusableOutput(MoveTemp(ReusableOutput));
					break;
				}
			}
		}
	}
	Output.ReusableVehicleOutputs.Reset();
	TArray<TUniquePtr<FModularVehicleAsyncOutput>>& OutputVehiclesBatch = Output.VehicleOutputs;

	// beware running the vehicle simulation in parallel, code must remain threadsafe
	auto LambdaParallelUpdate = [World, DeltaTime, SimTime, &InputVehiclesBatch, &OutputVehiclesBatch](int32 Idx)
	{
		QUICK_SCOPE_CYCLE_COUNTER(Stat_LambdaParallelUpdate);
		const FModularVehicleAsyncInput& VehicleInput = *InputVehiclesBatch[Idx];

		if (VehicleInput.Proxy == nullptr)
		{
			return;
		}

		// Resolve physics-thread handle before simulation.
		// If proxy was destroyed (RecreatePhysicsState mid-step), handle is null and we skip safely.
		Chaos::FPBDRigidParticleHandle* RigidHandle = ResolveRigidParticleHandle(VehicleInput.Proxy);
		if (RigidHandle == nullptr)
		{
			return;
		}

		bool bWake = false;
		OutputVehiclesBatch[Idx] = VehicleInput.Simulate(World, DeltaTime, SimTime, bWake, RigidHandle);
		OutputVehiclesBatch[Idx]->Vehicle = VehicleInput.GetVehicle();
	};

	bool ForceSingleThread = !GSimModuleDebugParams.EnableMultithreading;
	PhysicsParallelFor(OutputVehiclesBatch.Num(), LambdaParallelUpdate, ForceSingleThread);

	// Delayed application of forces - This is separate from Simulate because forces cannot be executed multi-threaded
	for (const TUniquePtr<FModularVehicleAsyncInput>& VehicleInput : InputVehiclesBatch)
	{
		if (VehicleInput.IsValid() && VehicleInput->Proxy)
		{
			if (ResolveRigidParticleHandle(VehicleInput->Proxy) != nullptr)
			{
				VehicleInput->ApplyDeferredForces();
			}
		}
	}
}

/**
 * Contact modification currently unused
 */
void FChaosSimModuleManagerAsyncCallback::OnContactModification_Internal(Chaos::FCollisionContactModifier& Modifications)
{
	using namespace Chaos;

	SCOPE_CYCLE_COUNTER(STAT_AsyncCallback_OnContactModification);

	float DeltaTime = GetDeltaTime_Internal();
	float SimTime = GetSimTime_Internal();

	const FChaosSimModuleManagerAsyncInput* Input = GetConsumerInput_Internal();
	if (Input == nullptr)
	{
		return;
	}

	const int32 NumVehicles = Input->VehicleInputs.Num();

	UWorld* World = Input->World.Get();	//only safe to access for scene queries
	if (World == nullptr || NumVehicles == 0)
	{
		//world is gone so don't bother.
		return;
	}

	Chaos::FPhysicsSolver* PhysicsSolver = static_cast<Chaos::FPhysicsSolver*>(GetSolver());
	if (PhysicsSolver == nullptr)
	{
		return;
	}

	const TArray<TUniquePtr<FModularVehicleAsyncInput>>& InputVehiclesBatch = Input->VehicleInputs;

	// beware running the vehicle simulation in parallel, code must remain threadsafe
	auto LambdaParallelUpdate = [&Modifications, &InputVehiclesBatch](int32 Idx)
	{
		const FModularVehicleAsyncInput& VehicleInput = *InputVehiclesBatch[Idx];

		if (VehicleInput.Proxy == nullptr)
		{
			return;
		}

		if (ResolveRigidParticleHandle(VehicleInput.Proxy) == nullptr)
		{
			return;
		}

		VehicleInput.OnContactModification(Modifications);

	};

	bool ForceSingleThread = !GSimModuleDebugParams.EnableMultithreading;
	PhysicsParallelFor(InputVehiclesBatch.Num(), LambdaParallelUpdate, ForceSingleThread);
}


void FChaosSimModuleManagerAsyncCallback::OnPhysicsObjectUnregistered_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	// The body is freed right after this; drop cached suspension raycasts and wheel ground bodies that may point at it.
	FModularVehicleSimulation::NotifySceneBodyUnregistered();
	FModularVehicleSimulation::NotifySceneBodyFreed();
}

void FChaosSimModuleManagerAsyncCallback::OnPostSolve_Internal()
{
	using namespace Chaos;

	SCOPE_CYCLE_COUNTER(STAT_AsyncCallback_OnPostSolve);

	float DeltaTime = GetDeltaTime_Internal();
	float SimTime = GetSimTime_Internal();

	const FChaosSimModuleManagerAsyncInput* Input = GetConsumerInput_Internal();
	if (Input == nullptr)
	{
		return;
	}

	const int32 NumVehicles = Input->VehicleInputs.Num();

	UWorld* World = Input->World.Get();	//only safe to access for scene queries
	if (World == nullptr || NumVehicles == 0)
	{
		//world is gone so don't bother.
		return;
	}

	Chaos::FPhysicsSolver* PhysicsSolver = static_cast<Chaos::FPhysicsSolver*>(GetSolver());
	if (PhysicsSolver == nullptr)
	{
		return;
	}

	const TArray<TUniquePtr<FModularVehicleAsyncInput>>& InputVehiclesBatch = Input->VehicleInputs;

	// beware running the vehicle simulation in parallel, code must remain threadsafe
	auto LambdaParallelUpdate = [World, DeltaTime, SimTime, &InputVehiclesBatch](int32 Idx)
		{
			const FModularVehicleAsyncInput& VehicleInput = *InputVehiclesBatch[Idx];

			if (VehicleInput.Proxy == nullptr)
			{
				return;
			}

			Chaos::FPBDRigidParticleHandle* RigidHandle = ResolveRigidParticleHandle(VehicleInput.Proxy);
			if (RigidHandle == nullptr)
			{
				return;
			}

			bool bWake = false;
			VehicleInput.OnPostSolve(World, DeltaTime, SimTime, bWake, RigidHandle);
		};

	bool ForceSingleThread = !GSimModuleDebugParams.EnableMultithreading;
	PhysicsParallelFor(InputVehiclesBatch.Num(), LambdaParallelUpdate, ForceSingleThread);

}

TUniquePtr<FModularVehicleAsyncOutput> FModularVehicleAsyncInput::Simulate(UWorld* World, const float DeltaSeconds, const float TotalSeconds, bool& bWakeOut, Chaos::FPBDRigidParticleHandle* RigidHandle) const
{
	QUICK_SCOPE_CYCLE_COUNTER(Stat_FModularVehicleAsyncInput_Simulate);
	TUniquePtr<FModularVehicleAsyncOutput> Output;
	if (Vehicle && Vehicle->VehicleSimulationPT.IsValid())
	{
		Output = Vehicle->VehicleSimulationPT->TakeReusableOutput();
	}
	if (!Output.IsValid())
	{
		Output = MakeUnique<FModularVehicleAsyncOutput>();
	}

	//support nullptr because it allows us to go wide on filling the async inputs
	if (Proxy == nullptr || RigidHandle == nullptr)
	{
		return Output;
	}

	if (Vehicle)
	{
		if (FModularVehicleSimulation* Sim = Vehicle->VehicleSimulationPT.Get())
		{
			// FILL OUTPUT DATA HERE THAT WILL GET PASSED BACK TO THE GAME THREAD
			Sim->Simulate(World, DeltaSeconds, *this, *Output.Get(), Proxy, RigidHandle);

			// New modules change the replication structure of every cached state. Rebuild it here, on the physics
			// thread that owns the state history, so it cannot interleave with RecordData writing the current entry.
			// Rebuilding empties every cached state, so never do it mid-resim; the flag stays set until the resim ends.
			Chaos::FPhysicsSolver* HistorySolver = Proxy->GetSolver<Chaos::FPhysicsSolver>();
			const bool bIsResimming = HistorySolver && HistorySolver->GetEvolution() && HistorySolver->GetEvolution()->IsResimming();
			if (Sim->bReplicationStructureDirty && !bIsResimming)
			{
				Sim->bReplicationStructureDirty = false;
				if (Vehicle->NetworkPhysicsComponent)
				{
					TSharedPtr<Chaos::FBaseRewindHistory>& History = Vehicle->NetworkPhysicsComponent->GetStateHistory_Internal();
					if (Chaos::TDataRewindHistory<FNetworkModularVehicleStates>* StateHistory = static_cast<Chaos::TDataRewindHistory<FNetworkModularVehicleStates>*>(History.Get()))
					{
						for (FNetworkModularVehicleStates& State : StateHistory->GetDataHistory())
						{
							Sim->GenerateReplicationStructure(State);
						}
					}
				}
			}

			// Without a solver there is no resim to skip, so the output is filled.
			const Chaos::FPhysicsSolver* Solver = Proxy->GetSolver<Chaos::FPhysicsSolver>();
			if (Solver == nullptr || FModularVehicleSimulation::ShouldFillOutputState(*Solver))
			{
				Sim->FillOutputState(*Output.Get());
			}
		}
	}


	Output->bValid = true;

	return MoveTemp(Output);
}

void FModularVehicleAsyncInput::OnContactModification(Chaos::FCollisionContactModifier& Modifications) const
{
	if (Vehicle && Vehicle->VehicleSimulationPT)
	{
		Vehicle->VehicleSimulationPT->OnContactModification(Modifications, Proxy);
	}
}

void FModularVehicleAsyncInput::OnPostSolve(UWorld* World, const float DeltaSeconds, const float TotalSeconds, bool& bWakeOut, Chaos::FPBDRigidParticleHandle* RigidHandle) const
{
	if (Proxy == nullptr || RigidHandle == nullptr)
	{
		return;
	}

	if (Vehicle)
	{
		if (FModularVehicleSimulation* Sim = Vehicle->VehicleSimulationPT.Get())
		{
			Sim->PostSolve(World, DeltaSeconds, Proxy, RigidHandle);
		}
	}
}

void FModularVehicleAsyncInput::ApplyDeferredForces() const
{
	if (Vehicle && Proxy && Vehicle->VehicleSimulationPT)
	{
		Vehicle->VehicleSimulationPT->ApplyDeferredForces(Proxy);
	}

}

void FModularVehicleAsyncInput::ProcessInputs()
{
	if (!GetVehicle())
	{
		return;
	}

	if (!GetVehicle()->VehicleSimulationPT)
	{
		return;
	}

	FModularVehicleSimulation* VehicleSim = GetVehicle()->VehicleSimulationPT.Get();

	if (VehicleSim == nullptr || !GetVehicle()->bUsingNetworkPhysicsPrediction || GetVehicle()->GetWorld() == nullptr)
	{
		return;
	}
	bool bIsResimming = false;
	if (FPhysScene* PhysScene = GetVehicle()->GetWorld()->GetPhysicsScene())
	{
		if (Chaos::FPhysicsSolver* LocalSolver = PhysScene->GetSolver())
		{
			bIsResimming = LocalSolver->GetEvolution()->IsResimming();
		}
	}

	if (bIsLocallyControlled && !bIsResimming)
	{
		if (VehicleSim->PreInputRecordCallback.IsBound())
		{
			// Merge physics-thread-produced input before the assignment: whatever is in VehicleInputs
			// when the rewind callback records this step is what gets networked and what a resim
			// replays. The interface wraps the networked container directly so writes go through the
			// same quantizing SetValue path as game-thread-marshaled input.
			UE::TReadScopeLock InputConfigLock(VehicleSim->InputConfigurationLock);
			FInputInterface InputInterface(VehicleSim->InputNameMap, PhysicsInputs.NetworkInputs.VehicleInputs.Container, VehicleSim->InputQuantizationType);
			VehicleSim->PreInputRecordCallback.Broadcast(VehicleSim, InputInterface, Proxy);
		}

		VehicleSim->VehicleInputs = PhysicsInputs.NetworkInputs.VehicleInputs;
	}
	else
	{
		PhysicsInputs.NetworkInputs.VehicleInputs = VehicleSim->VehicleInputs;
	}
}

bool FNetworkModularVehicleInputs::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	static FNetworkModularVehicleInputs LocalDefaultDeltaSource;
	EModuleInputQuantizationType InputQuantizationType = EModuleInputQuantizationType::Default_16Bits;
	if (const UModularVehicleBaseComponent* ModularVehicleBaseComponent = Cast<UModularVehicleBaseComponent>(ImplementationComponent.Get()))
	{
		InputQuantizationType = ModularVehicleBaseComponent->InputQuantizationType;
	}
	const UE::NetworkPhysics::FSnapshotCodecContext& SnapshotCodec = UE::NetworkPhysics::GetSnapshotCodecContext();
	if (SnapshotCodec.bActive)
	{
		// The snapshot reader may not have the vehicle's component yet, so the stream carries the quantization type
		InputQuantizationType = static_cast<EModuleInputQuantizationType>(SnapshotCodec.QuantizationType);
	}

	// If we should use delta source but the source is null, use a default source so that we at least consume the replicated bits correctly and doesn't cause a crash.
	if (bIsUsingDeltaSerialization && !DeltaSourceData)
	{
		DeltaSourceData = &LocalDefaultDeltaSource;
	}

	if (const FNetworkModularVehicleInputs* RelayLayout = SnapshotCodec.bActive ? static_cast<const FNetworkModularVehicleInputs*>(SnapshotCodec.RelayLayout) : nullptr)
	{
		using namespace ChaosModularVehicleRelayCodec;
		TArray<FModuleInputValue>& LayoutValues = GetValues(*RelayLayout);
		TArray<FModuleInputValue>& Values = VehicleInputs.Container.AccessInputValues();
		const bool bFirstEntry = DeltaSourceData == &LocalDefaultDeltaSource;
		const FNetworkModularVehicleInputs* Previous = bFirstEntry ? nullptr : static_cast<const FNetworkModularVehicleInputs*>(DeltaSourceData);
		// The compact entry needs the template's count and types; a later entry deltas against the entry before it
		bool bCompact = Ar.IsSaving() && HasSameTypes(Values, LayoutValues) && (!Previous || HasSameTypes(GetValues(*Previous), LayoutValues));
		Ar.SerializeBits(&bCompact, 1);
		if (bCompact)
		{
			// The writer chose the compact form with an entry before it that has the template's count and types. A corrupt
			// stream can mark an entry compact after one that differs, and the indices below would pass its end.
			if (Ar.IsLoading() && Previous && !HasSameTypes(GetValues(*Previous), LayoutValues))
			{
				Ar.SetError();
				bOutSuccess = false;
				return bOutSuccess;
			}

			// The first entry's frame is an offset from the relay's base frame
			FNetworkModularVehicleInputs BaseFrameSource;
			if (bFirstEntry)
			{
				BaseFrameSource.ServerFrame = SnapshotCodec.RelayBaseFrame;
				DeltaSourceData = &BaseFrameSource;
			}
			FNetworkPhysicsData::SerializeFrames(Ar);
			if (bFirstEntry)
			{
				DeltaSourceData = &LocalDefaultDeltaSource;
			}

			if (Previous)
			{
				// The reader copies a repeat whole, so a repeat also needs the same flags
				bool bIsRepeat = Ar.IsSaving() && ChaosModularVehicleBatchDelta::HasSameValues(VehicleInputs, const_cast<FNetworkModularVehicleInputs*>(Previous)->VehicleInputs)
					&& ChaosModularVehicleBatchDelta::HasSameFlags(Values, GetValues(*Previous));
				Ar.SerializeBits(&bIsRepeat, 1);
				if (bIsRepeat)
				{
					if (Ar.IsLoading())
					{
						VehicleInputs.Reverse = Previous->VehicleInputs.Reverse;
						VehicleInputs.KeepAwake = Previous->VehicleInputs.KeepAwake;
						Values = GetValues(*Previous);
					}
					bOutSuccess = !Ar.IsError();
					return bOutSuccess;
				}
			}
			Ar.SerializeBits(&VehicleInputs.Reverse, 1);
			Ar.SerializeBits(&VehicleInputs.KeepAwake, 1);

			// The first entry lists its non-zero values; a later entry lists the values that differ from the entry before it
			TArray<int32> Indices;
			if (Ar.IsSaving())
			{
				for (int32 Index = 0; Index < Values.Num(); ++Index)
				{
					const bool bListed = Previous ? !Values[Index].IsSameForDeltaNetSerialize(GetValues(*Previous)[Index]) : Values[Index].IsQuantizedNonZero(InputQuantizationType);
					if (bListed)
					{
						Indices.Add(Index);
					}
				}
			}
			else
			{
				Values = Previous ? GetValues(*Previous) : LayoutValues;
				if (!Previous)
				{
					for (FModuleInputValue& Value : Values)
					{
						Value.SetZeroValue();
					}
				}
			}
			if (!Previous)
			{
				// The template's presence can differ at the two ends, so the first entry sends the presence of every value
				for (FModuleInputValue& Value : Values)
				{
					bool bHasValue = Ar.IsSaving() && Value.HasValue();
					Ar.SerializeBits(&bHasValue, 1);
					if (Ar.IsLoading())
					{
						Value.SetHasValue(bHasValue);
					}
				}
			}
			SerializeLayoutDifferences(Ar, Values, Previous ? GetValues(*Previous) : LayoutValues, /*bWithPresence*/ Previous != nullptr);
			SerializeIndexSet(Ar, Indices, LayoutValues.Num());
			if (Ar.IsError())
			{
				bOutSuccess = false;
				return bOutSuccess;
			}
			for (const int32 Index : Indices)
			{
				FModuleInputValue& Value = Values[Index];
				bool bIsNonZero = !Previous || (Ar.IsSaving() && Value.IsQuantizedNonZero(InputQuantizationType));
				if (Previous)
				{
					Ar.SerializeBits(&bIsNonZero, 1);
				}
				if (Ar.IsLoading())
				{
					Value.SetZeroValue();
				}
				if (bIsNonZero)
				{
					Value.SerializeNonZeroPayload(Ar, InputQuantizationType);
				}
				if (Ar.IsError())
				{
					break;
				}
			}
			bOutSuccess = !Ar.IsError();
			return bOutSuccess;
		}
		// A layout that differs from the template goes out in the full encoding below
	}

	FNetworkPhysicsData::SerializeFrames(Ar);

	FNetworkModularVehicleInputs* DeltaSource = static_cast<FNetworkModularVehicleInputs*>(DeltaSourceData);
	// The per channel delta needs a source with the same channels; a snapshot full write deltas against the empty default
	bool bSnapshotFullValues = false;
	if (SnapshotCodec.bActive)
	{
		bSnapshotFullValues = Ar.IsSaving() && (!DeltaSource || DeltaSource->VehicleInputs.Container.AccessInputValues().Num() != VehicleInputs.Container.AccessInputValues().Num());
		Ar.SerializeBits(&bSnapshotFullValues, 1);
	}
	const bool bUseDeltaSerialization = !bSnapshotFullValues && (ChaosModularVehicleCVars::bEnableInputReducedBandwidth || SnapshotCodec.bActive) && bIsUsingDeltaSerialization && DeltaSource;

	bool bBatchDelta = bUseDeltaSerialization && (ChaosModularVehicleCVars::bEnableInputBatchDelta || SnapshotCodec.bActive);
	if (bUseDeltaSerialization)
	{
		Ar.SerializeBits(&bBatchDelta, 1);
	}

	TArray<FModuleInputValue>& InputValues = VehicleInputs.Container.AccessInputValues();
	const bool bSameLayout = bBatchDelta && Ar.IsSaving() && ChaosModularVehicleBatchDelta::HasSameLayout(InputValues, DeltaSource->VehicleInputs.Container.AccessInputValues());
	if (bBatchDelta)
	{
		// The reader copies a repeat whole, so the snapshot also requires the same flags
		bool bIsRepeat = bSameLayout && ChaosModularVehicleBatchDelta::HasSameValues(VehicleInputs, DeltaSource->VehicleInputs)
			&& (!SnapshotCodec.bActive || ChaosModularVehicleBatchDelta::HasSameFlags(InputValues, DeltaSource->VehicleInputs.Container.AccessInputValues()));
		Ar.SerializeBits(&bIsRepeat, 1);
		if (bIsRepeat)
		{
			if (Ar.IsLoading())
			{
				VehicleInputs.Reverse = DeltaSource->VehicleInputs.Reverse;
				VehicleInputs.KeepAwake = DeltaSource->VehicleInputs.KeepAwake;
				InputValues = DeltaSource->VehicleInputs.Container.AccessInputValues();
			}
			bOutSuccess = true;
			return bOutSuccess;
		}
	}

	Ar.SerializeBits(&VehicleInputs.Reverse, 1);
	Ar.SerializeBits(&VehicleInputs.KeepAwake, 1);
	bOutSuccess = true;
	if (bUseDeltaSerialization)
	{
		using namespace UE::Net;
		bOutSuccess = true;
		
		const TArray<FModuleInputValue>& PreviousInputValues = DeltaSource->VehicleInputs.Container.AccessInputValues();
		
		bool bHasPreviousLayout = bSameLayout;
		if (bBatchDelta)
		{
			Ar.SerializeBits(&bHasPreviousLayout, 1);
		}

		FModuleInputNetTokenData InputStateData;
		if (bHasPreviousLayout)
		{
			InputStateData.Init(PreviousInputValues);
		}
		else
		{
			InputStateData.Init(InputValues);
			if (SnapshotCodec.bActive)
			{
				if (!ChaosModularVehicleSnapshotCodec::SerializeInputLayout(Ar, InputStateData))
				{
					bOutSuccess = false;
					return bOutSuccess;
				}
			}
			else
			{
				/** A receiver rejects a layout that IsValidInputLayout rejects, so the sender must not export one */
				if (Ar.IsSaving() && !ChaosModularVehicleSnapshotCodec::IsValidInputLayout(InputStateData))
				{
					UE_LOGF(LogModularVehicleSim, Error, "An input layout of %d inputs cannot be sent, the limit is %u", InputStateData.Types.Num(), ChaosModularVehicleSnapshotCodec::MaxSnapshotInputs);
					Ar.SetError();
					bOutSuccess = false;
					return bOutSuccess;
				}
				const bool bNetTokenSuccess = TStructNetTokenDataStoreHelper<FModuleInputNetTokenData>::NetSerializeAndExportToken(Ar,Map,InputStateData);
				if (!bNetTokenSuccess)
				{
					bOutSuccess = false;
					return bOutSuccess;
				}
				/** The sender fills the arrays of the token separately, so their lengths can differ and a type can be unknown */
				if (Ar.IsLoading() && !ChaosModularVehicleSnapshotCodec::IsValidInputLayout(InputStateData))
				{
					Ar.SetError();
					bOutSuccess = false;
					return bOutSuccess;
				}
			}
		}
		
		uint32 Number = InputStateData.Types.Num();
		if (Ar.IsLoading())
		{
			InputValues.SetNum(Number);
		}

		for (uint32 I = 0; I < Number; I++)
		{
			InputValues[I].ConvertToType(static_cast<EModuleInputValueType>(InputStateData.Types[I]));
			InputValues[I].SetApplyInputDecay(InputStateData.DecayValues[I]);
			if (SnapshotCodec.bActive && Ar.IsSaving() && PreviousInputValues.Num() == InputValues.Num()
				&& !ChaosModularVehicleBatchDelta::HasSameFlags(InputValues[I], PreviousInputValues[I]))
			{
				// DeltaNetSerialize compares only the value, and its reader copies the previous flags for an unchanged value.
				// The changed path carries the flags, and DeltaNetSerialize reads it.
				bool bIsSameAsPrevious = false;
				Ar.SerializeBits(&bIsSameAsPrevious, 1);
				InputValues[I].NetSerialize(Ar, Map, bOutSuccess, InputQuantizationType);
			}
			else if (PreviousInputValues.Num() == InputValues.Num())
			{
				InputValues[I].DeltaNetSerialize(Ar, Map, bOutSuccess, PreviousInputValues[I], InputQuantizationType);
			}
			else
			{
				bOutSuccess = false;
				//Fail case.
				InputValues[I].DeltaNetSerialize(Ar, Map, bOutSuccess, InputValues[I], InputQuantizationType);
			}
			if (SnapshotCodec.bActive && Ar.IsLoading())
			{
				// The unchanged branch of DeltaNetSerialize copies the previous decay flag, and the layout carries the current one
				InputValues[I].SetApplyInputDecay(InputStateData.DecayValues[I]);
			}

		}
	}
	else
	{
		VehicleInputs.Container.Serialize(Ar, Map, bOutSuccess, InputQuantizationType);
	}

	return bOutSuccess;
}

void FNetworkModularVehicleInputs::ApplyData(UActorComponent* NetworkComponent) const
{
	if (GSimModuleDebugParams.EnableNetworkStateData)
	{
		if (UModularVehicleBaseComponent* ModularBaseComponent = Cast<UModularVehicleBaseComponent>(NetworkComponent))
		{
			if (FModularVehicleSimulation* VehicleSimulation = ModularBaseComponent->VehicleSimulationPT.Get())
			{
				VehicleSimulation->VehicleInputs = VehicleInputs;
			}
		}
	}
}

void FNetworkModularVehicleInputs::BuildData(const UActorComponent* NetworkComponent)
{
	if (GSimModuleDebugParams.EnableNetworkStateData)
	{
		if (const UModularVehicleBaseComponent* ModularBaseComponent = Cast<const UModularVehicleBaseComponent>(NetworkComponent))
		{
			if (const FModularVehicleSimulation* VehicleSimulation = ModularBaseComponent->VehicleSimulationPT.Get())
			{
				VehicleInputs = VehicleSimulation->VehicleInputs;
			}
		}
	}
}

void FNetworkModularVehicleInputs::InterpolateData(const FNetworkPhysicsData& MinData, const FNetworkPhysicsData& MaxData)
{
	const FNetworkModularVehicleInputs& MinInput = static_cast<const FNetworkModularVehicleInputs&>(MinData);
	const FNetworkModularVehicleInputs& MaxInput = static_cast<const FNetworkModularVehicleInputs&>(MaxData);

	const int32 FrameSpan = MaxInput.LocalFrame - MinInput.LocalFrame;
	const float LerpFactor = FrameSpan > 0 ? static_cast<float>(LocalFrame - MinInput.LocalFrame) / static_cast<float>(FrameSpan) : 1.0f;

	VehicleInputs.Reverse = MinInput.VehicleInputs.Reverse;
	VehicleInputs.KeepAwake = MinInput.VehicleInputs.KeepAwake;
	VehicleInputs.Container.Lerp(MinInput.VehicleInputs.Container, MaxInput.VehicleInputs.Container, LerpFactor);
}

void FNetworkModularVehicleInputs::MergeData(const FNetworkPhysicsData& FromData)
{
	const FNetworkModularVehicleInputs& FromInput = static_cast<const FNetworkModularVehicleInputs&>(FromData);
	VehicleInputs.Container.Merge(FromInput.VehicleInputs.Container);
}

void FNetworkModularVehicleInputs::DecayData(float DecayAmount)
{
	VehicleInputs.Container.Decay(DecayAmount);
}

uint64 FNetworkModularVehicleStateNetTokenData::GetUniqueKey() const
{
	uint64 HashOfHashes = GetTypeHash(Hashes);
	uint64 HashOfIndexes = GetTypeHash(Indexes);
	uint64 HashOfShouldSerialize = GetTypeHash(ModuleShouldSerialize);
	return (HashOfHashes<<32) ^ HashOfIndexes ^ HashOfShouldSerialize;
}

void FNetworkModularVehicleStateNetTokenData::Init(const Chaos::FModuleNetDataArray& ModuleData)
{
	Hashes.Reset(ModuleData.Num());
	Indexes.Reset(ModuleData.Num());
	ModuleShouldSerialize.Reset(ModuleData.Num());
	for (int32 Idx = 0; Idx < ModuleData.Num(); Idx++)
	{
		uint32 Hash = Chaos::FModuleFactoryRegister::GetModuleHash(ModuleData[Idx]->GetSimType());
		Hashes.Add(Hash);
		Indexes.Add(ModuleData[Idx]->SimArrayIndex);
		ModuleShouldSerialize.Add(!ModuleData[Idx]->IsDefaultState());
	}
}

FNetworkModularVehicleStates& FNetworkModularVehicleStates::operator=(const FNetworkModularVehicleStates& Other)
{
	if (this == &Other)
	{
		return *this;
	}

	FNetworkPhysicsData::operator=(Other);

	if (ModuleData.Num() != Other.ModuleData.Num())
	{
		ModuleData = Other.ModuleData;
		return *this;
	}

	for (int32 Index = 0; Index < ModuleData.Num(); ++Index)
	{
		TSharedPtr<Chaos::FModuleNetData>& Data = ModuleData[Index];
		const TSharedPtr<Chaos::FModuleNetData>& OtherData = Other.ModuleData[Index];
		if (OtherData && Data != OtherData && Data && Data->GetSimType() == OtherData->GetSimType()
			&& Data->SimArrayIndex == OtherData->SimArrayIndex && Chaos::FModuleNetData::CanReuse(Data))
		{
			Data->CopyFrom(*OtherData);
		}
		else
		{
			Data = OtherData;
		}
	}

	return *this;
}

bool FNetworkModularVehicleStates::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	if ((ChaosModularVehicleCVars::bEnableStateReducedBandwidth || UE::NetworkPhysics::GetSnapshotCodecContext().bActive) && bIsUsingDeltaSerialization)
	{
		return DeltaNetSerialize(Ar, Map, bOutSuccess);
	}
	
	using namespace UE::Net;

	FNetworkPhysicsData::SerializeFrames(Ar);

	uint32 NumNetModules = ModuleData.Num();
	Ar.SerializeIntPacked(NumNetModules);

	// Array of bits to mark which modules to serialize or not
	FNetBitArray ModulesBitArray(NumNetModules);

	if (Ar.IsLoading() && NumNetModules != ModuleData.Num())
	{
		ModuleData.Reserve(NumNetModules);
	}

	if (Ar.IsLoading())
	{
		Ar.SerializeBits(ModulesBitArray.GetData(), NumNetModules);

		if (NumNetModules != ModuleData.Num())
		{
			ModuleData.SetNum(NumNetModules);
		}

		for (uint32 I = 0; I < NumNetModules; I++)
		{
			uint32 ModuleTypeHash = 0;
			uint32 SimArrayIndexUnsigned = 0;

			Ar << ModuleTypeHash;
			Ar.SerializeIntPacked(SimArrayIndexUnsigned);

			const int32 SimArrayIndex = static_cast<int32>(SimArrayIndexUnsigned) - 1; // Convert back to signed and adjust

			if (TSharedPtr<Chaos::FModuleNetData> Data = Chaos::FModuleFactoryRegister::Get().GenerateNetData(ModuleTypeHash, SimArrayIndex))
			{
				check(ModuleTypeHash == Chaos::FModuleFactoryRegister::GetModuleHash(Data->GetSimType()));
				ModuleData[I] = Data;

				const bool bHasSerializedData = ModulesBitArray.IsBitSet(I);
				if (bHasSerializedData)
				{
					ModuleData[I]->Serialize(Ar);
				}
				else
				{
					ModuleData[I]->ApplyDefaultState();
				}
			}
		}
	}
	else
	{
		// Only mark modules for serialization if they are not in their default state
		for (uint32 I = 0; I < NumNetModules; I++)
		{
			if (ModuleData[I]->IsDefaultState() == false)
			{
				ModulesBitArray.SetBit(I);
			}
		}
		Ar.SerializeBits(ModulesBitArray.GetData(), NumNetModules);

		for (uint32 I = 0; I < NumNetModules; I++)
		{
			uint32 ModuleTypeHash = Chaos::FModuleFactoryRegister::GetModuleHash(ModuleData[I]->GetSimType());

			check(ModuleData[I]->SimArrayIndex + 1 >= 0);
			uint32 SimArrayIndexUnsigned = static_cast<uint32>(ModuleData[I]->SimArrayIndex + 1); // Convert to unsigned and align default -1 to 0. Done to be able to use SerializeIntPacked() for network optimization. 

			Ar << ModuleTypeHash;
			Ar.SerializeIntPacked(SimArrayIndexUnsigned);

			const bool bShouldSerializeData = ModulesBitArray.IsBitSet(I);
			if (bShouldSerializeData)
			{
				ModuleData[I]->Serialize(Ar);
			}
		}
	}

	bOutSuccess = true;
	return true;
}

bool FNetworkModularVehicleStates::DeltaNetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	static FNetworkModularVehicleStates LocalDefaultDeltaSource;
	const bool bPrintDebugInfo = ChaosModularVehicleCVars::bEnableStateNetSerializeDebugPrinting;
	FBitReader* BitReader = (FBitReader*)&Ar;
	FBitWriter* BitWriter = (FBitWriter*)&Ar;
	using namespace UE::Net;

	// If we should use delta source but the source is null, use a default source so that we at least consume the replicated bits correctly and doesn't cause a crash.
	if (!DeltaSourceData)
	{
		DeltaSourceData = &LocalDefaultDeltaSource;
	}

	FNetworkPhysicsData::SerializeFrames(Ar);

	FNetworkModularVehicleStates* DeltaSource = static_cast<FNetworkModularVehicleStates*>(DeltaSourceData);
	UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "====DeltaNetSerialize Saving: %d. ServerFrame: %d. DeltaSource_ServerFrame: %d Starting Bit: %lld", Ar.IsSaving(), ServerFrame, DeltaSource->ServerFrame, Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits());
	
	const bool bSnapshotCodec = UE::NetworkPhysics::GetSnapshotCodecContext().bActive;
	FNetworkModularVehicleStateNetTokenData VehicleStateData;
	VehicleStateData.Init(ModuleData);
	if (bSnapshotCodec)
	{
		if (!ChaosModularVehicleSnapshotCodec::SerializeStateLayout(Ar, VehicleStateData, DeltaSource->ModuleData))
		{
			bOutSuccess = false;
			return bOutSuccess;
		}
	}
	else
	{
		const bool bNetTokenSuccess = TStructNetTokenDataStoreHelper<FNetworkModularVehicleStateNetTokenData>::NetSerializeAndExportToken(Ar,Map,VehicleStateData);
		if (!bNetTokenSuccess)
		{
			bOutSuccess = false;
			return bOutSuccess;
		}
	}

	auto GetDeltaDataHelper = [&](int32 InIdx, uint32 InModuleTypeHash, int32 InSimArrayIndex)
	{
		TSharedPtr<Chaos::FModuleNetData> DeltaData = nullptr;
		if (DeltaSource->ModuleData.IsValidIndex(InIdx))
		{
			const uint32 DeltaModuleHash = Chaos::FModuleFactoryRegister::GetModuleHash(DeltaSource->ModuleData[InIdx]->GetSimType());
			if (DeltaModuleHash == InModuleTypeHash)
			{
				DeltaData = DeltaSource->ModuleData[InIdx];
			}
		}
		if (DeltaData == nullptr)
		{
			UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize Generating Default Data for DeltaData Module %u", InModuleTypeHash);
			DeltaData = Chaos::FModuleFactoryRegister::Get().GenerateNetData(InModuleTypeHash, InSimArrayIndex);
			if (DeltaData == nullptr)
			{
				UE_LOGF(LogModularVehicleSim, Error, "Unable to generate net data for delta source when delta is invalid");
				bOutSuccess = false;
			}
			else
			{
				DeltaData->ApplyDefaultState();
			}
		}
		return DeltaData;
	};
	
	const uint32 NumNetModules = VehicleStateData.Hashes.Num();
	bOutSuccess = true;
	TMap<FName, uint32> SerializationStash;
	SerializationStash.Add(StashServerFrameKey, ServerFrame);
	if (Ar.IsLoading())
	{
		if (NumNetModules != ModuleData.Num())
		{
			ModuleData.SetNum(NumNetModules);
		}
		if(bPrintDebugInfo)
		{
			FString BitString = "";
			for (uint32 NetModuleIdx = 0; NetModuleIdx < NumNetModules; ++NetModuleIdx)
			{
				BitString += VehicleStateData.ModuleShouldSerialize[NetModuleIdx] ? "1" : "0";
			}
			UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize LOADING. Using ModuleShouldSerialize: %ls",*BitString);
		}
		for (uint32 I = 0; I < NumNetModules; I++)
		{
			const int32 SimArrayIndex = VehicleStateData.Indexes[I];
			const uint32 ModuleTypeHash = VehicleStateData.Hashes[I];
			
			if (TSharedPtr<Chaos::FModuleNetData> Data = Chaos::FModuleFactoryRegister::Get().GenerateNetData(ModuleTypeHash, SimArrayIndex))
			{
				int32 StartBit = Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits();
				UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize LOADING. ModuleData: %d STA. Bit: %lld",I,Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits());
				ModuleData[I] = Data;
				check(ModuleTypeHash == Chaos::FModuleFactoryRegister::GetModuleHash(Data->GetSimType()));
				if (VehicleStateData.ModuleShouldSerialize[I])
				{
					TSharedPtr<Chaos::FModuleNetData> DeltaData = GetDeltaDataHelper(I, ModuleTypeHash, SimArrayIndex);
					bool bIsUnchanged = false;
					if (bSnapshotCodec && ModuleData[I]->SupportsReuse())
					{
						Ar.SerializeBits(&bIsUnchanged, 1);
					}
					if (bIsUnchanged)
					{
						if (!DeltaData)
						{
							Ar.SetError();
							bOutSuccess = false;
							return bOutSuccess;
						}
						// Copy instead of sharing the delta source's object, so that no later write to this entry reaches the delta source
						ModuleData[I]->CopyFrom(*DeltaData);
					}
					else
					{
						ModuleData[I]->DeltaSerializeWithStash(Ar, DeltaData.Get(),SerializationStash);
					}
				}
				else
				{
					ModuleData[I]->ApplyDefaultState();
				}
				int32 EndBit = Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits();
				UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize LOADING. ModuleData: %d END. Bit: %lld Total: %d Error: %d",I,Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits(), EndBit-StartBit,Ar.IsError());
			}
		}
	}
	else
	{
		if(bPrintDebugInfo)
		{
			FString BitString = "";
			for (uint32 I = 0; I < NumNetModules; I++)
			{
				BitString += VehicleStateData.ModuleShouldSerialize[I] ? "1" : "0";
			}
			UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize SAVING. Using ModuleShouldSerialize: %ls",*BitString);
		}
		for (uint32 I = 0; I < NumNetModules; I++)
		{
			int32 StartBit = Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits();
			UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize SAVING. ModuleData: %d STA. Bit: %lld - %ls",I, Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits(), *ModuleData[I]->GetSimType().ToString());
			if (VehicleStateData.ModuleShouldSerialize[I])
			{
				const int32 SimArrayIndex = VehicleStateData.Indexes[I];
				const uint32 ModuleTypeHash = VehicleStateData.Hashes[I];
				TSharedPtr<Chaos::FModuleNetData> DeltaData = GetDeltaDataHelper(I, ModuleTypeHash, SimArrayIndex);
				// The reader copies an unchanged module with CopyFrom, which only types that support reuse implement
				const bool bCanBeUnchanged = bSnapshotCodec && ModuleData[I]->SupportsReuse();
				bool bIsUnchanged = bCanBeUnchanged && DeltaData && ChaosModularVehicleSnapshotCodec::IsModuleDataEqual(*ModuleData[I], *DeltaData);
				if (bCanBeUnchanged)
				{
					Ar.SerializeBits(&bIsUnchanged, 1);
				}
				if (!bIsUnchanged)
				{
					ModuleData[I]->DeltaSerializeWithStash(Ar, DeltaData.Get(), SerializationStash);
				}
			}
			int32 EndBit = Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits();
			UE_CLOGF(bPrintDebugInfo,LogModularVehicleSim, Warning, "==DeltaNetSerialize SAVING. ModuleData: %d END. Bit: %lld Size: %d - %ls",I, Ar.IsSaving()?BitWriter->GetNumBits():BitReader->GetPosBits(), EndBit-StartBit, *ModuleData[I]->GetSimType().ToString());
		}
	}
	
	return bOutSuccess;
}

void FNetworkModularVehicleStates::ApplyData(UActorComponent* NetworkComponent) const
{
	if (UModularVehicleBaseComponent* ModularBaseComponent = Cast<UModularVehicleBaseComponent>(NetworkComponent))
	{
		if (FModularVehicleSimulation* VehicleSimulation = ModularBaseComponent->VehicleSimulationPT.Get())
		{
			VehicleSimulation->AccessSimComponentTree()->SetSimState(ModuleData);
		}
	}
}

void FNetworkModularVehicleStates::BuildData(const UActorComponent* NetworkComponent)
{
	if (NetworkComponent)
	{
		if (const FModularVehicleSimulation* VehicleSimulation = Cast<const UModularVehicleBaseComponent>(NetworkComponent)->VehicleSimulationPT.Get())
		{
			VehicleSimulation->GetSimComponentTree()->SetNetState(ModuleData);
		}
	}
}

void FNetworkModularVehicleStates::InterpolateData(const FNetworkPhysicsData& MinData, const FNetworkPhysicsData& MaxData)
{
	const FNetworkModularVehicleStates& MinState = static_cast<const FNetworkModularVehicleStates&>(MinData);
	const FNetworkModularVehicleStates& MaxState = static_cast<const FNetworkModularVehicleStates&>(MaxData);

	const float LerpFactor = (LocalFrame - MinState.LocalFrame) / (MaxState.LocalFrame - MinState.LocalFrame);

	if (ModuleData.Num() != MinState.ModuleData.Num() || ModuleData.Num() != MaxState.ModuleData.Num())
	{
		UE_LOGF(LogModularVehicleSim, Error, "Mismatch in module data num when interpolating between min and max states!");
		return;
	}
	for (int I = 0; I < ModuleData.Num(); I++)
	{
		// if these don't match then something has gone terribly wrong
		check(ModuleData[I]->GetSimType() == MinState.ModuleData[I]->GetSimType());
		check(ModuleData[I]->GetSimType() == MaxState.ModuleData[I]->GetSimType());

		// For a type that supports reuse, a shared entry can be the object of another history frame. Lerp must not write the
		// interpolated values into it. Other types have no CopyFrom, so they keep the older behaviour.
		if (ModuleData[I]->SupportsReuse() && !Chaos::FModuleNetData::CanReuse(ModuleData[I]))
		{
			const uint32 ModuleTypeHash = Chaos::FModuleFactoryRegister::GetModuleHash(ModuleData[I]->GetSimType());
			TSharedPtr<Chaos::FModuleNetData> Copy = Chaos::FModuleFactoryRegister::Get().GenerateNetData(ModuleTypeHash, ModuleData[I]->SimArrayIndex);
			if (!Copy)
			{
				UE_LOGF(LogModularVehicleSim, Error, "InterpolateData failed for module net data %ls: the type supports reuse but has no registered factory, so it cannot be copied. Frame %d uses the older frame's value for this module instead of an interpolated value. Register the type with TSimFactoryAutoRegister.", *ModuleData[I]->GetSimType().ToString(), LocalFrame);
				continue;
			}
			Copy->CopyFrom(*ModuleData[I]);
			ModuleData[I] = Copy;
		}

		ModuleData[I]->Lerp(LerpFactor, *MinState.ModuleData[I].Get(), *MaxState.ModuleData[I].Get());
	}
}

bool FNetworkModularVehicleStates::CompareData(const FNetworkPhysicsData& PredictedData)
{
	const FNetworkModularVehicleStates& PredictedState = static_cast<const FNetworkModularVehicleStates&>(PredictedData);

	// Report synced when the module sets do not line up: a resimulation cannot reconcile that.
	if (ModuleData.Num() != PredictedState.ModuleData.Num())
	{
		UE_LOGF(LogModularVehicleSim, Verbose, "Module count differs on frame %d, skipping state comparison. Received: %d | Predicted: %d", LocalFrame, ModuleData.Num(), PredictedState.ModuleData.Num());
		return true;
	}

	for (int32 Index = 0; Index < ModuleData.Num(); Index++)
	{
		const TSharedPtr<Chaos::FModuleNetData>& Data = ModuleData[Index];
		const TSharedPtr<Chaos::FModuleNetData>& PredictedModuleData = PredictedState.ModuleData[Index];

		if (!Data.IsValid() || !PredictedModuleData.IsValid() || Data->GetSimType() != PredictedModuleData->GetSimType())
		{
			continue;
		}

		if (!Data->CompareData(*PredictedModuleData.Get()))
		{
			return false;
		}
	}

	return true;
}

