// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParticleSystemEntityComponent.h"

#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "ParticleSystem/ParticleSystemEntitySceneComponentUtils.h"
#include "PlaybackPresentation.h"
#include "TransformEntityComponent.h"

#include "Assets/AssetTypes.h"
#include "Engine/Texture.h"
#include "Kismet/GameplayStatics.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/DataBunch.h"
#include "Net/UnrealNetwork.h"
#include "ReplicationEntityComponent.h"
#include "TimerManager.h"
#include "VersePredicts.h"
#include "VerseVM/VVMNames.h"

#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemEmitterState.h"
#include "SceneGraph.particle_system_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ParticleSystemEntityComponent)

namespace verse
{
namespace particle_system_component_private
{
	static bool SetStructParameter(UNiagaraComponent* NiagaraComponent, const UObject* ObjectSource, const FStructProperty* StructProperty, const FString& UnmangledName)
	{
		if (StructProperty->Struct)
		{
			if (StructProperty->Struct == StaticStruct<verse::vector2>())
			{
				const verse::vector2* VerseVector = StructProperty->ContainerPtrToValuePtr<verse::vector2>(ObjectSource);
				NiagaraComponent->SetVariableVec2(FName(UnmangledName), verse::SpatialMath::ToFVector2D(*VerseVector));
				return true;
			}
			if (StructProperty->Struct == StaticStruct<verse::vector3>())
			{
				const verse::vector3* VerseVector = StructProperty->ContainerPtrToValuePtr<verse::vector3>(ObjectSource);
				NiagaraComponent->SetVariableVec3(FName(UnmangledName), verse::SpatialMath::ToFVector(*VerseVector));
				return true;
			}
			if (StructProperty->Struct == StaticStruct<FVVector3>())
			{
				const FVVector3* VerseVector = StructProperty->ContainerPtrToValuePtr<FVVector3>(ObjectSource);
				// @Todo Figure out if this is a scalar or a translation/position
				NiagaraComponent->SetVariableVec3(FName(UnmangledName), VerseSpatialMath::ToFVector(*VerseVector));
				return true;
			}
			if (StructProperty->Struct == StaticStruct<verse::color>())
			{
				const verse::color* VerseColor = StructProperty->ContainerPtrToValuePtr<verse::color>(ObjectSource);
				const FLinearColor LinearColor = verse::Colors::ToFLinearColor(*VerseColor);
				NiagaraComponent->SetVariableLinearColor(FName(UnmangledName), LinearColor);
				return true;
			}
		}
		return false;
	}

	static bool SetOptionalParameter(UNiagaraComponent* NiagaraComponent, const UObject* ObjectSource, const FOptionalProperty* OptionalProperty, const FString& UnmangledName)
	{
		if (const FObjectProperty* OptionalObjectProperty = CastField<FObjectProperty>(OptionalProperty->GetValueProperty()))
		{
			const void* OptionalObjectSource = OptionalProperty->ContainerPtrToValuePtr<void>(ObjectSource);

			const bool bIsOptionalSet = OptionalProperty->IsSet(OptionalObjectSource);
			if ( OptionalObjectProperty->PropertyClass == material::StaticClass() )
			{
				UMaterialInterface* MaterialInterface = nullptr;
				if ( bIsOptionalSet )
				{
					material* VerseMaterial = Cast<material>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
					MaterialInterface = VerseMaterial ? VerseMaterial->GetMaterialInterface() : nullptr;
				}
				NiagaraComponent->SetVariableMaterial(FName(UnmangledName), MaterialInterface);
				return true;
			}
			else if (OptionalObjectProperty->PropertyClass == texture::StaticClass())
			{
				UTexture* Texture = nullptr;
				if (bIsOptionalSet)
				{
					texture* VerseTexture = Cast<texture>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
					Texture = VerseTexture ? VerseTexture->Get<UTexture>() : nullptr;
				}
				NiagaraComponent->SetVariableTexture(FName(UnmangledName), Texture);
				return true;
			}
			else if (OptionalObjectProperty->PropertyClass == entity::StaticClass())
			{
				entity* Entity = nullptr;
				if (bIsOptionalSet)
				{
					Entity = Cast<entity>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
				}
				NiagaraComponent->SetVariableObject(FName(UnmangledName), Entity);
				return true;
			}
		}
		return false;
	}

