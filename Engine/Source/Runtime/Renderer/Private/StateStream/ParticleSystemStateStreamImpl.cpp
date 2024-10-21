// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParticleSystemStateStreamImpl.h"
#include "Engine/World.h"
#include "ParticleHelper.h"
#include "ParticleSystemSceneProxy.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSystem.h"
#include "ScenePrivate.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

FParticleSystemObject::~FParticleSystemObject()
{
	FScene& Scene = (FScene&)PrimitiveSceneData.SceneProxy->GetScene();
	Scene.RemovePrimitive(&PrimitiveSceneDesc);

	if (TransformObject)
	{
		TransformObject->RemoveListener(this);
		TransformObject = nullptr;
	}
}

void FParticleSystemObject::OnTransformObjectDirty()
{
	FTransformObject::Info Info = TransformObject->GetInfo();
	// TODO: Implement this to handle changing visibility and movement
}

void FParticleSystemObject::InitializeSystem(FParticleSystemSceneProxyDesc& OutDesc, const FParticleSystemStaticState& Ss, const FParticleSystemDynamicState& Ds)
{
	if (Template == NULL)
	{
		return;
	}

	// Variables from UParticleSystemComponent and base classes
	float WarmupTime = Template->WarmupTime;
	float WarmupTickRate = Template->WarmupTickRate;
	bool bIsViewRelevanceDirty = true;
	bool bWasCompleted = false;
	int32 LODLevel = 0;
	EDetailMode DetailMode = DM_Medium;

	const int32 GlobalDetailMode = PDM_Medium;//GetCurrentDetailMode();
	const bool bCanEverRender = true;//CanEverRender();

		

	//simplified version.
	int32 NumInstances = EmitterInstances.Num();
	int32 NumEmitters = Template->Emitters.Num();
	const bool bIsFirstCreate = NumInstances == 0;
	EmitterInstances.SetNumZeroed(NumEmitters);

	bWasCompleted = bIsFirstCreate ? false : bWasCompleted;

	bool bClearDynamicData = false;
	int32 PreferredLODLevel = LODLevel;
	bool bSetLodLevels = LODLevel > 0; //We should set the lod level even when creating all emitters if the requested LOD is not 0. 

	for (int32 Idx = 0; Idx < NumEmitters; Idx++)
	{
		UParticleEmitter* Emitter = Template->Emitters[Idx];
		if (Emitter)
		{
			FParticleEmitterInstance* Instance = NumInstances == 0 ? NULL : EmitterInstances[Idx];
			check(GlobalDetailMode < EParticleDetailMode::PDM_MAX);
			const bool bDetailModeAllowsRendering = DetailMode <= GlobalDetailMode && (Emitter->DetailModeBitmask & (1 << GlobalDetailMode));
			const bool bShouldCreateAndOrInit = bDetailModeAllowsRendering && Emitter->HasAnyEnabledLODs() && bCanEverRender;

			if (bShouldCreateAndOrInit)
			{
				if (Instance)
				{
					Instance->SetHaltSpawning(false);
					Instance->SetHaltSpawningExternal(false);
				}
				else
				{
					Instance = Emitter->CreateInstance(*this);
					EmitterInstances[Idx] = Instance;
				}

				if (Instance)
				{
					Instance->bEnabled = true;
					Instance->InitParameters(Emitter);
					Instance->Init();

					UParticleLODLevel* EmitterLODLevel = Emitter->LODLevels[0];//LODIndex];
					//FMaterialRelevance& LODViewRel = CachedViewRelevanceFlags[LODIndex];
					Instance->GatherMaterialRelevance(&OutDesc.MaterialRelevance, EmitterLODLevel, GMaxRHIFeatureLevel);

					PreferredLODLevel = FMath::Min(PreferredLODLevel, Emitter->LODLevels.Num());
					bSetLodLevels |= !bIsFirstCreate;//Only set lod levels if we init any instances and it's not the first creation time.
				}
			}
			else
			{
				if (Instance)
				{
#if STATS
					Instance->PreDestructorCall();
#endif
					delete Instance;
					EmitterInstances[Idx] = NULL;
					bClearDynamicData = true;
				}
			}
		}
	}

	if (bClearDynamicData)
	{
		//ClearDynamicData();
	}

	if (bSetLodLevels)
	{
		if (PreferredLODLevel != LODLevel)
		{
			// This should never be higher...
			check(PreferredLODLevel < LODLevel);
			LODLevel = PreferredLODLevel;
		}

		for (int32 Idx = 0; Idx < EmitterInstances.Num(); Idx++)
		{
			FParticleEmitterInstance* Instance = EmitterInstances[Idx];
			// set the LOD levels here
			if (Instance)
			{
				Instance->CurrentLODLevelIndex	= LODLevel;

				// small safety net for OR-11322; can be removed if the ensure never fires after the change in SetTemplate (reset all instances LOD indices to 0)
				if (Instance->CurrentLODLevelIndex >= Instance->SpriteTemplate->LODLevels.Num())
				{
					Instance->CurrentLODLevelIndex = Instance->SpriteTemplate->LODLevels.Num()-1;
					ensureMsgf(false, TEXT("LOD access out of bounds (OR-11322). Please let olaf.piesche or simon.tovey know."));
				}
				Instance->CurrentLODLevel = Instance->SpriteTemplate->LODLevels[Instance->CurrentLODLevelIndex];
			}
		}
	}

	LWCTile = FLargeWorldRenderScalar::GetTileFor(GetComponentTransform().GetLocation());
}

