// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraDataInterfaceCascadeEmitterParticles.h"

#include "NiagaraCompileHashVisitor.h"
#include "NiagaraDataSet.h"
#include "NiagaraDataSetAccessor.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraGPUSystemTick.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraShaderParametersBuilder.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraTypes.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDataInterfaceCascadeEmitterParticles)

#define LOCTEXT_NAMESPACE "NiagaraDataInterfaceCascadeEmitterParticles"

DEFINE_LOG_CATEGORY_STATIC(LogNiagaraCascadeEmitterParticles, Log, All);

namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate
{
	static const TCHAR* TemplateShaderFile = TEXT("/Plugin/FX/CascadeNiagaraConverterV2/Private/NiagaraDataInterfaceCascadeEmitterParticlesTemplate.ush");

	static const FName GetNumParticlesName(TEXT("GetNumParticles"));
	static const FName GetParticleName(TEXT("GetParticle"));
	static const FName GetLiveParticleName(TEXT("GetLiveParticle"));

	// Each particle is two float4s: position and sprite rotation, then velocity.
	static constexpr int32 Float4sPerParticle = 2;

	struct FInstanceData
	{
		FNiagaraSystemInstance* SystemInstance = nullptr;
		FNiagaraEmitterID SourceID;
		bool bWarnedGpuSource = false;
		TArray<FVector4f> ParticleData;
		uint32 NextSnapshotId = 1;
	};

	// Trivially destructible, as a rejected tick frees its data without destroying it. Snapshot zero means no particles.
	struct FGameToRenderData
	{
		uint32 SnapshotId = 0;
	};

	struct FSnapshot
	{
		uint32 SnapshotId = 0;
		TArray<FVector4f> ParticleData;
		bool bQueued = false;
	};

	FNiagaraEmitterInstance* FindSourceEmitter(FInstanceData& InstanceData, FNiagaraSystemInstance* SystemInstance, FName SourceEmitter)
	{
		if (FNiagaraEmitterInstance* Cached = SystemInstance->GetEmitterByID(InstanceData.SourceID))
		{
			return Cached;
		}
		for (const FNiagaraEmitterInstanceRef& EmitterInstance : SystemInstance->GetEmitters())
		{
			if (EmitterInstance->GetEmitterHandle().GetName() == SourceEmitter)
			{
				InstanceData.SourceID = EmitterInstance->GetEmitterID();
				return &EmitterInstance.Get();
			}
		}
		return nullptr;
	}

	// Lookup without caching, for VM functions, which can run on several threads at once.
	const FNiagaraEmitterInstance* FindSourceEmitterNoCache(const FInstanceData& InstanceData, FName SourceEmitter)
	{
		if (InstanceData.SystemInstance == nullptr)
		{
			return nullptr;
		}
		if (const FNiagaraEmitterInstance* Cached = InstanceData.SystemInstance->GetEmitterByID(InstanceData.SourceID))
		{
			return Cached;
		}
		for (const FNiagaraEmitterInstanceRef& EmitterInstance : InstanceData.SystemInstance->GetEmitters())
		{
			if (EmitterInstance->GetEmitterHandle().GetName() == SourceEmitter)
			{
				return &EmitterInstance.Get();
			}
		}
		return nullptr;
	}

	struct FNDIProxy : public FNiagaraDataInterfaceProxy
	{
		virtual int32 PerInstanceDataPassedToRenderThreadSize() const override { return sizeof(FGameToRenderData); }

		// Only called for ticks that will dispatch. The id stays in the tick's data for SetShaderParameters to find.
		virtual void ConsumePerInstanceDataFromGameThread(void* PerInstanceData, const FNiagaraSystemInstanceID& InstanceID) override
		{
			const uint32 SnapshotId = static_cast<const FGameToRenderData*>(PerInstanceData)->SnapshotId;
			if (TArray<FSnapshot>* Snapshots = Snapshots_RT.Find(InstanceID))
			{
				if (FSnapshot* Snapshot = Snapshots->FindByPredicate([SnapshotId](const FSnapshot& Candidate) { return Candidate.SnapshotId == SnapshotId; }))
				{
					Snapshot->bQueued = true;
				}
			}
		}

		// A queued snapshot is kept until a later dispatch passes it, so a pending tick never loses it. One never queued by the time
		// the next arrives belonged to a rejected tick, as each is added just ahead of its tick, and is dropped.
		void AddSnapshot(const FNiagaraSystemInstanceID& InstanceID, uint32 SnapshotId, TArray<FVector4f>&& ParticleData)
		{
			TArray<FSnapshot>& Snapshots = Snapshots_RT.FindOrAdd(InstanceID);
			Snapshots.RemoveAll([](const FSnapshot& Candidate) { return !Candidate.bQueued; });
			FSnapshot& Snapshot = Snapshots.AddDefaulted_GetRef();
			Snapshot.SnapshotId = SnapshotId;
			Snapshot.ParticleData = MoveTemp(ParticleData);
		}

		const FSnapshot* FindSnapshot(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const
		{
			const FNiagaraComputeDataInterfaceInstanceData* TickData = Context.GetSystemTick().DIInstanceData;
			const int32* Offset = TickData != nullptr ? TickData->InterfaceProxiesToOffsets.Find(const_cast<FNDIProxy*>(this)) : nullptr;
			if (Offset == nullptr)
			{
				return nullptr;
			}

			const uint32 SnapshotId = reinterpret_cast<const FGameToRenderData*>(static_cast<const uint8*>(TickData->PerInstanceDataForRT) + *Offset)->SnapshotId;
			TArray<FSnapshot>* Snapshots = Snapshots_RT.Find(Context.GetSystemInstanceID());
			if (SnapshotId == 0 || Snapshots == nullptr)
			{
				return nullptr;
			}
			const int32 Index = Snapshots->IndexOfByPredicate([SnapshotId](const FSnapshot& Snapshot) { return Snapshot.SnapshotId == SnapshotId; });
			if (Index == INDEX_NONE)
			{
				return nullptr;
			}
			// Ticks dispatch in order, so earlier snapshots are done; this one stays for the tick's later stages.
			Snapshots->RemoveAt(0, Index, EAllowShrinking::No);
			return &(*Snapshots)[0];
		}

		// Mutable as dispatch, which only has const access to the proxy, prunes it.
		mutable TMap<FNiagaraSystemInstanceID, TArray<FSnapshot>> Snapshots_RT;
	};
}

UNiagaraDataInterfaceCascadeEmitterParticles::UNiagaraDataInterfaceCascadeEmitterParticles(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Proxy.Reset(new NiagaraDataInterfaceCascadeEmitterParticlesPrivate::FNDIProxy());
}

void UNiagaraDataInterfaceCascadeEmitterParticles::PostInitProperties()
{
	Super::PostInitProperties();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		ENiagaraTypeRegistryFlags Flags = ENiagaraTypeRegistryFlags::AllowAnyVariable | ENiagaraTypeRegistryFlags::AllowParameter;
		FNiagaraTypeRegistry::Register(FNiagaraTypeDefinition(GetClass()), Flags);
	}
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::Equals(const UNiagaraDataInterface* Other) const
{
	if (!Super::Equals(Other))
	{
		return false;
	}
	return CastChecked<const UNiagaraDataInterfaceCascadeEmitterParticles>(Other)->SourceEmitter == SourceEmitter;
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::CopyToInternal(UNiagaraDataInterface* Destination) const
{
	if (!Super::CopyToInternal(Destination))
	{
		return false;
	}
	CastChecked<UNiagaraDataInterfaceCascadeEmitterParticles>(Destination)->SourceEmitter = SourceEmitter;
	return true;
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	NiagaraDataInterfaceCascadeEmitterParticlesPrivate::FInstanceData* InstanceData = new(PerInstanceData) NiagaraDataInterfaceCascadeEmitterParticlesPrivate::FInstanceData();
	InstanceData->SystemInstance = SystemInstance;
	return true;
}

void UNiagaraDataInterfaceCascadeEmitterParticles::DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	static_cast<FInstanceData*>(PerInstanceData)->~FInstanceData();

	ENQUEUE_RENDER_COMMAND(RemoveProxy)
	(
		[RT_Proxy = GetProxyAs<FNDIProxy>(), InstanceID = SystemInstance->GetId()](FRHICommandListImmediate& CmdList)
		{
			RT_Proxy->Snapshots_RT.Remove(InstanceID);
		}
	);
}

int32 UNiagaraDataInterfaceCascadeEmitterParticles::PerInstanceDataSize() const
{
	return sizeof(NiagaraDataInterfaceCascadeEmitterParticlesPrivate::FInstanceData);
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::PerInstanceTickPostSimulate(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance, float DeltaSeconds)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	FInstanceData* InstanceData = static_cast<FInstanceData*>(PerInstanceData);
	InstanceData->ParticleData.Reset();

	FNiagaraEmitterInstance* Source = FindSourceEmitter(*InstanceData, SystemInstance, SourceEmitter);
	if (Source == nullptr)
	{
		return false;
	}
	if (Source->GetSimTarget() != ENiagaraSimTarget::CPUSim)
	{
		if (!InstanceData->bWarnedGpuSource)
		{
			InstanceData->bWarnedGpuSource = true;
			UE_LOGF(LogNiagaraCascadeEmitterParticles, Warning, "Cascade Emitter Particles source \"%ls\" in %ls is a GPU emitter; only CPU sources can be read.", *SourceEmitter.ToString(), *SystemInstance->GetSystem()->GetName());
		}
		return false;
	}

	// After the CPU simulation and any large world tile rebase, and before the GPU tick is generated.
	const FNiagaraDataSet& ParticleData = Source->GetParticleData();
	const FNiagaraDataBuffer* CurrentData = ParticleData.GetCurrentData();
	const int32 NumParticles = CurrentData != nullptr ? int32(CurrentData->GetNumInstances()) : 0;
	if (NumParticles == 0)
	{
		return false;
	}

	const FNiagaraDataSetReaderFloat<FNiagaraPosition> PositionReader = FNiagaraDataSetAccessor<FNiagaraPosition>::CreateReader(ParticleData, TEXT("Position"));
	const FNiagaraDataSetReaderFloat<FVector3f> VelocityReader = FNiagaraDataSetAccessor<FVector3f>::CreateReader(ParticleData, TEXT("Velocity"));
	const FNiagaraDataSetReaderFloat<float> RotationReader = FNiagaraDataSetAccessor<float>::CreateReader(ParticleData, TEXT("SpriteRotation"));
	InstanceData->ParticleData.Reserve(NumParticles * Float4sPerParticle);
	for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
	{
		InstanceData->ParticleData.Emplace(FVector3f(PositionReader.GetSafe(ParticleIndex, FNiagaraPosition(ForceInitToZero))), RotationReader.GetSafe(ParticleIndex, 0.0f));
		InstanceData->ParticleData.Emplace(VelocityReader.GetSafe(ParticleIndex, FVector3f::ZeroVector), 0.0f);
	}
	return false;
}

void UNiagaraDataInterfaceCascadeEmitterParticles::ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& SystemInstance)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	FInstanceData* InstanceData = static_cast<FInstanceData*>(PerInstanceData);
	FGameToRenderData* RenderData = new(DataForRenderThread) FGameToRenderData();
	if (InstanceData->ParticleData.Num() > 0)
	{
		RenderData->SnapshotId = InstanceData->NextSnapshotId++;
		if (InstanceData->NextSnapshotId == 0)
		{
			InstanceData->NextSnapshotId = 1;
		}

		// Enqueued from tick generation, so it reaches the render thread ahead of the tick that references it.
		ENQUEUE_RENDER_COMMAND(AddCascadeEmitterParticlesSnapshot)
		(
			[RT_Proxy = GetProxyAs<FNDIProxy>(), SystemInstance, SnapshotId = RenderData->SnapshotId, ParticleData = InstanceData->ParticleData](FRHICommandListImmediate& CmdList) mutable
			{
				RT_Proxy->AddSnapshot(SystemInstance, SnapshotId, MoveTemp(ParticleData));
			}
		);
	}
}