	//-OPT: Avoid having to convert the various types into temp arrays
	static bool SetArrayParameter(UNiagaraComponent* NiagaraComponent, const UObject* ObjectSource, const FArrayProperty* ArrayProperty, const FString& UnmangledName)
	{
		if (ArrayProperty->Inner)
		{
			if (CastField<const FBoolProperty>(ArrayProperty->Inner))
			{
				// Note: Due to BoolProperty masking only test the first bit
				const TArray<uint8>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<uint8>>(ObjectSource);
				TArray<bool> TempArray;
				TempArray.SetNumUninitialized(ArrayData->Num());
				for (int32 i = 0; i < TempArray.Num(); ++i)
				{
					const uint8& Value = (*ArrayData)[i];
					TempArray[i] = (Value & 0x1) != 0;
				}
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayBool(NiagaraComponent, FName(UnmangledName), TempArray);
				return true;
			}

			if (CastField<const FInt64Property>(ArrayProperty->Inner))
			{
				const TArray<int64>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<int64>>(ObjectSource);
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayInt32(NiagaraComponent, FName(UnmangledName), *ArrayData);
				return true;
			}

			if (CastField<const FDoubleProperty>(ArrayProperty->Inner))
			{
				const TArray<double>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<double>>(ObjectSource);
				UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(NiagaraComponent, FName(UnmangledName), *ArrayData);
				return true;
			}

			if (const FStructProperty* ArrayStructProperty = CastField<FStructProperty>(ArrayProperty->Inner))
			{
				if (ArrayStructProperty->Struct == nullptr)
				{
					return false;
				}

				if (ArrayStructProperty->Struct == StaticStruct<verse::vector2>())
				{
					const TArray<verse::vector2>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<verse::vector2>>(ObjectSource);
					TArray<FVector2f> TempArray;
					TempArray.SetNumUninitialized(ArrayData->Num());
					for (int32 i = 0; i < TempArray.Num(); ++i)
					{
						const verse::vector2& Value = (*ArrayData)[i];
						TempArray[i] = FVector2f(verse::SpatialMath::ToFVector2D(Value));
					}
					UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector2D(NiagaraComponent, FName(UnmangledName), TempArray);
					return true;
				}

				if (ArrayStructProperty->Struct == StaticStruct<verse::vector3>())
				{
					const TArray<verse::vector3>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<verse::vector3>>(ObjectSource);

					// vector3 array represents both a Position & FVector3f so we need to figure out which one this is
					const FName DataInterfaceName(UnmangledName);
					if (UNiagaraFunctionLibrary::GetDataInterface<UNiagaraDataInterfaceArrayPosition>(NiagaraComponent, DataInterfaceName))
					{
						TArray<FVector> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const verse::vector3& Value = (*ArrayData)[i];
							TempArray[i] = verse::SpatialMath::ToFVector(Value);
						}
						UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(NiagaraComponent, DataInterfaceName, TempArray);
					}
					else
					{
						TArray<FVector3f> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const verse::vector3& Value = (*ArrayData)[i];
							TempArray[i] = FVector3f(verse::SpatialMath::ToFVector(Value));
						}
						UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector(NiagaraComponent, DataInterfaceName, TempArray);
					}
					return true;
				}

				if (ArrayStructProperty->Struct == StaticStruct<FVVector3>())
				{
					const TArray<FVVector3>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<FVVector3>>(ObjectSource);

					// vector3 array represents both a Position & FVector3f so we need to figure out which one this is
					const FName DataInterfaceName(UnmangledName);
					if (UNiagaraFunctionLibrary::GetDataInterface<UNiagaraDataInterfaceArrayPosition>(NiagaraComponent, DataInterfaceName))
					{
						TArray<FVector> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const FVVector3& Value = (*ArrayData)[i];
							// @Todo Figure out if this is a scalar or a translation/position
							TempArray[i] = VerseSpatialMath::ToFVector(Value);
						}
						UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(NiagaraComponent, DataInterfaceName, TempArray);
					}
					else
					{
						TArray<FVector3f> TempArray;
						TempArray.SetNumUninitialized(ArrayData->Num());
						for (int32 i = 0; i < TempArray.Num(); ++i)
						{
							const FVVector3& Value = (*ArrayData)[i];
							// @Todo Figure out if this is a scalar or a translation/position
							TempArray[i] = FVector3f(VerseSpatialMath::ToFVector(Value));
						}
						UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector(NiagaraComponent, DataInterfaceName, TempArray);
					}
					return true;
				}

