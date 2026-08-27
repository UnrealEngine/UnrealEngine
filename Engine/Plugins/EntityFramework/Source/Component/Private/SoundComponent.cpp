// Copyright Epic Games, Inc. All Rights Reserved.

#include "SoundComponent.h"

#include "AudioDevice.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/GameStateBase.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Sound/SoundBase.h"
#include "TransformEntityComponent.h"
#include "SceneGraph.sound_component.gen.ipp"
#include "VersePredicts.h"
#include "VerseVM/VVMNames.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SoundComponent)

namespace verse
{
	SOUND_COMPONENT_IMPL()

	void sound_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		// TODO: Do we want to do validation that the sound has spatialization enabled if the transform is added?
		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
	}

	void sound_component::OnUninitializingInternal()
	{
		TransformComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void sound_component::OnAddedToSceneInternal()
	{
		component::OnAddedToSceneInternal();

		const TNotNull<UWorld*> World = GetWorldChecked();

		// Consumes the finalized entity transform right after the TransformComputation graph
		if (TransformComponent.IsValid())
		{
			FUpdateDependencies Deps;
			Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
			UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(World).RegisterObject(this, &sound_component::UpdateTransform, Deps);
		}

		const bool bIsDedicatedServer = World->GetNetMode() == NM_DedicatedServer;

		// SpawnActor() will fail if the world is tearing down (i.e. editor shutdown)
		if (bWantsImplementation.Get() && !bIsDedicatedServer && !World->bIsTearingDown)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transitional)
#if WITH_EDITOR
			SpawnParameters.bHideFromSceneOutliner = true;
#endif // WITH_EDITOR

			SpawnParameters.CustomPreSpawnInitialization = [](AActor* SpawnedActor)
			{
				ASoundProxyActor* Proxy = Cast<ASoundProxyActor>(SpawnedActor);
			};

			SoundProxy = Cast<ASoundProxyActor>(World->SpawnActor(ASoundProxyActor::StaticClass(), nullptr, SpawnParameters));
			check(SoundProxy);
			CreateProxySoundComponent(SoundProxy);
#if WITH_EDITOR
			SoundProxy->SelectionEntity = Entity;
#endif // WITH_EDITOR

			// push all properties to the audio component
			if (SoundProxy && SoundProxy->GetAudioComponent())
			{
				for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
				{
					if (FProperty* Prop = *It)
					{
						UpdatePropertyOnAudioComponent(*Prop);
					}
				}
			}
			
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

	void sound_component::OnBeginSimulationInternal()
	{
		component::OnBeginSimulationInternal();

		// If the StartCounter is in the default state make sure to set the Enable/Play state accordinly
		// If the StartCounter is not in the default state then the component contains replicated data so we don't want to accidentally Play()
		if (StartCounter.Get() == -1)
		{
			if (Enabled.Get())
			{
				Enable();

				if (AutoPlay.Get())
				{
					Play();
				}
			}
		}
	}

	void sound_component::OnRemovingFromSceneInternal()
	{
		if (UpdateTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

		if (SoundProxy)
		{
			GetWorldChecked()->DestroyActor(SoundProxy.Get());
			SoundProxy = nullptr;
		}

#if WITH_EDITOR
		if (SelectedCorrespondingActor && SelectedCorrespondingActor->IsUnreachable())
		{
			SelectedCorrespondingActor = nullptr;
		}
#endif	// WITH_EDITOR

		component::OnRemovingFromSceneInternal();
	}

#if WITH_EDITOR
	void sound_component::SetHiddenInEditor(bool bHidden)
	{
		if (SoundProxy)
		{
			SoundProxy->SetIsTemporarilyHiddenInEditor(bHidden);
		}
	}
	
	void sound_component::SetRenderAsSelected(bool bSelected)
	{
		if (SoundProxy)
		{
			SoundProxy->bRenderSelected = bSelected;
			SoundProxy->PushSelectionToProxies();
			SoundProxy->MarkComponentsRenderStateDirty();
		}
	}

	FTopLevelAssetPath sound_component::GetSoundAssetPath() const
	{
		return FTopLevelAssetPath(InternalMetaSoundAssetPath->GetAssetPath().ToString());
	}
#endif //WITH_EDITOR

	USoundBase* sound_component::GetSound() const
	{
		return InternalMetaSoundAssetPath.Get()->Get<USoundBase>();
	}

	void sound_component::Play()
	{
		if (!Enabled.Get())
		{
			return;
		}

		bPlaying = true;
		OnPlayStop();
	}

	void sound_component::Stop()
	{
		// Already stopped
		if (!bPlaying)
		{
			return;
		}

		bPlaying = false;
		OnPlayStop();
	}

	void sound_component::Enable()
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

	void sound_component::Disable()
	{
		if (Enabled.Get() == false)
		{
			return;
		}
		
		Enabled.Set(false, this);
		Stop();
		
		OnRep_Enabled();
	}

	TOptional<EVerseTrue> sound_component::IsEnabled()
	{
		if (Enabled.Get())
		{
			return TOptional<EVerseTrue>{EVerseTrue::Value};
		}
		
		return TOptional<EVerseTrue>{};
	}


	void sound_component::FireTrigger(FName InTriggerName, uint64 InNumTimesToTrigger)
	{
		UAudioComponent* AudioComponent = nullptr;
		if(SoundProxy)
		{
			AudioComponent = SoundProxy->GetAudioComponent();
		}
			
		if (!AudioComponent)
		{
			return; // failed
		}

		for (uint64 i = 0; i < InNumTimesToTrigger; ++i)
		{
			AudioComponent->SetTriggerParameter(InTriggerName);
		}

		TriggerEvent.Broadcast(InTriggerName, InNumTimesToTrigger);
	}
	
	template <typename T, typename PropertyType>
	TOptional<T> TryGetValue(const FProperty& Property, TNotNull<UObject*> Container)
	{
		TOptional<T> Result;
		if (const PropertyType* CastedProperty = CastField<const PropertyType>(&Property))
		{
			if (const T* ValPtr = CastedProperty->template ContainerPtrToValuePtr<T>(Container))
			{
				Result = *ValPtr;
			}
		}

		return Result;
	}

	void sound_component::UpdatePropertyOnAudioComponent(const FProperty& InProperty)
	{
		UAudioComponent* AudioComponent = nullptr;
		if (SoundProxy)
		{
			AudioComponent = SoundProxy->GetAudioComponent();
		}
		
		if (!AudioComponent)
		{
			return; // failed
		}

		bool bWasUnmangled = false;
		FString UnmangledName = Verse::Names::Private::UnmangleCasedName(InProperty.GetFName(), &bWasUnmangled);

		if (!bWasUnmangled)
		{
			return;
		}

		// Handle metasound triggers
		// leading "___" indicates a metasound trigger
		if (UnmangledName.RemoveFromStart("___"))
		{
			if (const TOptional<int64> Int64Val = TryGetValue<int64, FInt64Property>(InProperty, this))
			{
				FTriggerEntry& Trigger = ActiveTriggers.FindOrAdd(UnmangledName, FTriggerEntry(UnmangledName));
				
				// Both epochs are allowed to overflow; treat them as modulo-2^64 counters.
				const uint64 ServerEpochUnsigned = uint64(Int64Val.GetValue());
				const uint64 LocalEpochUnsigned = uint64(Trigger.LocalEpoch);
				const uint64 TimesToFire = ServerEpochUnsigned - LocalEpochUnsigned;

				// Assuming a sane number of triggers; if TimesToFire is in the upper half of the uint64 range
				// it would mean the local epoch was ahead of the server.
				// This should be impossible (and very expensive if we let it happen).
				// To mitigate, we treat this case as a client-ahead error and ignore the update.
				constexpr uint64 Uint64HalfRange = 0x8000000000000000ULL;
				if (ensure(TimesToFire < Uint64HalfRange))
				{
					FireTrigger(Trigger.CachedFName, TimesToFire);
				}
				
				Trigger.LocalEpoch = Int64Val.GetValue();
			}
			
			return;
		}
		
		// handle arrays of properties
		if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(&InProperty))
		{
			FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(this));
			int32 Num = ArrayHelper.Num();

			// property: object
			if(const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(ArrayProperty->Inner))
			{
				TArray<UObject*> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					// todo: support non-wave asset object types
					if (UObject* ObjPtr = ObjectProperty->GetPropertyValue(ArrayHelper.GetRawPtr(i)))
					{
						if (verse::sound_wave* SoundWave = Cast<verse::sound_wave>(ObjPtr))
						{
							if (USoundBase* SoundBase = SoundWave->Get<USoundBase>())
							{
								Values.Add(SoundBase);
							}
						}
					}
				}
				AudioComponent->SetObjectArrayParameter(FName(UnmangledName), Values);
			}
			// property: float / double
			else if (const FDoubleProperty* DoublePropPtr = CastField<FDoubleProperty>(ArrayProperty->Inner))
			{
				TArray<float> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					Values.Add(DoublePropPtr->GetPropertyValue(ArrayHelper.GetRawPtr(i)));
				}
				AudioComponent->SetFloatArrayParameter(FName(UnmangledName), Values);
			}
			// property: int
			else if (const FInt64Property* Int64PropPtr = CastField<FInt64Property>(ArrayProperty->Inner))
			{
				TArray<int32> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					Values.Add(Int64PropPtr->GetPropertyValue(ArrayHelper.GetRawPtr(i)));
				}
				AudioComponent->SetIntArrayParameter(FName(UnmangledName), Values);
			}
			// property: bool
			else if (const FBoolProperty* BoolPropPtr = CastField<FBoolProperty>(ArrayProperty->Inner))
			{
				TArray<bool> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					Values.Add(BoolPropPtr->GetPropertyValue(ArrayHelper.GetRawPtr(i)));
				}
				AudioComponent->SetBoolArrayParameter(FName(UnmangledName), Values);
			}

			// the property was an array and has been handled
			return;
		}

		// non-array properties:
		// property: object
		if(const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(&InProperty))
		{
			if (UObject* ObjectVal = ObjectProperty->GetObjectPropertyValue_InContainer(this))
			{
				// todo: support other object types here
				if (ObjectProperty->PropertyClass == verse::sound_wave::StaticClass())
				{
					if (verse::sound_wave* SoundProp = Cast<verse::sound_wave>(ObjectProperty->GetObjectPropertyValue_InContainer(this)))
					{
						if (USoundBase* SoundBasePtr = (*SoundProp).Get<USoundBase>())
						{
							AudioComponent->SetObjectParameter(FName(UnmangledName), SoundBasePtr);
						}
					}
				}
			}
		}
		// property: float / double
		else if (const TOptional<double> DoubleVal = TryGetValue<double, FDoubleProperty>(InProperty, this))
		{
			AudioComponent->SetFloatParameter(FName(UnmangledName), static_cast<float>(DoubleVal.GetValue()));
		}
		// property: int
		else if (const TOptional<int64> Int64Val = TryGetValue<int64, FInt64Property>(InProperty, this))
		{
			AudioComponent->SetIntParameter(FName(UnmangledName), static_cast<int32>(Int64Val.GetValue()));
		}
		// property: bool
		else if (const TOptional<bool> BoolVal = TryGetValue<bool, FBoolProperty>(InProperty, this))
		{
			AudioComponent->SetBoolParameter(FName(UnmangledName), BoolVal.GetValue());
		}
	}

	void sound_component::OnPropertyChangedFromVerse(verse::string const& PropertyName)
	{
		metasound* VerseSound = InternalMetaSoundAssetPath.Get();
		check(VerseSound);

		if (const FProperty* PropertyChanged = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName))))
		{
			// todo: check for PropertyChanged->GetPropertyFlags() & CPF_Net?
			MARK_PROPERTY_DIRTY(this, PropertyChanged);
			UpdatePropertyOnAudioComponent(*PropertyChanged);
			
			VariableChangedEvent.Broadcast(this, PropertyName);
		}
	}

	void sound_component::OnRep_Enabled()
	{
		UAudioComponent* AudioComponent = nullptr;
		if (SoundProxy)
		{
			AudioComponent = SoundProxy->GetAudioComponent();
		}
		
		if (!AudioComponent)
		{
			return; // failed
		}

		if (Enabled.Get() == false)
		{
			AudioComponent->Deactivate();
		}

		if (Enabled.Get() == true)
		{
			AudioComponent->Activate();
		}
	}

	void sound_component::SetWantsImplementation(bool bWants)
	{
		bWantsImplementation = bWants;
	}

	void sound_component::OnRep_StartCounter()
	{
		const FPredictedBool::EPredictionState Prediction = bPlaying.OnServerValueChanged(StartCounter.Get());
		if (VersePredicts().IsClientObject(this) && FPredictedBool::IsCorrect(Prediction))
		{
			return;
		}

		OnPlayStop();
	}

    void sound_component::OnPlayStop()
	{
		if (!VersePredicts().IsClientObject(this))
		{
			StartCounter = bPlaying.GetEpoch();
		}

		OnStartCounterChanged().Broadcast(bPlaying.GetEpoch());

		UAudioComponent* AudioComponent = nullptr;
		if (SoundProxy)
		{
			AudioComponent = SoundProxy->GetAudioComponent();
		}

		if (bPlaying)
		{
			if (AudioComponent)
			{
				SoundProxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
				AudioComponent->Play();
			}
			PlayEvent.Broadcast(this);
		}
		else
		{
			if (AudioComponent)
			{
				AudioComponent->Stop();
			}
			StopEvent.Broadcast(this);
		}
	}

	void sound_component::OnRep_Sound()
	{
		OnSoundChanged().Broadcast(InternalMetaSoundAssetPath.Get());
	}

	void sound_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		sound_component* SoundComponent = (sound_component*)InThis;
		check(SoundComponent);

		Collector.AddReferencedObject(SoundComponent->SoundProxy, SoundComponent);