void FParticleSystemObject::Update()
{
	float DeltaTimeTick = 1.0f/30.0f;
	bool bSuppressSpawning = false;

	// Tick Subemitters.
	int32 EmitterIndex;
	//NumSignificantEmitters = 0;
	for (EmitterIndex = 0; EmitterIndex < EmitterInstances.Num(); EmitterIndex++)
	{
		FParticleEmitterInstance* Instance = EmitterInstances[EmitterIndex];

		if (EmitterIndex + 1 < EmitterInstances.Num())
		{
			FParticleEmitterInstance* NextInstance = EmitterInstances[EmitterIndex+1];
			FPlatformMisc::Prefetch(NextInstance);
		}

		if (Instance && Instance->SpriteTemplate)
		{
			check(Instance->SpriteTemplate->LODLevels.Num() > 0);

			UParticleLODLevel* SpriteLODLevel = Instance->SpriteTemplate->GetCurrentLODLevel(Instance);
			if (SpriteLODLevel && SpriteLODLevel->bEnabled)
			{
				Instance->Tick(DeltaTimeTick, bSuppressSpawning);

				Instance->Tick_MaterialOverrides(EmitterIndex);
				//TotalActiveParticles += Instance->ActiveParticles;
			}
		}
	}

	FParticleDynamicData* ParticleDynamicData = CreateDynamicData(PrimitiveSceneData.SceneProxy->GetScene().GetFeatureLevel());
	FParticleSystemSceneProxy* Proxy = (FParticleSystemSceneProxy*)PrimitiveSceneData.SceneProxy;
	Proxy->UpdateData( ParticleDynamicData );

	bJustRegistered = false;
}