				if (ArrayStructProperty->Struct == StaticStruct<verse::color>())
				{
					const TArray<verse::color>* ArrayData = ArrayProperty->ContainerPtrToValuePtr<TArray<verse::color>>(ObjectSource);
					TArray<FLinearColor> TempArray;
					TempArray.SetNumUninitialized(ArrayData->Num());
					for (int32 i = 0; i < TempArray.Num(); ++i)
					{
						const verse::color& Value = (*ArrayData)[i];
						TempArray[i] = verse::Colors::ToFLinearColor(Value);
					}
					UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(NiagaraComponent, FName(UnmangledName), TempArray);
					return true;
				}
			}
		}
		return false;
	}

	static bool SetParameterFromProperty(UNiagaraComponent* NiagaraComponent, const UObject* ObjectSource, const FProperty* InProperty)
	{
		// If the name wasn't mangled it didn't come from Verse
		//-OPT: We should avoid strings and use FNameBuilder instead, this should tricky into the Verse side also
		bool bWasUnmangled = false;
		FString UnmangledName = Verse::Names::Private::UnmangleCasedName(InProperty->GetFName(), &bWasUnmangled);
		if (!bWasUnmangled)
		{
			return false;
		}

		if (const FBoolProperty* BoolProperty = CastField<const FBoolProperty>(InProperty))
		{
			const bool BoolValue = BoolProperty->GetPropertyValue_InContainer(ObjectSource);
			NiagaraComponent->SetVariableBool(FName(UnmangledName), BoolValue);
			return true;
		}

		if (const FInt64Property* Int64Property = CastField<const FInt64Property>(InProperty))
		{
			const int64 IntValue = Int64Property->GetPropertyValue_InContainer(ObjectSource);
			NiagaraComponent->SetVariableInt(FName(UnmangledName), int32(IntValue));
			return true;
		}

		if (const FDoubleProperty* DoubleProperty = CastField<const FDoubleProperty>(InProperty))
		{
			const double DoubleValue = DoubleProperty->GetPropertyValue_InContainer(ObjectSource);
			NiagaraComponent->SetVariableFloat(FName(UnmangledName), float(DoubleValue));
			return true;
		}

		if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
		{
			return SetStructParameter(NiagaraComponent, ObjectSource, StructProperty, UnmangledName);
		}

		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(InProperty))
		{
			return SetOptionalParameter(NiagaraComponent, ObjectSource, OptionalProperty, UnmangledName);
		}

		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InProperty))
		{
			return SetArrayParameter(NiagaraComponent, ObjectSource, ArrayProperty, UnmangledName);
		}

		return false;
	}

	/** The material a set optional material property holds, nullptr for any other property. */
	static material* GetMaterialFromProperty(const UObject* ObjectSource, const FProperty* InProperty)
	{
		const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(InProperty);
		const FObjectProperty* OptionalObjectProperty = OptionalProperty ? CastField<FObjectProperty>(OptionalProperty->GetValueProperty()) : nullptr;
		if (!OptionalObjectProperty || OptionalObjectProperty->PropertyClass != material::StaticClass())
		{
			return nullptr;
		}

		const void* OptionalObjectSource = OptionalProperty->ContainerPtrToValuePtr<void>(ObjectSource);
		if (!OptionalProperty->IsSet(OptionalObjectSource))
		{
			return nullptr;
		}
		return Cast<material>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource));
	}

	/** Visits every property of the Verse classes of an object, from its class up to the first native-bound one. */
	static void ForEachVerseClassProperty(const UObject* Object, TFunctionRef<void(const FProperty*)> Visitor)
	{
		for (UVerseClass* CurrentClass = Cast<UVerseClass>(Object->GetClass());
			CurrentClass && !CurrentClass->IsNativeBound();
			CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass()))
		{
			for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				Visitor(*It);
			}
		}
	}

	//-OPT: Build a mapping from component properties -> parameters for quick pushing data.
	static bool SetParametersFromVerseProperties(UNiagaraComponent* NiagaraComponent, const UObject* ObjectSource)
	{
		bool bAnyParameterBound = false;

		UVerseClass* CurrentClass = Cast<UVerseClass>(ObjectSource->GetClass());
		while (CurrentClass != nullptr && !CurrentClass->IsNativeBound())
		{
			for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				FProperty* Prop = *It;
				if (Prop && (Prop->GetPropertyFlags() & CPF_Net))
				{
					bAnyParameterBound |= SetParameterFromProperty(NiagaraComponent, ObjectSource, Prop);
				}
			}

			CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
		}
		return bAnyParameterBound;
	}
} //namespace particle_system_component_private

PARTICLE_SYSTEM_COMPONENT_IMPL();

void particle_system_component::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	UE::Net::EntityReplicationUtil::MakeLifetimePropertiesPushBased(*this, *StaticClass(), OutLifetimeProps);
}

void particle_system_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
	checkf(TransformComponent.IsValid(), TEXT("This particle system component is expecting a transform component"));

	PredictedPlayback.Bind(*this);
}

