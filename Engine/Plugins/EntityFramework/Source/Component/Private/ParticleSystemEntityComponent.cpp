// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParticleSystemEntityComponent.h"

#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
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
#include "SceneGraph.particle_system_component.gen.ipp"

#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "NiagaraSceneComponentUtils.h"
#include "NiagaraSceneComponentSocketUtils.h"
#include "MeshEntityComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ParticleSystemEntityComponent)

namespace verse
{
class FNiagaraEntitySceneComponentSocketUtils final : public FNiagaraSceneComponentSocketUtils
{
public:
	explicit FNiagaraEntitySceneComponentSocketUtils(TWeakObjectPtr<UObject> InWeakOwnerComponent)
		: FNiagaraSceneComponentSocketUtils(InWeakOwnerComponent)
	{
	}

	virtual FTransform GetLocalToWorldTransform() const override
	{
		component* ResolvedComponent = Cast<component>(WeakResolvedObject.Get());
		ResolvedComponent = ResolvedComponent ? ResolvedComponent : Cast<component>(WeakOwnerComponent.Get());

		if (ResolvedComponent)
		{
			if (entity* Entity = ResolvedComponent->GetEntity())
			{
				if (transform_component* TransformComponent = Entity->GetComponentByType<transform_component>())
				{
					return TransformComponent->GetGlobalFTransform();
				}
			}
		}

		return FTransform::Identity;
	}

	virtual UObject* ResolveAttachParentInternal() const override
	{
		//-TODO: SG components tag support?
		UClass* AttachComponentClass = WeakAttachComponentClass.Get();
		component* AttachComponent = Cast<component>(WeakOwnerComponent.Get());
		if (AttachComponentClass && AttachComponent)
		{
			if (entity* Entity = AttachComponent->GetEntity())
			{
				return Entity->GetComponentByType(AttachComponentClass);
			}
		}
		return nullptr;
	}

	virtual UObject* ResolveSourceInternal() const override
	{
		UObject* ResolvedObject = nullptr;
		//-TODO: It's not clear what we should look for in SG world?
		//UObject* ResolvedObject = SourceActor.Get();
		//if (ResolvedObject)
		//{
		//	if (entity* AsEntity = Cast<entity>(ResolvedObject))
		//	{
		//		ResolvedObject = AsActor->GetRootComponent();
		//	}
		//}
		//if (!ResolvedObject)
		{
			ResolvedObject = SourceAsset.Get();
		}
		return ResolvedObject;
	}

	virtual bool CacheSocketNamesInternal(UObject* ResolvedObject) override
	{
		if (mesh_component* MeshComponent = Cast<mesh_component>(ResolvedObject))
		{
			if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
			{
				CacheSocketNamesStaticMesh(StaticMesh);
				return true;
			}
			if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(MeshComponent->GetUEAsset()))
			{
				CacheSocketNamesSkeletalMesh(SkeletalMesh);
				return true;
			}
		}
		return false;
	}

	virtual bool GetSocketTransformsInternal(UObject* ResolvedObject, TArray<FTransform3f>& OutSocketTransforms, TOptional<TConstArrayView<int32>> SocketIndices) const override
	{
		if (mesh_component* MeshComponent = Cast<mesh_component>(ResolvedObject))
		{
			if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
			{
				GetSocketTransformsStaticMesh(StaticMesh, OutSocketTransforms, SocketIndices);
				return true;
			}
			if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(MeshComponent->GetUEAsset()))
			{
				GetSocketTransformsSkeletalMesh(SkeletalMesh, OutSocketTransforms, SocketIndices);
				return true;
			}
		}

		return false;
	}
};

class FNiagaraEntitySceneComponentUtils final : public INiagaraSceneComponentUtils
{
public:
	explicit FNiagaraEntitySceneComponentUtils(particle_system_component* OwnerComponent)
		: WeakOwnerComponent(OwnerComponent)
	{
	}

	virtual UObject* GetOwner() const override
	{
		return WeakOwnerComponent.Get();
	}

	virtual UClass* FindPropertyInterface(UObject* SourceObject, FName InterfaceFullPath) const override
	{
		UVerseClass* SourceClass = SourceObject ? Cast<UVerseClass>(SourceObject->GetClass()) : nullptr;
		if (SourceClass && SourceClass->Interfaces.Num() > 0)
		{
			FNameBuilder InterfaceFullPathString;
			InterfaceFullPath.ToString(InterfaceFullPathString);
			for (const FImplementedInterface& Interface : SourceClass->Interfaces)
			{
				UVerseClass* InterfaceClass = Cast<UVerseClass>(Interface.Class);
				if (InterfaceClass == nullptr)
				{
					continue;
				}

				FString Path = Verse::Names::Private::UnmangleCasedName(InterfaceClass->MangledPackageVersePath);
				Path.AppendChar('/');
				Path.Append(InterfaceClass->PackageRelativeVersePath);
				if (InterfaceFullPathString.ToString() == Path)
				{
					return InterfaceClass;
				}
			}
		}

		return nullptr;
	}

