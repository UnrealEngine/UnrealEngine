// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataInterface/NiagaraDataInterfaceArraySpawnBurst.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraEmitterInstanceImpl.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraFunctionLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDataInterfaceArraySpawnBurst)

#define LOCTEXT_NAMESPACE "NiagaraDataInterfaceArraySpawnBurst"

template<>
struct FNDIInputParam<FNiagaraArraySpawnBurstEntry>
{
	FNDIInputParam<int32>	SpawnCount;
	FNDIInputParam<float>	SpawnTime;
	FNDIInputParam<bool>	SpawnProbabilityEnabled;
	FNDIInputParam<float>	SpawnProbability;
	FNDIInputParam<int32>	SpawnGroup;
	bool					bAllConstant = true;

	FNDIInputParam() = default;
	FNDIInputParam(FVectorVMExternalFunctionContext& Context)
		: SpawnCount(Context)
		, SpawnTime(Context)
		, SpawnProbabilityEnabled(Context)
		, SpawnProbability(Context)
		, SpawnGroup(Context)
	{
		bAllConstant &= SpawnCount.IsConstant();
		bAllConstant &= SpawnTime.IsConstant();
		bAllConstant &= SpawnProbabilityEnabled.IsConstant();
		bAllConstant &= SpawnProbability.IsConstant();
		bAllConstant &= SpawnGroup.IsConstant();
	}

	void Init(FVectorVMExternalFunctionContext& Context) { new(this) FNDIInputParam<FNiagaraArraySpawnBurstEntry>(Context); }
	void Reset() { new(this) FNDIInputParam<FNiagaraArraySpawnBurstEntry>(); }
	bool IsConstant() const { return bAllConstant; }

	FNiagaraArraySpawnBurstEntry GetAndAdvance()
	{
		FNiagaraArraySpawnBurstEntry Value;
		Value.SpawnCount				= SpawnCount.GetAndAdvance();
		Value.SpawnTime					= SpawnTime.GetAndAdvance();
		Value.bSpawnProbabilityEnabled	= SpawnProbabilityEnabled.GetAndAdvance();
		Value.SpawnProbability			= SpawnProbability.GetAndAdvance();
		Value.SpawnGroup				= SpawnGroup.GetAndAdvance();
		return Value;
	}

	FNiagaraArraySpawnBurstEntry Get()
	{
		FNiagaraArraySpawnBurstEntry Value;
		Value.SpawnCount				= SpawnCount.Get();
		Value.SpawnTime					= SpawnTime.Get();
		Value.bSpawnProbabilityEnabled	= SpawnProbabilityEnabled.Get();
		Value.SpawnProbability			= SpawnProbability.Get();
		Value.SpawnGroup				= SpawnGroup.Get();
		return Value;
	}

	void Advance(int32 Count = 1)
	{
		SpawnCount.Advance(Count);
		SpawnTime.Advance(Count);
		SpawnProbabilityEnabled.Advance(Count);
		SpawnProbability.Advance(Count);
		SpawnGroup.Advance(Count);
	}
};

template<>
struct FNDIOutputParam<FNiagaraArraySpawnBurstEntry>
{
	FNDIOutputParam<int32>	SpawnCount;
	FNDIOutputParam<float>	SpawnTime;
	FNDIOutputParam<bool>	SpawnProbabilityEnabled;
	FNDIOutputParam<float>	SpawnProbability;
	FNDIOutputParam<int32>	SpawnGroup;
	bool					bAnyValid = false;

	FNDIOutputParam(FVectorVMExternalFunctionContext& Context)
		: SpawnCount(Context)
		, SpawnTime(Context)
		, SpawnProbabilityEnabled(Context)
		, SpawnProbability(Context)
		, SpawnGroup(Context)
	{
		bAnyValid |= SpawnCount.IsValid();
		bAnyValid |= SpawnTime.IsValid();
		bAnyValid |= SpawnProbabilityEnabled.IsValid();
		bAnyValid |= SpawnProbability.IsValid();
		bAnyValid |= SpawnGroup.IsValid();
	}

	bool IsValid() const { return bAnyValid; }

	void SetAndAdvance(const FNiagaraArraySpawnBurstEntry& Val)
	{
		SpawnCount.SetAndAdvance(Val.SpawnCount);
		SpawnTime.SetAndAdvance(Val.SpawnTime);
		SpawnProbabilityEnabled.SetAndAdvance(Val.bSpawnProbabilityEnabled);
		SpawnProbability.SetAndAdvance(Val.SpawnProbability);
		SpawnGroup.SetAndAdvance(Val.SpawnGroup);
	}
};

template<>
struct FNDIArrayImplHelper<FNiagaraArraySpawnBurstEntry> : public FNDIArrayImplHelperBase<FNiagaraArraySpawnBurstEntry>
{
	typedef FNiagaraArraySpawnBurstEntry TVMArrayType;