void particle_system_component::OnUninitializingInternal()
{
	PredictedPlayback.Unbind();
	TransformComponent.Reset();

	Super::OnUninitializingInternal();
}

void particle_system_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();

	PredictedPlayback.OnEnteredScene();

	bool bIsDedicatedServer = GetWorldChecked()->GetNetMode() == NM_DedicatedServer;
	if (bWantsImplementation.Get() && !bIsDedicatedServer)
	{
		// Spawn particle system proxy actor
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transitional)
	#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
	#endif // WITH_EDITOR

		// Spawn actor, set asset and parameters
		ParticleSystemProxy = Cast<AParticleSystemProxyActor>(GetWorldChecked()->SpawnActor(AParticleSystemProxyActor::StaticClass(), nullptr, SpawnParameters));
		if (ParticleSystemProxy)
		{
			ParticleSystemProxy->SetActorTransform(UE::SceneGraphAPI::GetRenderGlobalFTransform(GetEntityChecked()));
		#if WITH_EDITOR
			ParticleSystemProxy->SelectionEntity = Entity;
		#endif

			// Consumes the finalized entity transform right after the TransformComputation graph
			FUpdateDependencies Deps;
			Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
			UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, &particle_system_component::UpdateTransform, Deps);

			// Re-consumes transforms written after physics so the proxy doesn't render a frame behind the entity's meshes
			UpdateTransformEndFrameConnector = UWorldExecutionSubsystem::GetEndFrameOrGlobal(GetWorld()).RegisterObject(this, &particle_system_component::UpdateTransform, Deps);
		}

		if ( UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent() )
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			NiagaraComponent->SetCreateSceneComponentUtilsFunction([Owner=this]() { return new FNiagaraEntitySceneComponentUtils(Owner); });
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			NiagaraComponent->SetAsset(GetNiagaraSystemFromAsset());
			particle_system_component_private::SetParametersFromVerseProperties(NiagaraComponent, this);
			RebindMaterialPaths();
			
			if (TickPostPhysicsInternal.Get())
			{
				NiagaraComponent->SetTickGroup(ETickingGroup::TG_PostPhysics);
				NiagaraComponent->SetTickBehavior(ENiagaraTickBehavior::UseComponentTickGroup);
			}

		#if WITH_EDITOR
			NiagaraComponent->OnSynchronizedWithAssetParameters().AddWeakLambda(this, [this]
			{
				// During undo/redo the Niagara component skips reactivation and the transaction does not restore the transient proxy, so reinitialize it once the transaction has completed
				if (!GIsTransacting || !ParticleSystemProxy || GetWorldChecked()->IsGameWorld() || !Enabled.Get() || !AutoPlayInEditor.Get())
				{
					return;
				}

				GetWorldChecked()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(ParticleSystemProxy.Get(), [this]
				{
					UNiagaraComponent* ProxyNiagaraComponent = GetProxyNiagaraComponent();
					if (ProxyNiagaraComponent && !ProxyNiagaraComponent->IsActive())
					{
						ProxyNiagaraComponent->ReinitializeSystem();
					}
				}));
			});

			// When in the editor OnBeginSimulationInternal will not be called so we need to manually activate if required
			const bool bIsInEditor = !GetWorldChecked()->IsGameWorld();
			if (bIsInEditor && Enabled.Get() && AutoPlayInEditor.Get())
			{
				NiagaraComponent->Activate(true);
			}
		#endif
		
			if (GetWorldChecked()->IsGameWorld() && !PredictedPlayback.IsActive())
        	{
        		// When switching from relevant, to not relevant, to relevant again, OnRep are not called if their values didn't change, unless 
        		// replicated properties are set to REPNOTIFY_Always. Our replicated properties are defined in verse. So instead we manually call
        		// the OnRep to make sure the client state matches the server state.
        		OnRep_Enabled();
        		OnRep_StartCounter();
        	}
		}
	}
}

void particle_system_component::OnRemovingFromSceneInternal()
{
	PredictedPlayback.OnLeftScene();

	if (UpdateTransformConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(UpdateTransformConnector);
	}
	if (UpdateTransformEndFrameConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(UpdateTransformEndFrameConnector);
	}

	if (ParticleSystemProxy)
	{
#if WITH_EDITOR
		if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
		{
			NiagaraComponent->OnSynchronizedWithAssetParameters().RemoveAll(this);
		}
#endif
		GetWorldChecked()->DestroyActor(ParticleSystemProxy.Get());
		ParticleSystemProxy = nullptr;
	}

#if WITH_EDITOR
	if (SelectedCorrespondingActor && SelectedCorrespondingActor->IsUnreachable())
	{
		SelectedCorrespondingActor = nullptr;
	}
#endif	// WITH_EDITOR

	Super::OnRemovingFromSceneInternal();
}