// Runs the source first, so a CPU reader's GetLiveParticle sees this frame's particles.
void UNiagaraDataInterfaceCascadeEmitterParticles::GetEmitterDependencies(UNiagaraSystem* Asset, TArray<FVersionedNiagaraEmitter>& Dependencies) const
{
	if (Asset == nullptr || SourceEmitter.IsNone())
	{
		return;
	}
	for (const FNiagaraEmitterHandle& Handle : Asset->GetEmitterHandles())
	{
		if (Handle.GetName() == SourceEmitter)
		{
			Dependencies.Add(Handle.GetInstance());
			return;
		}
	}
}

void UNiagaraDataInterfaceCascadeEmitterParticles::GetEmitterReferencesByName(TArray<FString>& EmitterReferences) const
{
	if (!SourceEmitter.IsNone())
	{
		EmitterReferences.AddUnique(SourceEmitter.ToString());
	}
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::HasInternalAttributeReads(const UNiagaraEmitter* OwnerEmitter, const UNiagaraEmitter* Provider) const
{
	// The source's Velocity and SpriteRotation are read here, not by its own scripts, so keep them from being trimmed.
	return Provider != nullptr && !SourceEmitter.IsNone() && Provider->GetUniqueEmitterName() == SourceEmitter.ToString();
}

void UNiagaraDataInterfaceCascadeEmitterParticles::GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* InstanceData, FVMExternalFunction& OutFunc)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	if (BindingInfo.Name == GetNumParticlesName)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceCascadeEmitterParticles::VMGetNumParticles);
	}
	else if (BindingInfo.Name == GetParticleName)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceCascadeEmitterParticles::VMGetParticle);
	}
	else if (BindingInfo.Name == GetLiveParticleName)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceCascadeEmitterParticles::VMGetLiveParticle);
	}
}