#if WITH_EDITOR
		Collector.AddReferencedObject(SoundComponent->SelectedCorrespondingActor, SoundComponent);
#endif //WITH_EDITOR
	}

	void sound_component::CreateProxySoundComponent(ASoundProxyActor* Proxy) const
	{
		if (UAudioComponent* AudioComponent = Proxy->CreateComponent(GetSound()))
		{
			AudioComponent->bAutoManageAttachment = false;
			AudioComponent->bStopWhenOwnerDestroyed = true;
		}
	}

	void sound_component::UpdateTransform(float DeltaTime)
	{
		if (SoundProxy)
		{
			SoundProxy->UpdateTransform(TransformComponent->GetGlobalFTransform());
		}
	}
}

ASoundProxyActor::ASoundProxyActor()
{
	bReplicates = false;
}

void ASoundProxyActor::UpdateTransform(const FTransform& InTransform)
{
	if (AudioComponent && AudioComponent->IsPlaying())
	{
		SetActorTransform(InTransform);
	}
}

#if WITH_EDITOR
bool ASoundProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle ASoundProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}
#endif // WITH_EDITOR

UAudioComponent* ASoundProxyActor::CreateComponent(USoundBase* Sound)
{
	if (!Sound || HasAnyFlags(RF_BeginDestroyed | RF_ClassDefaultObject) || IsUnreachable())
	{
		return nullptr;
	}

	if (UWorld* World = GetWorld())
	{
		const FAudioDevice::FCreateComponentParams Params(World, this);
		UAudioComponent* NewComponent = FAudioDevice::CreateComponent(Sound, Params);
		RootComponent = AudioComponent = NewComponent;
		return NewComponent;
	}

	return nullptr;
}