void particle_system_component::UpdateMaterialReplicationLink(const FProperty* Property)
{
	replication_component* RepComp = Entity->GetComponentByType<replication_component>();
	if (!RepComp || !RepComp->IsReplicationEnabled())
	{
		return;
	}

	const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property);
	const FObjectProperty* OptionalObjectProperty = OptionalProperty ? CastField<FObjectProperty>(OptionalProperty->GetValueProperty()) : nullptr;
	if (OptionalProperty && OptionalObjectProperty && OptionalObjectProperty->PropertyClass == material::StaticClass())
	{
		FName PropertyName = Property->GetFName();
		TWeakObjectPtr<material>* OldMaterial = ReplicatedMaterialRefs.Find(PropertyName);
		if (OldMaterial && OldMaterial->IsValid())
		{
			// Find any previous links established between this property and a material and remove them
			OldMaterial->Get()->RemoveReplicationLink(Entity);
		}
		ReplicatedMaterialRefs.Remove(PropertyName);

		const void* OptionalObjectSource = OptionalProperty->ContainerPtrToValuePtr<void>(this);
		if (OptionalObjectSource && OptionalProperty->IsSet(OptionalObjectSource))
		{
			if (material* NewMaterial = Cast<material>(OptionalObjectProperty->GetObjectPropertyValue_InContainer(OptionalObjectSource)))
			{
				// Get the new value assigned to the property and create a replication link to that
				NewMaterial->CreateReplicationLink(Entity);
				ReplicatedMaterialRefs.Add(PropertyName, NewMaterial);
			}
		}
	}
}

void particle_system_component::RebindMaterialPaths()
{
	TArray<UVerseAssetPtr*, TInlineAllocator<8>> Materials;
	particle_system_component_private::ForEachVerseClassProperty(this, [this, &Materials](const FProperty* Property)
	{
		if (material* Material = particle_system_component_private::GetMaterialFromProperty(this, Property))
		{
			Materials.AddUnique(Material);
		}
	});

	MaterialPathBindings.Rebind(this, Materials, [this](UVerseAssetPtr& Asset)
	{
		Asset.GetOnAssetPathNameReplicated().AddUObject(this, &particle_system_component::OnMaterialPathReplicated);
	});
}

void particle_system_component::OnMaterialPathReplicated()
{
	UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent();
	if (!NiagaraComponent)
	{
		return;
	}

	particle_system_component_private::ForEachVerseClassProperty(this, [this, NiagaraComponent](const FProperty* Property)
	{
		if (particle_system_component_private::GetMaterialFromProperty(this, Property))
		{
			particle_system_component_private::SetParameterFromProperty(NiagaraComponent, this, Property);
		}
	});
}

void particle_system_component::OnBeginSimulation()
{
	Super::OnBeginSimulation();

	if (material::IsRootObjectReplicationEnabled())
	{
		if (GetClass() != particle_system_component::StaticClass())
		{
			for (TFieldIterator<FProperty> It(GetClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				UpdateMaterialReplicationLink(*It);
			}
		}
	}
}

void particle_system_component::OnEndSimulation()
{
	Super::OnEndSimulation();

	if (material::IsRootObjectReplicationEnabled())
	{
		for (auto& Pair : ReplicatedMaterialRefs)
		{
			TWeakObjectPtr<material>& ReplicatedMaterialRef = Pair.Value;
			if (ensure(ReplicatedMaterialRef.IsValid()))
			{
				ReplicatedMaterialRef->RemoveReplicationLink(Entity);
			}
		}
		ReplicatedMaterialRefs.Empty();
	}
}

void particle_system_component::OnBeginSimulationInternal()
{
	Super::OnBeginSimulationInternal();

	if (PredictedPlayback.IsActive())
	{
		if (!UE::Net::EntityReplicationUtil::IsClientWorld(GetWorld()) && PredictedPlayback.IsInDefaultState() && Enabled.Get() && AutoPlay.Get())
		{
			Play();
		}
		return;
	}

	// If the StartCounter is in the default state make sure to set the Play state accordinly
	// If the StartCounter is not in the default state then the component contains replicated data so we don't want to accidentally Play()
	if (StartCounter.Get() == -1)
	{
		if (Enabled.Get() && AutoPlay.Get())
		{
			Play();
		}
	}
}

#if WITH_EDITOR
void particle_system_component::SetRenderAsSelected(bool bSelected)
{
	if (ParticleSystemProxy)
	{
		ParticleSystemProxy->bRenderSelected = bSelected;
		ParticleSystemProxy->PushSelectionToProxies();
		ParticleSystemProxy->MarkComponentsRenderStateDirty();
	}
}
#endif

void particle_system_component::Enable()
{
	if (Enabled.Get() == true)
	{
		return;
	}

	Enabled.Set(true, this);
	UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &Enabled);

	OnRep_Enabled();

	if (AutoPlay.Get())
	{
		Play();
	}
}

