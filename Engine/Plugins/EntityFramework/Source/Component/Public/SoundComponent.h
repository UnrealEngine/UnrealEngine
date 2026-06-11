// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Assets/AssetTypes.h"
#include "Component.h"
#include "IForwardsSelectionToTypedElement.h"
#include "GameFramework/Actor.h"
#include "UpdateConnector.h"
#include "SceneGraph.sound_component.gen.h"
#include "VerseField.h"
#include "VersePointer.h"
#include "VersePredicts.h"

#include "SoundComponent.generated.h"

#define UE_API COMPONENT_API

class ASoundProxyActor;
class UAudioComponent;
class USoundBase;

namespace verse
{
	class entity;
	class metasound;
	class sound_component;
	class transform_component;
	
	class sound_component : public component
	{
		SOUND_COMPONENT_DEF();

	public:
		// component interface
		COMPONENT_API virtual void OnInitializedInternal() override;
		COMPONENT_API virtual void OnUninitializingInternal() override;
		COMPONENT_API virtual void OnAddedToSceneInternal() override;
		COMPONENT_API virtual void OnBeginSimulationInternal() override;
		COMPONENT_API virtual void OnRemovingFromSceneInternal() override;

#if WITH_EDITOR
		COMPONENT_API virtual void SetHiddenInEditor(bool bHidden) override;
		COMPONENT_API virtual void SetRenderAsSelected(bool bSelected) override;
		COMPONENT_API FTopLevelAssetPath GetSoundAssetPath() const;
#endif // WITH_EDITOR

		COMPONENT_API virtual USoundBase* GetSound() const;

		// Begin: playable interface
		COMPONENT_API virtual void Play();
		COMPONENT_API virtual void Stop();
		// End: playable interface
		
		// Begin: enabled interface
		COMPONENT_API virtual void Enable();
		COMPONENT_API virtual void Disable();
		COMPONENT_API virtual TOptional<EVerseTrue> IsEnabled();
		// End: enabled interface

		// the trigger with (FName) was fired (uint64) times in this update
		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTrigger, FName, uint64)
		FOnTrigger& OnTrigger() { return TriggerEvent; }

		/** Sets whether this component should use the standalone implementation using the proxy actor */
		COMPONENT_API void SetWantsImplementation(bool bWants);

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnStartCounterChanged, int64)
		FOnStartCounterChanged& OnStartCounterChanged() { return StartCounterChangedEvent; }
	
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundChanged, TNonNullPtr<metasound>)
		FOnSoundChanged& OnSoundChanged() { return SoundChangedEvent; }

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSoundComponentVariableChanged, sound_component*, const verse::string&);
		FOnSoundComponentVariableChanged& OnVariableChanged() { return VariableChangedEvent; } 

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundComponentPlay, sound_component*);
		FOnSoundComponentPlay& OnPlay() { return PlayEvent; }

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundComponentStop, sound_component*);
		FOnSoundComponentStop& OnStop() { return StopEvent; }
		
	protected:
		ASoundProxyActor* GetProxy() { return SoundProxy; }

		COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	private:
		COMPONENT_API void OnPropertyChangedFromVerse(verse::string const& PropertyName);
		COMPONENT_API void OnRep_Enabled();
		
		void CreateProxySoundComponent(ASoundProxyActor* Proxy) const;
		void UpdatePropertyOnAudioComponent(const FProperty& InProperty);
		
		void FireTrigger(FName InTriggerName, uint64 InNumTimesToTrigger);
		
		TPtr<bool> AutoPlay;
		TPtr<bool> Enabled;
		TVal<TNonNullPtr<metasound>> InternalMetaSoundAssetPath = {EDefaultConstructNonNullPtr::UnsafeDoNotUse};
		FOnTrigger TriggerEvent;

		struct FTriggerEntry
		{
			FTriggerEntry(const FString& InName) : CachedFName(FName(InName)) {}
			FName CachedFName;
			int64 LocalEpoch{0};
		};
		
		TMap<FString, FTriggerEntry> ActiveTriggers;
		
		/**
		 * This method will update this sound's transform
		 * @param DeltaTime
		 */
		COMPONENT_API virtual void UpdateTransform(/*const*/ float DeltaTime);

		COMPONENT_API void OnRep_StartCounter();
		COMPONENT_API void OnRep_Sound();

		COMPONENT_API void OnPlayStop();

		/** Cache pointer of this entity transform component */
		TWeakObjectPtr<transform_component> TransformComponent;
		TObjectPtr<ASoundProxyActor> SoundProxy;

		FUpdateConnector UpdateTransformConnector;

#if WITH_EDITOR
		TObjectPtr<AActor> SelectedCorrespondingActor;
#endif // WITH_EDITOR

		/** Should this component use the standalone implementation using the proxy actor */
		TPtr<bool> bWantsImplementation;

		TPtr<int64> StartCounter;
		FPredictedBool bPlaying{MakeWeakObjectPtr(this), [this] { OnPlayStop(); }};

		FOnStartCounterChanged StartCounterChangedEvent;
		FOnSoundChanged SoundChangedEvent;
		FOnSoundComponentVariableChanged VariableChangedEvent; 
		FOnSoundComponentPlay PlayEvent;
		FOnSoundComponentStop StopEvent;
	};
} // verse

UCLASS(MinimalAPI, Transient)
class ASoundProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:

	UE_API ASoundProxyActor();
	
	/**
	 * We update the sound proxy's transform only if the AudioComponent is playing
	 * @param InTransform 
	 */
	UE_API void UpdateTransform(const FTransform& InTransform);
	
#if WITH_EDITOR
	// UObject
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	UE_API virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;
#endif // WITH_EDITOR
	
#if WITH_EDITORONLY_DATA
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA

	UE_API UAudioComponent* CreateComponent(USoundBase* Sound);

	UAudioComponent* GetAudioComponent() const { return AudioComponent; }

private:

	UPROPERTY(Category = AudioActor, VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UAudioComponent> AudioComponent;
};

#undef UE_API