	static constexpr bool bSupportsGPU = false;

	static const FNiagaraTypeDefinition GetTypeDefinition() { return FNiagaraTypeDefinition(FNiagaraArraySpawnBurstEntry::StaticStruct()); }
	static const FNiagaraArraySpawnBurstEntry GetDefaultValue() { return FNiagaraArraySpawnBurstEntry(); }

	static void AppendValueToString(const FNiagaraArraySpawnBurstEntry Value, FString& OutString)
	{
		//OutString.Appendf(TEXT("%d, %d"), Value.Index, Value.AcquireTag);
	}

	static bool IsNearlyEqual(const FNiagaraArraySpawnBurstEntry& Lhs, const FNiagaraArraySpawnBurstEntry& Rhs, float Tolerance)
	{
		return
			Lhs.SpawnCount == Rhs.SpawnCount &&
			Lhs.SpawnCountMax == Rhs.SpawnCountMax &&
			FMath::IsNearlyEqual(Lhs.SpawnTime, Rhs.SpawnTime) &&
			Lhs.bSpawnProbabilityEnabled == Rhs.bSpawnProbabilityEnabled &&
			FMath::IsNearlyEqual(Lhs.SpawnProbability, Rhs.SpawnProbability) &&
			Lhs.SpawnGroup == Rhs.SpawnGroup &&
			Lhs.bSpawnCountMaxEnabled == Rhs.bSpawnCountMaxEnabled;
	}
};

NDIARRAY_GENERATE_IMPL(UNiagaraDataInterfaceArraySpawnBurst, FNiagaraArraySpawnBurstEntry, SpawnData)

namespace NiagaraDataInterfaceArraySpawnBurstPrivate
{
	static FName NAME_ProcessSpawnsInfos("ProcessSpawnsInfos");

}

void UNiagaraDataInterfaceArraySpawnBurst::SetNiagaraArraySpawnBurst(UNiagaraComponent* NiagaraComponent, FName OverrideName, const TArray<FNiagaraArraySpawnBurstEntry>& ArrayData)
{
	if (UNiagaraDataInterfaceArraySpawnBurst* ArrayDI = UNiagaraFunctionLibrary::GetDataInterface<UNiagaraDataInterfaceArraySpawnBurst>(NiagaraComponent, OverrideName))
	{
		auto* ArrayProxy = static_cast<typename UNiagaraDataInterfaceArraySpawnBurst::FProxyType*>(ArrayDI->GetProxy());
		ArrayProxy->SetArrayData(MakeArrayView(ArrayData));
#if WITH_EDITOR
		ArrayDI->CreateAndSetVariant(
			NiagaraComponent,
			OverrideName,
			[ArrayData](UNiagaraDataInterfaceArray* VariantDI)
			{
				CastChecked<UNiagaraDataInterfaceArraySpawnBurst>(VariantDI)->SetVariantArrayData(MakeConstArrayView(ArrayData));
			}
		);
#endif
	}
}

#if WITH_EDITORONLY_DATA
void UNiagaraDataInterfaceArraySpawnBurst::GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const
{
	using namespace NiagaraDataInterfaceArraySpawnBurstPrivate;

	Super::GetFunctionsInternal(OutFunctions);

	FNiagaraFunctionSignature DefaultImmutableSig;
	DefaultImmutableSig.bMemberFunction = true;
	DefaultImmutableSig.bRequiresContext = false;
	DefaultImmutableSig.bSupportsCPU = true;
	DefaultImmutableSig.bSupportsGPU = false;
	DefaultImmutableSig.Inputs.Emplace(FNiagaraTypeDefinition(UNiagaraDataInterfaceArraySpawnBurst::StaticClass()), TEXT("Array interface"));
	DefaultImmutableSig.FunctionVersion = FNiagaraDataInterfaceArrayImplInternal::FFunctionVersion::LatestVersion;

	FNiagaraFunctionSignature DefaultMutableSig = DefaultImmutableSig;
	DefaultMutableSig.bRequiresExecPin = true;
	
	{
		FNiagaraFunctionSignature& Sig = OutFunctions.Add_GetRef(DefaultMutableSig);
		Sig.Name				= NAME_ProcessSpawnsInfos;
		Sig.ModuleUsageBitmask	= ENiagaraScriptUsageMask::System | ENiagaraScriptUsageMask::Emitter;
		Sig.Description			= LOCTEXT("ProcessSpawnsInfos", "Give some information");
		Sig.Inputs.Emplace_GetRef(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Execute")).SetValue(true);
		Sig.Inputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("CurrentTime"));
		Sig.Inputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("DeltaTime"));
		Sig.Inputs.Emplace_GetRef(FNiagaraTypeDefinition::GetFloatDef(), TEXT("SpawnCountScale")).SetValue(1.0f);
		Sig.Inputs.Emplace(FNiagaraTypeDefinition(FNiagaraEmitterID::StaticStruct()), TEXT("EmitterID"));
		Sig.Inputs.Emplace(FNiagaraTypeDefinition(FNiagaraRandInfo::StaticStruct()), TEXT("RandomInfo"));
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("DidSpawn"));
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("HasRemainingSpawnInfos"));
	}
}
#endif //WITH_EDITORONLY_DATA