void particle_system_component::Disable()
{
	if (Enabled.Get() == false)
	{
		return;
	}

	Enabled.Set(false, this);
	UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &Enabled);
	Stop();

	OnRep_Enabled();
}

TOptional<EVerseTrue> particle_system_component::IsEnabled() const
{
	return Enabled.Get() ? TOptional<EVerseTrue>(EVerseTrue::Value) : TOptional<EVerseTrue>();
}

void particle_system_component::Play()
{
	if (!Enabled.Get())
	{
		return;
	}

	if (PredictedPlayback.IsActive())
	{
		PredictedPlayback.Play();
		return;
	}

	if (bPlaying.Set(true))
	{
		OnPlayStop();
	}
}

void particle_system_component::Stop()
{
	if (PredictedPlayback.IsActive())
	{
		PredictedPlayback.Stop();
		return;
	}

	// Already stopped
	if (!bPlaying)
	{
		return;
	}

	if (bPlaying.Set(false))
	{
		OnPlayStop();
	}
}

void particle_system_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	particle_system_component* ParticleSystemComponent = (particle_system_component*)InThis;
	Collector.AddReferencedObject(ParticleSystemComponent->ParticleSystemProxy, ParticleSystemComponent);
#if WITH_EDITOR
	Collector.AddReferencedObject(ParticleSystemComponent->SelectedCorrespondingActor, ParticleSystemComponent);
#endif //WITH_EDITOR
}

void particle_system_component::UpdateTransform(/*const*/ float DeltaTime)
{
	if (ParticleSystemProxy)
	{
		ParticleSystemProxy->SetActorTransform(UE::SceneGraphAPI::GetRenderGlobalFTransform(GetEntityChecked()));
	}
}

UNiagaraSystem* particle_system_component::GetNiagaraSystemFromAsset() const
{
	return ParticleSystem.Get().IsInitialized() ? ParticleSystem.Get()->Get<UNiagaraSystem>() : nullptr;
}

UNiagaraComponent* particle_system_component::GetProxyNiagaraComponent() const
{
	return ParticleSystemProxy ? ParticleSystemProxy->GetNiagaraComponent() : nullptr;
}

void particle_system_component::SetWantsImplementation(bool bWants)
{
	bWantsImplementation = bWants;
	UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &bWantsImplementation);
}

#if WITH_EDITOR
void particle_system_component::SetHiddenInEditor(bool bHidden)
{
	if (ParticleSystemProxy)
	{
		ParticleSystemProxy->SetIsTemporarilyHiddenInEditor(bHidden);
	}
}

void particle_system_component::ResetInLevel()
{
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->ReinitializeSystem();
	}
}
#endif

UNiagaraComponent* particle_system_component::GetDebugNiagaraComponent() const
{
	return GetProxyNiagaraComponent();
}

#if WITH_EDITOR
void particle_system_component::SetEnabled(const bool bEnabled)
{
	if (bEnabled)
	{
		Enable();
	}
	else
	{
		Disable();
	}
}

void particle_system_component::SetAutoPlay(const bool bAutoPlay)
{
	AutoPlay.Set(bAutoPlay, this);
	UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &AutoPlay);
}

void particle_system_component::SetAutoPlayInEditor(const bool bAutoPlayInEditor)
{
	AutoPlayInEditor.Init(bAutoPlayInEditor, this);
}
#endif // WITH_EDITOR

void particle_system_component::ConditionallyMarkPropertyDirty(FName PropertyName, bool bMarkDirty)
{
	if (bMarkDirty)
	{
		if (const FProperty* Property = GetClass()->FindPropertyByName(PropertyName))
		{
			MARK_PROPERTY_DIRTY(this, Property);
		}
	}
}