void UNiagaraDataInterfaceCascadeEmitterParticles::VMGetNumParticles(FVectorVMExternalFunctionContext& Context)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	VectorVM::FUserPtrHandler<FInstanceData> InstanceData(Context);
	FNDIOutputParam<int32> OutNumParticles(Context);

	const int32 NumParticles = InstanceData->ParticleData.Num() / Float4sPerParticle;
	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		OutNumParticles.SetAndAdvance(NumParticles);
	}
}

void UNiagaraDataInterfaceCascadeEmitterParticles::VMGetParticle(FVectorVMExternalFunctionContext& Context)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	VectorVM::FUserPtrHandler<FInstanceData> InstanceData(Context);
	FNDIInputParam<int32> InIndex(Context);
	FNDIOutputParam<bool> OutValid(Context);
	FNDIOutputParam<FVector3f> OutPosition(Context);
	FNDIOutputParam<FVector3f> OutVelocity(Context);
	FNDIOutputParam<float> OutSpriteRotation(Context);

	const int32 NumParticles = InstanceData->ParticleData.Num() / Float4sPerParticle;
	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		const int32 Index = InIndex.GetAndAdvance();
		if (Index >= 0 && Index < NumParticles)
		{
			const FVector4f& PositionAndRotation = InstanceData->ParticleData[Index * Float4sPerParticle];
			const FVector4f& Velocity = InstanceData->ParticleData[Index * Float4sPerParticle + 1];
			OutValid.SetAndAdvance(true);
			OutPosition.SetAndAdvance(FVector3f(PositionAndRotation));
			OutVelocity.SetAndAdvance(FVector3f(Velocity));
			OutSpriteRotation.SetAndAdvance(PositionAndRotation.W);
		}
		else
		{
			OutValid.SetAndAdvance(false);
			OutPosition.SetAndAdvance(FVector3f::ZeroVector);
			OutVelocity.SetAndAdvance(FVector3f::ZeroVector);
			OutSpriteRotation.SetAndAdvance(0.0f);
		}
	}
}