FParticleDynamicData* FParticleSystemObject::CreateDynamicData(ERHIFeatureLevel::Type InFeatureLevel)
{
	FParticleDynamicData* ParticleDynamicData = new FParticleDynamicData();

	if (Template)
	{
		ParticleDynamicData->SystemPositionForMacroUVs = GetComponentTransform().TransformPosition(Template->MacroUVPosition);
		ParticleDynamicData->SystemRadiusForMacroUVs = Template->MacroUVRadius;
	}

	{
		// Is the particle system allowed to run?
		if (true)//( bForcedInActive == false )
		{
			//SCOPE_CYCLE_COUNTER(STAT_ParticleSystemComponent_CreateDynamicData_Gather);
			ParticleDynamicData->DynamicEmitterDataArray.Reset();
			ParticleDynamicData->DynamicEmitterDataArray.Reserve(EmitterInstances.Num());

			//QUICK_SCOPE_CYCLE_COUNTER(STAT_ParticleSystemComponent_GetDynamicData);
			for (int32 EmitterIndex = 0; EmitterIndex < EmitterInstances.Num(); EmitterIndex++)
			{
				FDynamicEmitterDataBase* NewDynamicEmitterData = NULL;
				FParticleEmitterInstance* EmitterInst = EmitterInstances[EmitterIndex];
				if (EmitterInst)
				{
					//FScopeCycleCounterEmitter AdditionalScope(EmitterInst);

					// Generate the dynamic data for this emitter
					{
						//SCOPE_CYCLE_COUNTER(STAT_ParticleSystemComponent_GetDynamicData);
						bool bIsOwnerSeleted = false;
						NewDynamicEmitterData = EmitterInst->GetDynamicData(bIsOwnerSeleted, InFeatureLevel);
					}
					if( NewDynamicEmitterData != NULL )
					{
						NewDynamicEmitterData->bValid = true;
						ParticleDynamicData->DynamicEmitterDataArray.Add( NewDynamicEmitterData );
						NewDynamicEmitterData->EmitterIndex = EmitterIndex;

						NewDynamicEmitterData->EmitterIndex = EmitterIndex;
					}
				}
			}
		}
	}

	return ParticleDynamicData;
}