void UNiagaraDataInterfaceArraySpawnBurst::GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* InstanceData, FVMExternalFunction& OutFunc)
{
	using namespace NiagaraDataInterfaceArraySpawnBurstPrivate;

	if (BindingInfo.Name == NAME_ProcessSpawnsInfos)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceArraySpawnBurst::VMProcessSpawnsInfos);
	}
	else
	{
		Super::GetVMExternalFunction(BindingInfo, InstanceData, OutFunc);
	}
}

void UNiagaraDataInterfaceArraySpawnBurst::VMProcessSpawnsInfos(FVectorVMExternalFunctionContext& Context)
{
	VectorVM::FUserPtrHandler<FNDIArrayInstanceData_GameThread<FNiagaraArraySpawnBurstEntry>> InstanceData(Context);
	FNDIInputParam<bool>				InExecute(Context);
	FNDIInputParam<float>				InCurrentTime(Context);
	FNDIInputParam<float>				InDeltaTime(Context);
	FNDIInputParam<float>				InSpawnCountScale(Context);
	FNDIInputParam<FNiagaraEmitterID>	InEmitterID(Context);
	FNDIRandomHelper					RandHelper(Context);
	FNDIOutputParam<bool>				OutDidSpawn(Context);
	FNDIOutputParam<bool>				HasRemainingSpawnInfos(Context);

	FNiagaraSystemInstance* SystemInstance = InstanceData->OwnerInstance;
	FNiagaraEmitterInstanceImpl* EmitterInstanceImpl = nullptr;
	FNiagaraEmitterID LastEmitterID;
	check(SystemInstance != nullptr);

	FProxyType::FReadArrayRef ArrayRef(this, InstanceData);

	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		const bool bExecute = InExecute.GetAndAdvance();
		const FNiagaraEmitterID	EmitterID = InEmitterID.GetAndAdvance();
		const float CurrentTime = InCurrentTime.GetAndAdvance();
		const float DeltaTime = InDeltaTime.GetAndAdvance();
		const float SpawnCountScale = InSpawnCountScale.GetAndAdvance();
		const float PreviousTime = CurrentTime - DeltaTime;

		RandHelper.GetAndAdvance();

		if (EmitterID != LastEmitterID)
		{
			LastEmitterID = EmitterID;
			FNiagaraEmitterInstance* EmitterInstance = SystemInstance->GetEmitterByID(EmitterID);
			EmitterInstanceImpl = EmitterInstance ? EmitterInstance->AsStateful() : nullptr;
		}

		bool bDidSpawn = false;
		bool bHasRemainingSpawnInfos = false;
		if (bExecute && EmitterInstanceImpl)
		{
			for (const FNiagaraArraySpawnBurstEntry& SpawnEntry : ArrayRef.GetArray())
			{
				const float RelativeTime = SpawnEntry.SpawnTime - PreviousTime;

				bHasRemainingSpawnInfos |= RelativeTime < 0.0f;
				if (RelativeTime < 0.0f || RelativeTime >= DeltaTime)
				{
					continue;
				}

				const bool bShouldSpawn = !SpawnEntry.bSpawnProbabilityEnabled || (RandHelper.RandRange(i, 0.0f, 1.0f) < SpawnEntry.SpawnProbability);
				if (!bShouldSpawn)
				{
					continue;
				}

				int32 SpawnCount = SpawnEntry.SpawnCount;
				if (SpawnEntry.bSpawnCountMaxEnabled)
				{
					SpawnCount += RandHelper.RandRange(i, 0, FMath::Max(0, SpawnEntry.SpawnCountMax - SpawnEntry.SpawnCount));
				}

				if (SpawnCount <= 0)
				{
					continue;
				}

				SpawnCount = FMath::Max(FMath::FloorToInt(float(SpawnCount) * SpawnCountScale), 1);

				FNiagaraSpawnInfo& NewSpawnInfo = EmitterInstanceImpl->GetSpawnInfo().AddDefaulted_GetRef();
				NewSpawnInfo.Count			= SpawnCount;
				NewSpawnInfo.InterpStartDt	= RelativeTime;
				NewSpawnInfo.IntervalDt		= 0.0f;
				NewSpawnInfo.SpawnGroup		= SpawnEntry.SpawnGroup;
				bDidSpawn = true;
			}
		}

		OutDidSpawn.SetAndAdvance(bDidSpawn);
		HasRemainingSpawnInfos.SetAndAdvance(bHasRemainingSpawnInfos);
	}
}

#undef LOCTEXT_NAMESPACE