void UNiagaraDataInterfaceCascadeEmitterParticles::VMGetLiveParticle(FVectorVMExternalFunctionContext& Context)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	VectorVM::FUserPtrHandler<FInstanceData> InstanceData(Context);
	FNDIInputParam<int32> InIndex(Context);
	FNDIOutputParam<bool> OutValid(Context);
	FNDIOutputParam<FVector3f> OutPosition(Context);
	FNDIOutputParam<FVector3f> OutVelocity(Context);
	FNDIOutputParam<float> OutNormalizedAge(Context);

	// The source simulates first, as the emitter reference orders it ahead of this reader, so this is its current frame.
	const FNiagaraEmitterInstance* Source = FindSourceEmitterNoCache(*InstanceData, SourceEmitter);
	const FNiagaraDataSet* ParticleData = Source != nullptr && Source->GetSimTarget() == ENiagaraSimTarget::CPUSim ? &Source->GetParticleData() : nullptr;
	const FNiagaraDataBuffer* CurrentData = ParticleData != nullptr ? ParticleData->GetCurrentData() : nullptr;
	const int32 NumParticles = CurrentData != nullptr ? int32(CurrentData->GetNumInstances()) : 0;
	if (NumParticles == 0)
	{
		for (int32 i = 0; i < Context.GetNumInstances(); ++i)
		{
			OutValid.SetAndAdvance(false);
			OutPosition.SetAndAdvance(FVector3f::ZeroVector);
			OutVelocity.SetAndAdvance(FVector3f::ZeroVector);
			OutNormalizedAge.SetAndAdvance(0.0f);
		}
		return;
	}

	const FNiagaraDataSetReaderFloat<FNiagaraPosition> PositionReader = FNiagaraDataSetAccessor<FNiagaraPosition>::CreateReader(*ParticleData, TEXT("Position"));
	const FNiagaraDataSetReaderFloat<FVector3f> VelocityReader = FNiagaraDataSetAccessor<FVector3f>::CreateReader(*ParticleData, TEXT("Velocity"));
	const FNiagaraDataSetReaderFloat<float> NormalizedAgeReader = FNiagaraDataSetAccessor<float>::CreateReader(*ParticleData, TEXT("NormalizedAge"));
	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		const int32 Index = InIndex.GetAndAdvance();
		const bool bValid = Index >= 0 && Index < NumParticles;
		OutValid.SetAndAdvance(bValid);
		OutPosition.SetAndAdvance(bValid ? FVector3f(PositionReader.GetSafe(Index, FNiagaraPosition(ForceInitToZero))) : FVector3f::ZeroVector);
		OutVelocity.SetAndAdvance(bValid ? VelocityReader.GetSafe(Index, FVector3f::ZeroVector) : FVector3f::ZeroVector);
		OutNormalizedAge.SetAndAdvance(bValid ? NormalizedAgeReader.GetSafe(Index, 0.0f) : 0.0f);
	}
}

