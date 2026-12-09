// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderSettings/RenderSettingsVolumeComponent.h"

#include "Entity.h"
#include "Logging/MessageLog.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "TransformEntityComponent.h"
#include "MeshEntityComponent.h"
#include "Components/PostProcessComponent.h"
#include "VolumeBoundsMesh.h"
#include "Physics/VerseRigidBody.h"

#include "SceneGraph.RenderSettings.render_settings_volume_component.gen.ipp"

#define LOCTEXT_NAMESPACE "render_settings_volume_component"

DEFINE_LOG_CATEGORY_STATIC(LogRenderSettingsComponent, Log, All);

namespace verse 
{
	RENDER_SETTINGS_VOLUME_COMPONENT_IMPL();

	// Implement component interface
	void render_settings_volume_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		checkf(TransformComponent.IsValid(), TEXT("This component is expecting a transform_component"));
	}

	void render_settings_volume_component::OnUninitializingInternal()
	{
		TransformComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void render_settings_volume_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		// Consumes the finalized entity transform right after the TransformComputation graph
		FUpdateDependencies Deps;
		Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
		UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, (TUObjectExecuteFn)&ThisClass::UpdateTransform, Deps);

		UpdateAllProperties();
	}

	void render_settings_volume_component::OnRemovingFromSceneInternal()
	{
		if (UpdateTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

		if (PostProcessComponent)
		{
			if (PostProcessComponent->GetOwner())
			{
				GetWorldChecked()->DestroyActor(PostProcessComponent->GetOwner());
			}
			PostProcessComponent = nullptr;
		}

		Super::OnRemovingFromSceneInternal();
	}

	// Implement enableable interface
	void render_settings_volume_component::Enable()
	{
		_IsEnabled = true;
		UpdateEnabled();
	}

	void render_settings_volume_component::Disable()
	{
		_IsEnabled = false;
		UpdateEnabled();
	}

	TOptional<EVerseTrue> render_settings_volume_component::IsEnabled()
	{
		return (_IsEnabled.Get() && IsInScene()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
	}

	void render_settings_volume_component::UpdateEnabled()
	{
		if (PostProcessComponent)
		{
			PostProcessComponent->bEnabled = _IsEnabled.Get();
		}
	}

	UPostProcessComponent* render_settings_volume_component::SpawnPostProcessActor(TNotNull<UWorld*> World)
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transitional)
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
		SpawnParameters.bTemporaryEditorActor = true;
#endif // WITH_EDITOR

		AActor* Actor = Cast<AActor>(World->SpawnActor(AActor::StaticClass(), nullptr, SpawnParameters));
		check(Actor);
		UPostProcessComponent* NewPostProcessComponent = Cast<UPostProcessComponent>(Actor->AddComponentByClass(UPostProcessComponent::StaticClass(), false, FTransform::Identity, false));
		check(NewPostProcessComponent);
#if WITH_EDITOR
		FString EntityName = Entity.Get()->GetName();
		FString PPCName = FString::Printf(TEXT("SG_%s"), *EntityName);
		NewPostProcessComponent->Rename(*PPCName); // For debugging convenience
#endif // WITH_EDITOR
		return NewPostProcessComponent;
	}

	FPostProcessSettings* render_settings_volume_component::GetPostProcessSettings()
	{
		if(!PostProcessComponent)
		{
			UWorld* World = GetWorld();
			if (World)
			{
				PostProcessComponent = SpawnPostProcessActor(World);
				UpdateAllProperties();
			}
		}
		check(PostProcessComponent);

		return &PostProcessComponent->Settings;
	}

	// Public properties

	/* Priority */
	FVerseRational render_settings_volume_component::GetPriority(Eaccessor) { return _Priority.Get(); } 
	void render_settings_volume_component::SetPriority(Eaccessor, FVerseRational InValue)
	{
		_Priority.Set(InValue, this); 
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdatePriority(Settings, _Priority.Get()); }); 
	} 
	void render_settings_volume_component::OnRep__Priority()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdatePriority(Settings, _Priority.Get()); });
	
	} 

	/* BlendRadius */
	double render_settings_volume_component::GetBlendRadius(Eaccessor) { return _BlendRadius.Get(); } 
	void render_settings_volume_component::SetBlendRadius(Eaccessor, double InValue)
	{
		_BlendRadius.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateBlendRadius(Settings, _BlendRadius.Get()); });
	} 
	void render_settings_volume_component::OnRep__BlendRadius()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateBlendRadius(Settings, _BlendRadius.Get()); });
	} 
	
	/* BlendWeight */
	double render_settings_volume_component::GetBlendWeight(Eaccessor) { return _BlendWeight.Get(); } 
	void render_settings_volume_component::SetBlendWeight(Eaccessor, double InValue)
	{
		_BlendWeight.Set(InValue, this);
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateBlendWeight(Settings, _BlendWeight.Get()); });
	} 
	void render_settings_volume_component::OnRep__BlendWeight()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings) { UpdateBlendWeight(Settings, _BlendWeight.Get()); });
	}


	void render_settings_volume_component::UpdateAllProperties()
	{
		AccessPostProcessSettings([this](FPostProcessSettings& Settings)
			{
				UpdatePriority(Settings, _Priority.Get());
				UpdateBlendRadius(Settings, _BlendRadius.Get());
				UpdateBlendWeight(Settings, _BlendWeight.Get());
			});

		UpdateTransform(0);
		UpdateBounds();
		UpdateEnabled();
	}

	void render_settings_volume_component::UpdateTransform(float DeltaTime)
	{
		if (PostProcessComponent)
			PostProcessComponent->GetOwner()->SetActorTransform(TransformComponent->GetGlobalFTransform());
	}

	void render_settings_volume_component::UpdatePriority(FPostProcessSettings& Settings, FVerseRational const& InValue)
	{
		double PriorityFP64 = static_cast<double>(InValue.Numerator) / InValue.Denominator;
		if (PostProcessComponent)
		{
			PostProcessComponent->Priority = static_cast<float>(PriorityFP64);
			RefreshPPVOrder();
		}
	}

	void render_settings_volume_component::UpdateBlendRadius(FPostProcessSettings& Settings, double const& InValue)
	{
		if (PostProcessComponent)
			PostProcessComponent->BlendRadius = static_cast<float>(InValue);
	}

	void render_settings_volume_component::UpdateBlendWeight(FPostProcessSettings& Settings, double const& InValue)
	{
		if (PostProcessComponent)
			PostProcessComponent->BlendWeight = static_cast<float>(InValue);
	}

	void render_settings_volume_component::UpdateBounds()
	{
		if (PostProcessComponent)
		{
			// TODO: if the mesh_component is removed, added, or replaced, the bounds are not updated.
			// FWIW, the same problem applies to transform_component pretty much everywhere

			mesh_component* MeshComponent = Entity->GetComponentByType<mesh_component>();
			bool bUnbound = MeshComponent == nullptr;

			PostProcessComponent->bUnbound = bUnbound;

			if (PostProcessComponent->bUnbound)
			{
				PostProcessComponent->VolumeBoundsMesh = nullptr;
			}
			else
			{
				PostProcessComponent->VolumeBoundsMesh = MakePimpl<FVolumeBoundsMesh>();
				PostProcessComponent->VolumeBoundsMesh->PhysicsObjectsAccessor = [BoundsMeshComponent = TWeakObjectPtr<mesh_component>(MeshComponent)]() -> TArray<Chaos::FPhysicsObject*>
					{
						mesh_component* MeshBounds = BoundsMeshComponent.Get();
						if (MeshBounds)
						{
							FVerseRigidBody* RigidBody = MeshBounds->GetVerseRigidBody();
							if (RigidBody)
							{
								return RigidBody->GetAllPhysicsObjects();
							}
						}
						return {};
					};
			}

			RefreshPPVOrder();
		}
	}

	void render_settings_volume_component::RefreshPPVOrder()
	{
		// World maintains a sorted list of PPVs. Re-insert to resort.
		// Remove this when UWorld handles this internally
		UWorld* World = PostProcessComponent->GetWorld();
		World->RemovePostProcessVolume(PostProcessComponent);
		World->AddPostProcessVolume(PostProcessComponent);
	}
} // namespace verse

#undef LOCTEXT_NAMESPACE
