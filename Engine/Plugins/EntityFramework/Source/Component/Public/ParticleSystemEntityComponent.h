// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Assets/AssetTypes.h"
#include "Component.h"
#include "IForwardsSelectionToTypedElement.h"
#include "PlaybackPresentation.h"
#include "GameFramework/Actor.h"
#include "UpdateConnector.h"
#include "VersePredicts.h"

#include "Colors/VerseColor.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "SpatialMath/Vector3.h"

#include "SceneGraph.particle_system_component.gen.h"

#include "ParticleSystemEntityComponent.generated.h"

#define UE_API COMPONENT_API

class UNiagaraComponent;
class AParticleSystemProxyActor;
class UNiagaraSystem;

namespace verse
{
class FNiagaraEntitySceneComponentUtils;

class transform_component;
class particle_system;

class material;
class texture;

/**
 * When the server runs Cadence, Play and Stop go through PredictedPlayback using PlayingInternal and StartCountInternal;
 * otherwise bPlaying and StartCounter drive OnPlayStop.
 */
class particle_system_component : public component
{
	PARTICLE_SYSTEM_COMPONENT_DEF();

public:
	COMPONENT_API virtual void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override;

	// Begin: component interface
	COMPONENT_API virtual void OnInitializedInternal() override;
	COMPONENT_API virtual void OnUninitializingInternal() override;
	COMPONENT_API virtual void OnAddedToSceneInternal() override;
	COMPONENT_API virtual void OnRemovingFromSceneInternal() override;
	COMPONENT_API virtual void OnBeginSimulation() override;
	COMPONENT_API virtual void OnEndSimulation() override;
	COMPONENT_API virtual void OnBeginSimulationInternal() override;
#if WITH_EDITOR
	COMPONENT_API virtual void SetRenderAsSelected(bool bSelected) override;
#endif
	// End: component interface

	// Begin: enabled interface
	COMPONENT_API void Enable();
	COMPONENT_API void Disable();
	COMPONENT_API TOptional<EVerseTrue> IsEnabled() const;
	// End: enabled interface

	// Begin: playable interface
	COMPONENT_API void Play();
	COMPONENT_API void Stop();
	// End: playable interface

	/** Sets whether this component should use the standalone implementation using the proxy actor */
	COMPONENT_API void SetWantsImplementation(bool bWants);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnIsEnabledChanged, bool)
	FOnIsEnabledChanged& OnIsEnabledChanged() { return IsEnabledChangedEvent; }

	COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

#if WITH_EDITOR
	verse::particle_system* GetParticleSystem() const { return ParticleSystem.Get(); }
#endif // WITH_EDITOR

#if WITH_EDITOR
public:
	COMPONENT_API virtual void SetHiddenInEditor(bool bHidden) override;

	COMPONENT_API void ResetInLevel();
#endif

	UE_DEPRECATED(5.6, "This function is only there for testing purposes and will be removed in the future.")
	COMPONENT_API UNiagaraComponent* GetDebugNiagaraComponent() const;

#if WITH_EDITOR
	bool GetAutoPlay() const { return AutoPlay.Get(); }
	bool GetAutoPlayInEditor() const { return AutoPlayInEditor.Get(); }
	COMPONENT_API void SetEnabled(bool bEnabled);
	COMPONENT_API void SetAutoPlay(bool bAutoPlay);
	COMPONENT_API void SetAutoPlayInEditor(bool bAutoPlayInEditor);
#endif // WITH_EDITOR

public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnParticleSystemComponentVariableChanged, particle_system_component*, const verse::string&);
	FOnParticleSystemComponentVariableChanged& OnVariableChanged() { return VariableChangedEvent; }

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnParticleSystemComponentPlay, particle_system_component*);
	FOnParticleSystemComponentPlay& OnPlay() { return PlayEvent; }

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnParticleSystemComponentStop, particle_system_component*);
	FOnParticleSystemComponentStop& OnStop() { return StopEvent; }

	UE::SceneGraphPlayback::FPredictedPlayback& GetPredictedPlayback() { return PredictedPlayback; }
	