#if WITH_EDITORONLY_DATA
void UNiagaraDataInterfaceCascadeEmitterParticles::GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	FNiagaraFunctionSignature BaseSignature;
	BaseSignature.Inputs.Emplace(FNiagaraTypeDefinition(GetClass()), TEXT("EmitterParticles"));
	BaseSignature.bMemberFunction = true;
	BaseSignature.bRequiresContext = false;
	BaseSignature.ModuleUsageBitmask = ENiagaraScriptUsageMask::Particle;

	{
		FNiagaraFunctionSignature& Signature = OutFunctions.Add_GetRef(BaseSignature);
		Signature.Name = GetNumParticlesName;
		Signature.Description = LOCTEXT("GetNumParticlesDescription", "The number of live particles in the source emitter, copied after its CPU simulation: GPU readers see this frame's, CPU readers the previous frame's.");
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetIntDef(), TEXT("NumParticles"));
	}
	{
		FNiagaraFunctionSignature& Signature = OutFunctions.Add_GetRef(BaseSignature);
		Signature.Name = GetParticleName;
		Signature.Description = LOCTEXT("GetParticleDescription", "A source particle's simulation space position, velocity and sprite rotation by index. Valid is false for an index outside the live particles.");
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetIntDef(), TEXT("Index"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Valid"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Velocity"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("SpriteRotation"));
	}
	{
		FNiagaraFunctionSignature& Signature = OutFunctions.Add_GetRef(BaseSignature);
		Signature.Name = GetLiveParticleName;
		Signature.Description = LOCTEXT("GetLiveParticleDescription", "A source particle's simulation space position, velocity and normalized age by index, read from this frame's source for a CPU reader. Valid is false for an index outside the live particles.");
		Signature.bSupportsGPU = false;
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetIntDef(), TEXT("Index"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Valid"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Velocity"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetFloatDef(), TEXT("NormalizedAge"));
	}
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const
{
	bool bSuccess = Super::AppendCompileHash(InVisitor);
	bSuccess &= InVisitor->UpdateShaderFile(NiagaraDataInterfaceCascadeEmitterParticlesPrivate::TemplateShaderFile);
	bSuccess &= InVisitor->UpdateShaderParameters<FShaderParameters>();
	return bSuccess;
}