const FTransform& FParticleSystemObject::GetAsyncComponentToWorld() const { return TransformObject->GetInfo().WorldTransform; }
UObject* FParticleSystemObject::GetDistributionData() const { return nullptr; }
const FTransform& FParticleSystemObject::GetComponentTransform() const { return TransformObject->GetInfo().WorldTransform; }
FRotator FParticleSystemObject::GetComponentRotation() const { return {}; }
const FTransform& FParticleSystemObject::GetComponentToWorld() const { return TransformObject->GetInfo().WorldTransform; }
const FBoxSphereBounds& FParticleSystemObject::GetBounds() const { return PrimitiveSceneDesc.Bounds; }
TWeakObjectPtr<UWorld> FParticleSystemObject::GetWeakWorld() const { return {}; }
bool FParticleSystemObject::HasWorld() const { return true; }
bool FParticleSystemObject::HasWorldSettings() const { return {}; }
bool FParticleSystemObject::IsGameWorld() const { return true; }
float FParticleSystemObject::GetWorldTimeSeconds() const { return {}; }
float FParticleSystemObject::GetWorldEffectiveTimeDilation() const { return {}; }
FIntVector FParticleSystemObject::GetWorldOriginLocation() const { return {}; }
FSceneInterface* FParticleSystemObject::GetScene() const { return {}; }
bool FParticleSystemObject::GetFloatParameter(const FName InName, float& OutFloat) { return {}; }
const FVector3f& FParticleSystemObject::GetLWCTile() const { return LWCTile; }
FString FParticleSystemObject::GetName() const { return {}; }
FString FParticleSystemObject::GetFullName() const { return {}; }
FString FParticleSystemObject::GetPathName() const { return {}; }
bool FParticleSystemObject::IsActive() const { return {}; }
bool FParticleSystemObject::IsValidLowLevel() const { return {}; }
TArrayView<const FParticleSysParam> FParticleSystemObject::GetAsyncInstanceParameters() { return {}; }
int32 FParticleSystemObject::GetCurrentDetailMode() const { return {}; }
int32 FParticleSystemObject::GetCurrentLODIndex() const { return {}; }
const FVector& FParticleSystemObject::GetPartSysVelocity() const { return FVector::ZeroVector; }
const FVector& FParticleSystemObject::GetOldPosition() const { return FVector::ZeroVector; }
FFXSystem* FParticleSystemObject::GetFXSystem() const { return {}; }
const UParticleSystem* FParticleSystemObject::GetTemplate() const { return Template; }
TArrayView<const FParticleSysParam> FParticleSystemObject::GetInstanceParameters() const { return {}; }
TArrayView<FParticleEmitterInstance*> FParticleSystemObject::GetEmitterInstances() const { return {}; }
TArrayView<TObjectPtr<UMaterialInterface>> FParticleSystemObject::GetEmitterMaterials() const { return {}; }
FPrimitiveSceneProxy* FParticleSystemObject::GetSceneProxy() const { return PrimitiveSceneData.SceneProxy; }
bool FParticleSystemObject::GetIsWarmingUp() const { return {}; }
bool FParticleSystemObject::GetJustRegistered() const { return bJustRegistered; }
float FParticleSystemObject::GetWarmupTime() const { return {}; }
float FParticleSystemObject::GetEmitterDelay() const { return {}; }
FRandomStream& FParticleSystemObject::GetRandomStream() { return RandomStream; }
void FParticleSystemObject::SetComponentToWorld(const FTransform& NewComponentToWorld) { }
void FParticleSystemObject::DeactivateNextTick() { }
UParticleSystemComponent* FParticleSystemObject::AsComponent() const { return {}; }
void FParticleSystemObject::ReportEventSpawn(const FName InEventName, const float InEmitterTime, const FVector InLocation, const FVector InVelocity, const TArray<class UParticleModuleEventSendToGame*>& InEventData) { }
void FParticleSystemObject::ReportEventDeath(const FName InEventName, const float InEmitterTime, const FVector InLocation, const FVector InVelocity, const TArray<class UParticleModuleEventSendToGame*>& InEventData, const float InParticleTime) { }
void FParticleSystemObject::ReportEventCollision(const FName InEventName, const float InEmitterTime, const FVector InLocation, const FVector InDirection, const FVector InVelocity, const TArray<class UParticleModuleEventSendToGame*>& InEventData, const float InParticleTime, const FVector InNormal, const float InTime, const int32 InItem, const FName InBoneName, UPhysicalMaterial* PhysMat) { }
void FParticleSystemObject::ReportEventBurst(const FName InEventName, const float InEmitterTime, const int32 ParticleCount, const FVector InLocation, const TArray<class UParticleModuleEventSendToGame*>& InEventData) { }
TArrayView<FParticleEventSpawnData> FParticleSystemObject::GetSpawnEvents() const { return {}; }
TArrayView<FParticleEventDeathData> FParticleSystemObject::GetDeathEvents() const { return {}; }
TArrayView<FParticleEventCollideData> FParticleSystemObject::GetCollisionEvents() const { return {}; }
TArrayView<FParticleEventBurstData> FParticleSystemObject::GetBurstEvents() const { return {}; }
TArrayView<FParticleEventKismetData> FParticleSystemObject::GetKismetEvents() const { return {}; }

////////////////////////////////////////////////////////////////////////////////////////////////////

FParticleSystemStateStreamImpl::FParticleSystemStateStreamImpl(FScene* InScene)
:	Scene(InScene)
{
}

void FParticleSystemStateStreamImpl::SetTransformObject(FParticleSystemObject& Object, const FParticleSystemDynamicState& Ds)
{
	if (Object.TransformObject)
	{
		Object.TransformObject->RemoveListener(&Object);
		Object.TransformObject = nullptr;
	}

	const FTransformHandle& TransformHandle = Ds.GetTransform();
	if (TransformHandle.IsValid())
	{
		FTransformObject* TransformObject = static_cast<FTransformObject*>(TransformHandle.Render_GetUserData());
		check(TransformObject);
		TransformObject->AddListener(&Object);
		Object.TransformObject = TransformObject;
	}
}