private:
	friend class UE::SceneGraphPlayback::FPredictedPlayback;
	/** Called when transform is modified, to push transform to the proxy */
	void UpdateTransform(/*const*/ float DeltaTime);

	/** Get niagara system from ParticleSystemAsset */
	UNiagaraSystem* GetNiagaraSystemFromAsset() const;

	/** Gets niagara component from the proxy actor */
	UNiagaraComponent* GetProxyNiagaraComponent() const;

	void ConditionallyMarkPropertyDirty(FName PropertyName, bool bMarkDirty);

	COMPONENT_API void SetVariableBool(const verse::string& PropertyName, bool Value, bool bMarkDirty);
	COMPONENT_API void SetVariableInt32(const verse::string& PropertyName, int64 Value, bool bMarkDirty);
	COMPONENT_API void SetVariableFloat(const verse::string& PropertyName, double Value, bool bMarkDirty);
	COMPONENT_API void SetVariableVec2(const verse::string& PropertyName, const verse::vector2& Value, bool bMarkDirty);
	COMPONENT_API void SetVariableVec3(const verse::string& PropertyName, const FVVector3& Value, bool bMarkDirty);
	COMPONENT_API void SetVariablePosition(const verse::string& PropertyName, const FVVector3& Value, bool bMarkDirty);
	COMPONENT_API void SetVariableColor(const verse::string& PropertyName, const verse::color& Value, bool bMarkDirty);

	COMPONENT_API void SetVariableMaterial(const verse::string& PropertyName, const TOptional<TNonNullPtr<material>>& Value, bool bMarkDirty);
	COMPONENT_API void SetVariableTexture(const verse::string& PropertyName, const TOptional<TNonNullPtr<texture>>& Value, bool bMarkDirty);
	COMPONENT_API void SetVariableEntity(const verse::string& PropertyName, const TOptional<TNonNullPtr<entity>>& Value, bool bMarkDirty);

	COMPONENT_API void SetVariableArrayBool(const verse::string& PropertyName, const TArray<bool>& ValueArray, bool bMarkDirty);
	COMPONENT_API void SetVariableArrayInt32(const verse::string& PropertyName, const TArray<int64>& ValueArray, bool bMarkDirty);
	COMPONENT_API void SetVariableArrayFloat(const verse::string& PropertyName, const TArray<double>& ValueArray, bool bMarkDirty);
	COMPONENT_API void SetVariableArrayVec2(const verse::string& PropertyName, const TArray<verse::vector2>& ValueArray, bool bMarkDirty);
	COMPONENT_API void SetVariableArrayVec3(const verse::string& PropertyName, const TArray<FVVector3>& ValueArray, bool bMarkDirty);
	COMPONENT_API void SetVariableArrayPosition(const verse::string& PropertyName, const TArray<FVVector3>& ValueArray, bool bMarkDirty);
	COMPONENT_API void SetVariableArrayColor(const verse::string& PropertyName, const TArray<verse::color>& ValueArray, bool bMarkDirty);

	COMPONENT_API void OnPropertyChangedFromVerse(verse::string const& PropertyName);
	void OnPropertyChanged(const FProperty* Property);
	void UpdateMaterialReplicationLink(const FProperty* Property);

	// A client can apply a material reference before the replicated path of that material, which binds the parameter without the path.
	// The component listens for the path of each material its properties hold and binds its material parameters again when one arrives.
	void RebindMaterialPaths();
	void OnMaterialPathReplicated();
	FVerseAssetFirstPathBindings MaterialPathBindings;

	COMPONENT_API void OnRep_Enabled();
	COMPONENT_API void OnRep_StartCounter();

	COMPONENT_API void OnPlayStop();

	void PresentPlayback(UE::SceneGraphPlayback::EPlaybackDecision Decision);
	/** Whether the Niagara system has no proven finite end: compiled LoopsInternal first, falling back to the loaded client asset for unrecooked classes. */
	bool IsPlaybackLooping() const;
	double EstimateOneShotDuration();
	
private:
	TPtr<bool>	Enabled;
	TPtr<bool>	AutoPlay;
	TVal<bool>	AutoPlayInEditor;

	TPtr<int64>	StartCounter;
	FPredictedBool bPlaying{MakeWeakObjectPtr(this), [this]{ OnPlayStop(); }};

	TPtr<bool>	PlayingInternal;
	TPtr<int64>	StartCountInternal;
	TPtr<double>	LastPlayServerTimeInternal;
	/** Whether the Niagara system loops forever, as asset reflection wrote it into the generated class: a dedicated server never loads the system. */
	TVal<bool>	LoopsInternal;
	UE::SceneGraphPlayback::FPredictedPlayback PredictedPlayback{*this};

	/** Particle system asset */
	TVal<TNonNullPtr<verse::particle_system>> ParticleSystem { EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	/** Proxy actor for the particle system */
	TObjectPtr<AParticleSystemProxyActor> ParticleSystemProxy;

	/** Cached pointer to this entity's transform component */
	TWeakObjectPtr<transform_component> TransformComponent;
	FUpdateConnector UpdateTransformConnector;
	FUpdateConnector UpdateTransformEndFrameConnector;

	/** Should this component use the standalone implementation using the proxy actor */
	TPtr<bool> bWantsImplementation;

	/** Should the niagara component tick pre (default) or post physics? */
	TVal<bool> TickPostPhysicsInternal;

	FOnIsEnabledChanged IsEnabledChangedEvent;
#if WITH_EDITOR
	TObjectPtr<AActor> SelectedCorrespondingActor;
#endif // WITH_EDITOR

	TUniquePtr<FNiagaraEntitySceneComponentUtils> EntitySceneComponentUtils;

	TMap<FName, TWeakObjectPtr<material>> ReplicatedMaterialRefs;
	
	FOnParticleSystemComponentVariableChanged VariableChangedEvent;
	FOnParticleSystemComponentPlay PlayEvent;
	FOnParticleSystemComponentStop StopEvent;
};

}


/** Proxy actor class for particle_system_entity_component */
UCLASS(MinimalAPI, Transient)
class AParticleSystemProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	UE_API AParticleSystemProxyActor(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	UE_API virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;
#endif // WITH_EDITOR

	/** Name of the NiagaraComponent.  Use this name if you want to use a different class (with ObjectInitializer.SetDefaultSubobjectClass). */
	static UE_API FName ParticleSystemComponentName;

	UNiagaraComponent* GetNiagaraComponent() { return NiagaraComponent;  }

private:
	UPROPERTY()
	TObjectPtr<class UNiagaraComponent> NiagaraComponent = nullptr;

#if WITH_EDITORONLY_DATA
public:
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
