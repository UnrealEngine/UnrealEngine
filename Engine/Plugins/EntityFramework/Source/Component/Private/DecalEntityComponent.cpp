// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DecalEntityComponent.h"

#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "AutoRTFM.h"
#include "Colors/VerseColor.h"
#include "Components/DecalComponent.h"
#include "Engine/DecalActor.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TransformEntityComponent.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.decal_component.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DecalEntityComponent)

namespace verse 
{
	DECAL_COMPONENT_IMPL();

	void decal_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		checkf(TransformComponent.IsValid(), TEXT("This decal component is expecting a transform component"));
	}

	void decal_component::OnUninitializingInternal()
	{
		TransformComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void decal_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		// Consumes the finalized entity transform right after the TransformComputation graph
		FUpdateDependencies Deps;
		Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
		UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, &ThisClass::UpdateTransform, Deps);

		if (GetWorldChecked()->GetNetMode() != NM_DedicatedServer)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transitional)
		#if WITH_EDITOR
			SpawnParameters.bHideFromSceneOutliner = true;
		#endif // WITH_EDITOR

			// Spawn actor, set asset and parameters
			DecalProxyActor = Cast<ADecalProxyActor>(GetWorldChecked()->SpawnActor(ADecalProxyActor::StaticClass(), nullptr, SpawnParameters));
			if (DecalProxyActor)
			{
				UDecalComponent* DecalComponent = DecalProxyActor->GetDecalComponent();
				if (DecalComponent)
				{
					// This will precache PSOs and mark render state dirty.  Do we want this to happen here?
					// am I on the server? client?
					// Also GetMaterialInterface just made me a MID...this isn't what I want...
					DecalComponent->DecalSize = FVector(100.0, 100.0, 100.0);

					UMaterialInterface* DecalMaterial = Material->GetMaterialInterface();

					if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(DecalMaterial))
					{
						// Set Parameters on the material.
						UVerseClass* CurrentClass = Cast<UVerseClass>(GetClass());
						while (CurrentClass != nullptr && !CurrentClass->IsNativeBound())
						{
							for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
							{
								FProperty* Prop = *It;
								if (Prop && (Prop->GetPropertyFlags() & CPF_Net))
								{
									// If the name wasn't mangled it didn't come from Verse
									//-OPT: We should avoid strings and use FNameBuilder instead, this should tricky into the Verse side also
									bool bWasUnmangled = false;
									FString UnmangledName = Verse::Names::Private::UnmangleCasedName(Prop->GetFName(), &bWasUnmangled);
									if (!bWasUnmangled)
									{
										continue;
									}

									if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Prop))
									{
										const double Value = DoubleProperty->GetPropertyValue_InContainer(this);
										MID->SetScalarParameterValue(FName(UnmangledName), Value);
									}
									else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Prop))
									{
										if (StructProperty->Struct->GetFName() != StaticStruct<verse::color>()->GetFName())
										{
											continue;
										}

										if (const verse::color* ColorValue = StructProperty->ContainerPtrToValuePtr<verse::color>(this))
										{
											const FName ParameterName(UnmangledName);
											FLinearColor LinearColor = verse::Colors::ToFLinearColor(*ColorValue);
											verse::MaterialReflection::ConditionallySetColorAlphaFromMaterial(MID, verse::MaterialReflection::ShouldPreserveColorAlpha(Prop), ParameterName, LinearColor);
											MID->SetVectorParameterValue(ParameterName, LinearColor);
										}
									}
								}
							}

							CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
						}
					}
					DecalComponent->SetDecalMaterial(DecalMaterial);
				}

				DecalProxyActor->SetActorTransform(UE::SceneGraphAPI::GetRenderGlobalFTransform(GetEntityChecked()));
			#if WITH_EDITOR
				DecalProxyActor->SelectionEntity = Entity;
			#endif // WITH_EDITOR
			}
		}
	}

	void decal_component::OnRemovingFromSceneInternal()
	{
		if (UpdateTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

		if (DecalProxyActor)
		{
			// Removal can run closed inside a Verse transaction, and destroying an actor notifies editor listeners that cannot run there.
			// The destroy then waits for the commit, and runs right away from open code.
			TWeakObjectPtr<ADecalProxyActor> WeakProxy = DecalProxyActor.Get();
			UE_AUTORTFM_ONCOMMIT(WeakProxy)
			{
				if (ADecalProxyActor* Proxy = WeakProxy.Get())
				{
					Proxy->Destroy();
				}
			};
			DecalProxyActor = nullptr;
		}

		Super::OnRemovingFromSceneInternal();
	}

	void decal_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		decal_component* DecalComponent = (decal_component*)InThis;
		Collector.AddReferencedObject(DecalComponent->DecalProxyActor, DecalComponent);
	}

	void decal_component::UpdateTransform(float DeltaTime)
	{
		if (DecalProxyActor)
		{
			DecalProxyActor->SetActorTransform(UE::SceneGraphAPI::GetRenderGlobalFTransform(GetEntityChecked()));
		}
	}

#if WITH_EDITOR

	const UDecalComponent* decal_component::GetProxyDecalComponent() const
	{
		if (DecalProxyActor)
		{
			return DecalProxyActor->GetDecalComponent();
		}

		return nullptr;
	}

	FSoftObjectPath decal_component::GetDecalAssetName() const
	{
		return Material->GetSoftObjectPath();
	}

	void decal_component::SetRenderAsSelected(bool bSelected)
	{
		if (DecalProxyActor)
		{
			DecalProxyActor->bRenderSelected = bSelected;
			DecalProxyActor->PushSelectionToProxies();
			DecalProxyActor->MarkComponentsRenderStateDirty();
		}
	}

#endif // WITH_EDITOR

	void decal_component::OnPropertyChangedFromVerse(verse::string const& PropertyName)
	{
		Material->OnPropertyChangedFromVerse(PropertyName);
		if (DecalProxyActor)
		{
			UDecalComponent* DecalComponent = DecalProxyActor->GetDecalComponent();
			if (DecalComponent)
			{
				DecalComponent->MarkRenderStateDirty();
			}
		}
	}

} // verse

//------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------

ADecalProxyActor::ADecalProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	const FName DecalComponentName(TEXT("DecalComponent"));
	DecalComponent = CreateDefaultSubobject<UDecalComponent>(DecalComponentName);
	RootComponent = DecalComponent;
}

#if WITH_EDITOR
bool ADecalProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle ADecalProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

#endif // WITH_EDITOR