void FParticleSystemStateStreamImpl::Render_OnCreate(const FParticleSystemStaticState& Ss, const FParticleSystemDynamicState& Ds, FParticleSystemObject*& UserData, bool IsDestroyedInSameFrame)
{
	check(!UserData);

	FParticleSystemObject& Object = *new FParticleSystemObject();
	Object.AddRef();

	SetTransformObject(Object, Ds);

	FTransformObject::Info Info = Object.TransformObject->GetInfo();
	const FTransform& Transform = Info.WorldTransform;

	//FBoxSphereBounds LocalBounds(ForceInitToZero);
	FBoxSphereBounds LocalBounds(FVector(-1000.0, -1000.0, -1000.0), FVector(1000.0, 1000.0, 1000.0), 1000.0);
	//if (Mesh)
	//{
	//	LocalBounds = Mesh->GetBounds();
	//}	

	UWorld& World = *Scene->World;


	Object.PrimitiveSceneDesc.RenderMatrix = Transform.ToMatrixWithScale();
	Object.PrimitiveSceneDesc.AttachmentRootPosition = Transform.GetLocation();
	Object.PrimitiveSceneDesc.PrimitiveSceneData = &Object.PrimitiveSceneData;
	Object.PrimitiveSceneDesc.LocalBounds = LocalBounds;
	Object.PrimitiveSceneDesc.Bounds = LocalBounds.TransformBy(Transform);

	FParticleSystemSceneProxyDesc Desc;
	Desc.SystemAsset = Ds.GetSystemAsset();
	//Desc.OverrideMaterials = const_cast<TArray<TObjectPtr<UMaterialInterface>>&>(Ds.GetOverrideMaterials());
	Desc.CustomPrimitiveData = &Object.CustomPrimitiveData;
	Desc.Scene = Scene;
	Desc.World = &World;
	Desc.FeatureLevel = World.GetFeatureLevel();
	Desc.bIsVisible = Info.bVisible;
	//Desc.MaterialRelevance.Raw = Ss.GetMaterialRelevance();

	//Desc.DynamicData = CreateDynamicData(Scene->GetFeatureLevel());
	//Desc.bOnlyOwnerSee = Ds.GetOnlyOwnerSee();
	//Desc.bOwnerNoSee = Ds.GetOwnerNoSee();
	//Desc.ActorOwners = Ds.GetOwners();


	#if WITH_EDITOR
	//Desc.TextureStreamingTransformScale = Transform.GetMaximumAxisScale();
	#endif

	Object.Template = Ds.GetSystemAsset();
	Object.InitializeSystem(Desc, Ss, Ds);

	Object.PrimitiveSceneData.SceneProxy = new FParticleSystemSceneProxy(Desc);
	Scene->AddPrimitive(&Object.PrimitiveSceneDesc);

	UserData = &Object;
	Objects.Add(&Object);
}

void FParticleSystemStateStreamImpl::Render_OnUpdate(const FParticleSystemStaticState& Ss, const FParticleSystemDynamicState& Ds, FParticleSystemObject*& UserData)
{
	if (!UserData)
	{
		return;
	}

	FParticleSystemObject& Object = *UserData;

	if (Ds.TransformModified())
	{
		SetTransformObject(Object, Ds);
	}
}

void FParticleSystemStateStreamImpl::Render_OnDestroy(const FParticleSystemStaticState& Ss, const FParticleSystemDynamicState& Ds, FParticleSystemObject*& UserData)
{
	if (UserData)
	{
		Objects.Remove(UserData);
		UserData->Release();
		UserData = nullptr;
	}
}

void FParticleSystemStateStreamImpl::Render_PostUpdate()
{
	TStateStream<FParticleSystemStateStreamSettings>::Render_PostUpdate();

	for (FParticleSystemObject* Object : Objects)
	{
		Object->Update();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