	virtual void ResolveStaticMesh(bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const override
	{
		particle_system_component* OwnerComponent = WeakOwnerComponent.Get();
		entity* Entity = OwnerComponent ? OwnerComponent->GetEntity() : nullptr;
		if (Entity)
		{
			if (mesh_component* MeshComponent = FindMeshComponent(Entity, bRecurseParents))
			{
				OutComponent = MeshComponent;
				OutStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
			}
		}
	}

	virtual void ResolveStaticMesh(UObject* ObjectFrom, bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const override
	{
		if (entity* Entity = Cast<entity>(ObjectFrom))
		{
			if (mesh_component* MeshComponent = FindMeshComponent(Entity, bRecurseParents))
			{
				OutComponent = MeshComponent;
				OutStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
			}
		}
		else if (mesh_component* MeshComponent = Cast<mesh_component>(ObjectFrom))
		{
			OutComponent = MeshComponent;
			OutStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
		}
		else
		{
			OutComponent = nullptr;
			OutStaticMesh = Cast<UStaticMesh>(ObjectFrom);
		}
	}

	virtual bool GetStaticMeshTransforms(UObject* Component, FTransform& OutComponentTransform, TArray<FTransform>& OutInstanceTransforms) const override
	{
		mesh_component* MeshComponent = Cast<mesh_component>(Component);
		if (!MeshComponent)
		{
			return false;
		}

		entity* Entity = MeshComponent->GetEntity();
		transform_component* TransformComponent = Entity ? Entity->GetComponentByType<transform_component>() : nullptr;
		if (!TransformComponent)
		{
			return false;
		}

		OutComponentTransform = TransformComponent->GetLocalFTransform();
		OutInstanceTransforms.Empty();

		return true;
	}

	virtual FColorVertexBuffer* GetStaticMeshOverrideColors(UObject* Component, int32 LODIndex) const override
	{
		return nullptr;
	}

	virtual FPrimitiveComponentId GetPrimitiveSceneId(UObject* Component) const override
	{
		return FPrimitiveComponentId();
	}

	virtual FVector GetPhysicsLinearVelocity(UObject* Component) const override
	{
		return FVector::ZeroVector;
	}

	mesh_component* FindMeshComponent(entity* Entity, bool bRecurseParents) const
	{
		while (Entity)
		{
			if (mesh_component* MeshComponent = Entity->GetComponentByType<mesh_component>())
			{
				return MeshComponent;
			}

			Entity = bRecurseParents && Entity->GetParent().IsSet() ? Entity->GetParent().GetValue().Get() : nullptr;
		}

		return nullptr;
	}

	virtual FNiagaraSceneComponentSocketUtils* CreateSocketUtils() const override
	{
		return new FNiagaraEntitySceneComponentSocketUtils(WeakOwnerComponent);
	}

	TWeakObjectPtr<particle_system_component> WeakOwnerComponent;
};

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

void particle_system_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
	checkf(TransformComponent.IsValid(), TEXT("This particle system component is expecting a transform component"));
}

void particle_system_component::OnUninitializingInternal()
{
	TransformComponent.Reset();

	Super::OnUninitializingInternal();
}

void particle_system_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();

	// Consumes the finalized entity transform right after the TransformComputation graph
	FUpdateDependencies Deps;
	Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
	UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, &particle_system_component::UpdateTransform, Deps);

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
			ParticleSystemProxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
		#if WITH_EDITOR
			ParticleSystemProxy->SelectionEntity = Entity;
		#endif
		}

		if ( UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent() )
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			NiagaraComponent->SetCreateSceneComponentUtilsFunction([Owner=this]() { return new FNiagaraEntitySceneComponentUtils(Owner); });
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			NiagaraComponent->SetAsset(GetNiagaraSystemFromAsset());
			particle_system_component_private::SetParametersFromVerseProperties(NiagaraComponent, this);
			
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
		
			if (GetWorldChecked()->IsGameWorld())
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
	if (UpdateTransformConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(UpdateTransformConnector);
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

	if (AutoPlay.Get())
	{
		Play();
	}

	OnRep_Enabled();
}

void particle_system_component::Disable()
{
	if (Enabled.Get() == false)
	{
		return;
	}

	Enabled.Set(false, this);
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

	bPlaying = true;
	OnPlayStop();
}

void particle_system_component::Stop()
{
	// Already stopped
	if (!bPlaying)
	{
		return;
	}

	bPlaying = false;
	OnPlayStop();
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
		ParticleSystemProxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
	}
}

UNiagaraSystem* particle_system_component::GetNiagaraSystemFromAsset()
{
	return ParticleSystem.Get()->Get<UNiagaraSystem>();
}

UNiagaraComponent* particle_system_component::GetProxyNiagaraComponent() const
{
	return ParticleSystemProxy ? ParticleSystemProxy->GetNiagaraComponent() : nullptr;
}

void particle_system_component::SetWantsImplementation(bool bWants)
{
	bWantsImplementation = bWants;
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

	if (material::IsRootObjectReplicationEnabled() && UE::Net::EntityReplicationUtil::IsServerWorld(Entity) && IsSimulating())
	{
		UpdateMaterialReplicationLink(Property);
	}
}

void particle_system_component::OnRep_Enabled()
{
	if ( UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent() )
	{
		if (Enabled.Get() == false)
		{
			NiagaraComponent->DeactivateImmediate();
		}
		else if (Enabled.Get() == true)
		{
			NiagaraComponent->Activate(true);
		}
	}
}

void particle_system_component::OnRep_StartCounter()
{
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
	}

	if (bPlaying)
	{
		if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
		{
			NiagaraComponent->Activate(true);
		}
		PlayEvent.Broadcast(this);
	}
	else
	{
		if (UNiagaraComponent* NiagaraComponent = GetProxyNiagaraComponent())
		{
			NiagaraComponent->Deactivate();
		}
		StopEvent.Broadcast(this);
	}

	OnIsEnabledChanged().Broadcast(Enabled.Get() && bPlaying);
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