void UNiagaraDataInterfaceCascadeEmitterParticles::GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, FString& OutHLSL)
{
	const TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("ParameterName"), ParamInfo.DataInterfaceHLSLSymbol },
	};
	AppendTemplateHLSL(OutHLSL, NiagaraDataInterfaceCascadeEmitterParticlesPrivate::TemplateShaderFile, TemplateArgs);
}

bool UNiagaraDataInterfaceCascadeEmitterParticles::GetFunctionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, const FNiagaraDataInterfaceGeneratedFunction& FunctionInfo, int FunctionInstanceIndex, FString& OutHLSL)
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	return FunctionInfo.DefinitionName == GetNumParticlesName || FunctionInfo.DefinitionName == GetParticleName;
}
#endif

void UNiagaraDataInterfaceCascadeEmitterParticles::BuildShaderParameters(FNiagaraShaderParametersBuilder& ShaderParametersBuilder) const
{
	ShaderParametersBuilder.AddNestedStruct<FShaderParameters>();
}

void UNiagaraDataInterfaceCascadeEmitterParticles::SetShaderParameters(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const
{
	using namespace NiagaraDataInterfaceCascadeEmitterParticlesPrivate;

	const FSnapshot* Snapshot = Context.GetProxy<FNDIProxy>().FindSnapshot(Context);
	FRDGBuilder& GraphBuilder = Context.GetGraphBuilder();

	FShaderParameters* ShaderParameters = Context.GetParameterNestedStruct<FShaderParameters>();
	if (Snapshot != nullptr && Snapshot->ParticleData.Num() > 0)
	{
		FRDGBufferRef ParticleBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), Snapshot->ParticleData.Num()), TEXT("NiagaraCascadeEmitterParticles"));
		GraphBuilder.QueueBufferUpload(ParticleBuffer, Snapshot->ParticleData.GetData(), Snapshot->ParticleData.Num() * Snapshot->ParticleData.GetTypeSize());

		ShaderParameters->NumParticles = uint32(Snapshot->ParticleData.Num() / Float4sPerParticle);
		ShaderParameters->ParticleData = GraphBuilder.CreateSRV(ParticleBuffer, PF_A32B32G32R32F);
	}
	else
	{
		ShaderParameters->NumParticles = 0;
		ShaderParameters->ParticleData = Context.GetComputeDispatchInterface().GetEmptyBufferSRV(GraphBuilder, PF_A32B32G32R32F);
	}
}

#undef LOCTEXT_NAMESPACE