void particle_system_component::SetVariableBool(const verse::string& PropertyNameString, bool Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetVariableBool(PropertyName, Value);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableInt32(const verse::string& PropertyNameString, int64 Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetVariableInt(PropertyName, int32(Value));		//-TODO: LWC-Trunc
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableFloat(const verse::string& PropertyNameString, double Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetFloatParameter(PropertyName, float(Value));		//-TODO: LWC-Trunc
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableVec2(const verse::string& PropertyNameString, const verse::vector2& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetVariableVec2(PropertyName, verse::SpatialMath::ToFVector2D(Value));		//-TODO: LWC-Trunc
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableVec3(const verse::string& PropertyNameString, const FVVector3& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetVariableVec3(PropertyName, VerseSpatialMath::ToFVector(Value));		//-TODO: LWC-Trunc
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariablePosition(const verse::string& PropertyNameString, const FVVector3& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetVariablePosition(PropertyName, VerseSpatialMath::ToFVector(Value));		//-TODO: LWC-Trunc
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableColor(const verse::string& PropertyNameString, const verse::color& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		NiagaraComponent->SetVariableLinearColor(PropertyName, verse::Colors::ToFLinearColor(Value));
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableMaterial(const verse::string& PropertyNameString, const TOptional<TNonNullPtr<material>>& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		material* VerseMaterial = Value.IsSet() ? Value.GetValue().Get() : nullptr;
		NiagaraComponent->SetVariableMaterial(PropertyName, VerseMaterial ? VerseMaterial->GetMaterialInterface() : nullptr);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableTexture(const verse::string& PropertyNameString, const TOptional<TNonNullPtr<texture>>& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		texture* VerseTexture = Value.IsSet() ? Value.GetValue().Get() : nullptr;
		NiagaraComponent->SetVariableTexture(PropertyName, VerseTexture ? VerseTexture->Get<UTexture>() : nullptr);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableEntity(const verse::string& PropertyNameString, const TOptional<TNonNullPtr<entity>>& Value, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		entity* VerseEntity = Value.IsSet() ? Value.GetValue().Get() : nullptr;
		NiagaraComponent->SetVariableObject(PropertyName, VerseEntity);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayBool(const verse::string& PropertyNameString, const TArray<bool>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayBool(NiagaraComponent, PropertyName, ValueArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayInt32(const verse::string& PropertyNameString, const TArray<int64>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayInt32(NiagaraComponent, PropertyName, ValueArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayFloat(const verse::string& PropertyNameString, const TArray<double>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayFloat(NiagaraComponent, PropertyName, ValueArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayVec2(const verse::string& PropertyNameString, const TArray<verse::vector2>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		TArray<FVector2f> TempArray;
		TempArray.SetNumUninitialized(ValueArray.Num());
		for (int32 i = 0; i < TempArray.Num(); ++i)
		{
			TempArray[i] = FVector2f(verse::SpatialMath::ToFVector2D(ValueArray[i]));
		}
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector2D(NiagaraComponent, PropertyName, TempArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayVec3(const verse::string& PropertyNameString, const TArray<FVVector3>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		TArray<FVector3f> TempArray;
		TempArray.SetNumUninitialized(ValueArray.Num());
		for (int32 i = 0; i < TempArray.Num(); ++i)
		{
			TempArray[i] = FVector3f(VerseSpatialMath::ToFVector(ValueArray[i]));
		}
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayVector(NiagaraComponent, PropertyName, TempArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayPosition(const verse::string& PropertyNameString, const TArray<FVVector3>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		TArray<FVector> TempArray;
		TempArray.SetNumUninitialized(ValueArray.Num());
		for (int32 i = 0; i < TempArray.Num(); ++i)
		{
			TempArray[i] = VerseSpatialMath::ToFVector(ValueArray[i]);
		}
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayPosition(NiagaraComponent, PropertyName, TempArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::SetVariableArrayColor(const verse::string& PropertyNameString, const TArray<verse::color>& ValueArray, bool bMarkDirty)
{
	const FName PropertyName(PropertyNameString);
	ConditionallyMarkPropertyDirty(PropertyName, bMarkDirty);
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		TArray<FLinearColor> TempArray;
		TempArray.SetNumUninitialized(ValueArray.Num());
		for (int32 i = 0; i < TempArray.Num(); ++i)
		{
			TempArray[i] = verse::Colors::ToFLinearColor(ValueArray[i]);
		}
		UNiagaraDataInterfaceArrayFunctionLibrary::SetNiagaraArrayColor(NiagaraComponent, PropertyName, TempArray);
	}
	
	VariableChangedEvent.Broadcast(this, PropertyNameString);
}

void particle_system_component::OnPropertyChangedFromVerse(verse::string const& PropertyName)
{
	if (const FProperty* Property = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName))))
	{
		MARK_PROPERTY_DIRTY(this, Property);
		OnPropertyChanged(Property);
		
		VariableChangedEvent.Broadcast(this, PropertyName);
	}
}

void particle_system_component::OnPropertyChanged(const FProperty* Property)
{
	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		particle_system_component_private::SetParameterFromProperty(NiagaraComponent, this, Property);
	}
	RebindMaterialPaths();

	if (material::IsRootObjectReplicationEnabled() && UE::Net::EntityReplicationUtil::IsServerWorld(Entity) && IsSimulating())
	{
		UpdateMaterialReplicationLink(Property);
	}
}

void particle_system_component::OnRep_Enabled()
{
	if (PredictedPlayback.IsActive())
	{
		PredictedPlayback.MarkDirty();
		return;
	}

	if ( UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent() )
	{
		if (Enabled.Get() == false)
		{
			NiagaraComponent->DeactivateImmediate();
		}
		else if (bPlaying)
		{
			NiagaraComponent->Activate(true);
		}
	}
}

void particle_system_component::OnRep_StartCounter()
{
	if (!IsInScene().IsSet())
	{
		return;
	}
	if (PredictedPlayback.IsActive())
	{
		PredictedPlayback.OnStartCounterReplicated();
		return;
	}

	const FPredictedBool::EPredictionState Prediction = bPlaying.OnServerValueChanged(StartCounter.Get());
	if (VersePredicts().IsClientObject(this) && FPredictedBool::IsCorrect(Prediction))
	{
		return;
	}

	OnPlayStop();
}

void particle_system_component::OnPlayStop()
{
	if (!VersePredicts().IsClientObject(this))
	{
		StartCounter = bPlaying.GetEpoch();
		UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &StartCounter);
	}

	if (bPlaying)
	{
		if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
		{
			NiagaraComponent->Activate(true);
		}
		UE::SceneGraphPlayback::OnPlaybackDecision().Broadcast(*this, UE::SceneGraphPlayback::EPlaybackDecision::Start);
		PlayEvent.Broadcast(this);
	}
	else
	{
		if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
		{
			NiagaraComponent->Deactivate();
		}
		UE::SceneGraphPlayback::OnPlaybackDecision().Broadcast(*this, UE::SceneGraphPlayback::EPlaybackDecision::Stop);
		StopEvent.Broadcast(this);
	}

	OnIsEnabledChanged().Broadcast(Enabled.Get() && bPlaying);
}

void particle_system_component::PresentPlayback(const UE::SceneGraphPlayback::EPlaybackDecision Decision)
{
	using UE::SceneGraphPlayback::EPlaybackDecision;

	if (Decision == EPlaybackDecision::Silent)
	{
		return;
	}
	const bool bStart = Decision == EPlaybackDecision::Start;

	if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
	{
		if (bStart)
		{
			NiagaraComponent->Activate(true);
		}
		else
		{
			/** A stop and a fade both let the particles already emitted finish. */
			NiagaraComponent->Deactivate();
		}
	}

	(bStart ? PlayEvent : StopEvent).Broadcast(this);
	OnIsEnabledChanged().Broadcast(bStart);
}

bool particle_system_component::IsPlaybackLooping() const
{
	if (LoopsInternal.Get())
	{
		return true;
	}
	if (GetWorld() != nullptr && GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return false;
	}
	// A published class may lack LoopsInternal even though its loaded Niagara system has no known end.
	const UNiagaraSystem* System = GetNiagaraSystemFromAsset();
	return System != nullptr && System->GetPlaybackType() != ENiagaraSystemPlaybackType::OneShot;
}

double particle_system_component::EstimateOneShotDuration()
{
	constexpr double DefaultDurationSeconds = 1.0;
	if (GetWorld() != nullptr && GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return DefaultDurationSeconds;
	}
	const UNiagaraSystem* System = GetNiagaraSystemFromAsset();
	if (System == nullptr)
	{
		return DefaultDurationSeconds;
	}

	const FNiagaraSystemStateData& StateData = System->GetSystemStateData();
	const int32 NumLoops = StateData.LoopBehavior == ENiagaraLoopBehavior::Multiple ? FMath::Max(StateData.LoopCount, 1) : 1;
	const double Length = static_cast<double>(StateData.LoopDuration.Max) * NumLoops;
	return Length > 0.0 ? Length : DefaultDurationSeconds;
}
}

//------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------

FName AParticleSystemProxyActor::ParticleSystemComponentName(TEXT("NiagaraComponent"));

AParticleSystemProxyActor::AParticleSystemProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	NiagaraComponent = CreateDefaultSubobject<UNiagaraComponent>(ParticleSystemComponentName);
	NiagaraComponent->bAutoActivate = false;
	RootComponent = NiagaraComponent;
}

#if WITH_EDITOR

bool AParticleSystemProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle AParticleSystemProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

#endif // WITH_EDITOR
