// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	NetworkPhysicsSettingsComponent.cpp
	Handles data distribution of networked physics settings to systems that need it, on both Game-Thread and Physics-Thread.
=============================================================================*/

#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "Chaos/Declares.h"
#include "ComponentReregisterContext.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineLogs.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/App.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/ClusterUnionPhysicsProxy.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "PhysicsReplication.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetworkPhysicsSettingsComponent)

namespace PhysicsReplicationCVars
{
	namespace ResimulationCVars
	{
		int32 SimProxyRepMode = -1;
		static FAutoConsoleVariableRef CVarSimProxyRepMode(TEXT("np2.Resim.SimProxyRepMode"), SimProxyRepMode, TEXT("All actors with a NetworkPhysicsSettingsComponent and that are running resimulation and is ROLE_SimulatedProxy will change their physics replication mode. -1 = Disabled, 0 = Default, 1 = PredictiveInterpolation, 2 = Resimulation"));
	}
}

namespace PhysicsReplicationLODCVars
{
	// Defined in PhysicsReplicationLOD.cpp.
	extern float FocalPointRegistrationRetrySeconds;
}

namespace UE::NetworkPhysicsSettings::Private
{
	Chaos::FPhysicsObjectHandle GetRootPhysicsObject(const AActor* Actor)
	{
		const UPrimitiveComponent* RootPrimComp = Actor ? Cast<UPrimitiveComponent>(Actor->GetRootComponent()) : nullptr;
		return RootPrimComp ? RootPrimComp->GetPhysicsObjectByName(NAME_None) : nullptr;
	}

	/** Network physics components read the settings when they initialize, which can come before the actor counts as initialized */
	bool HasInitializedNetworkPhysicsComponent(const AActor& Actor)
	{
		const TInlineComponentArray<UNetworkPhysicsComponent*> NetworkPhysicsComponents(&Actor);
		for (const UNetworkPhysicsComponent* NetworkPhysicsComponent : NetworkPhysicsComponents)
		{
			if (NetworkPhysicsComponent->HasBeenInitialized())
			{
				return true;
			}
		}
		return false;
	}
}

/** Static Initialization*/
const FNetworkPhysicsSettingsData UNetworkPhysicsSettingsComponent::SettingsNetworkPhysicsData_Default = FNetworkPhysicsSettingsData();
TMap<AActor*, UNetworkPhysicsSettingsComponent*> UNetworkPhysicsSettingsComponent::ObjectToSettings_External = TMap<AActor*, UNetworkPhysicsSettingsComponent*>();

UNetworkPhysicsSettingsComponent::UNetworkPhysicsSettingsComponent()
{
	bWantsInitializeComponent = true;
	bAutoActivate = true;
}

void UNetworkPhysicsSettingsComponent::OnRegister()
{
	Super::OnRegister();

	if (AActor* Owner = GetOwner())
	{
		if (UPrimitiveComponent* RootPrimComp = Cast<UPrimitiveComponent>(Owner->GetRootComponent()))
		{
			RootPrimComp->OnComponentPhysicsStateChanged.AddUniqueDynamic(this, &ThisClass::OnComponentPhysicsStateChanged);
		}
	}

	if (!SettingsDataAsset)
	{
		return;
	}

	// Copy over GT settings into a TSharedPtr to be accessed on the physics thread
	SettingsDataAsset->InitializeInternalSettings();

	using namespace Chaos;
	NetworkPhysicsSettings_Internal = nullptr;
	if (UWorld* World = GetWorld())
	{
		if (FPhysScene* PhysScene = World->GetPhysicsScene())
		{
			if (Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver())
			{
				NetworkPhysicsSettings_Internal = Solver->CreateAndRegisterSimCallbackObject_External<FNetworkPhysicsSettingsComponentAsync>();
				
				// Marshal settings data from GT to PT
				if (NetworkPhysicsSettings_Internal)
				{
					if (AActor* Owner = GetOwner())
					{
						if (UPrimitiveComponent* RootPrimComp = Cast<UPrimitiveComponent>(Owner->GetRootComponent()))
						{
							if (Chaos::FPhysicsObjectHandle PhysicsObject = RootPrimComp->GetPhysicsObjectByName(NAME_None))
							{
								if (FNetworkPhysicsSettingsAsyncInput* AsyncInput = NetworkPhysicsSettings_Internal->GetProducerInputData_External())
								{
									AsyncInput->PhysicsObject = PhysicsObject;
									AsyncInput->Settings_Internal = GetSettings_Internal();

#if WITH_EDITORONLY_DATA
									PRAGMA_DISABLE_DEPRECATION_WARNINGS
									FNetworkPhysicsSettingsAsync SettingsCopy
									{
										.GeneralSettings = GeneralSettings,
										.DefaultReplicationSettings = DefaultReplicationSettings,
										.PredictiveInterpolationSettings = PredictiveInterpolationSettings,
										.ResimulationSettings = ResimulationSettings,
										.NetworkPhysicsComponentSettings = NetworkPhysicsComponentSettings,
									};
									AsyncInput->Settings = SettingsCopy;
									PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
								}

								// Apply resimulation error correction settings for render interpolation to the physics proxy
								ApplyResimErrorCorrectionSettings(PhysicsObject);
							}
						}
					}
				}
			}
		}
	}

	if (AActor* Owner = GetOwner())
	{
		UNetworkPhysicsSettingsComponent::ObjectToSettings_External.Add(Owner, this);
	}
}

void UNetworkPhysicsSettingsComponent::OnUnregister()
{
	Super::OnUnregister();

	if (AActor* Owner = GetOwner())
	{
		if (UPrimitiveComponent* RootPrimComp = Cast<UPrimitiveComponent>(Owner->GetRootComponent()))
		{
			RootPrimComp->OnComponentPhysicsStateChanged.RemoveDynamic(this, &ThisClass::OnComponentPhysicsStateChanged);
		}
	}

	// Unbind from pawn controller change delegate and unregister focal particle
	if (APawn* OwnerPawn = Cast<APawn>(GetOwner()))
	{
		OwnerPawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &ThisClass::OnControllerChanged);
	}

	ClearFocalPointRegistrationRetry();
	UnregisterFromPhysicsReplicationLOD();

	if (SettingsDataAsset)
	{
		SettingsDataAsset->MarkUninitialized();
	}

	using namespace Chaos;
	if (NetworkPhysicsSettings_Internal)
	{
		if (UWorld* World = GetWorld())
		{
			if (FPhysScene* PhysScene = World->GetPhysicsScene())
			{
				if (Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver())
				{
					// Physics replication keeps the settings until the physics object unregisters, and the data asset keeps them alive
					if (const Chaos::FConstPhysicsObjectHandle PhysicsObject = UE::NetworkPhysicsSettings::Private::GetRootPhysicsObject(GetOwner()))
					{
						Solver->EnqueueCommandImmediate([Solver, PhysicsObject]()
							{
								if (IPhysicsReplicationAsync* PhysRep = Solver->GetPhysicsReplication_Internal())
								{
									PhysRep->RegisterSettings(PhysicsObject, nullptr);
								}
							});
					}

					Solver->UnregisterAndFreeSimCallbackObject_External(NetworkPhysicsSettings_Internal);
				}
			}
		}
	}
	NetworkPhysicsSettings_Internal = nullptr;

	if (AActor* Owner = GetOwner())
	{
		UNetworkPhysicsSettingsComponent::ObjectToSettings_External.Remove(Owner);
	}
}

void UNetworkPhysicsSettingsComponent::BeginPlay()
{
	Super::BeginPlay();

	// Apply overrides on actor
	if (AActor* Owner = GetOwner())
	{
		if ((GetSettings().GeneralSettings.bOverrideSimProxyRepMode || PhysicsReplicationCVars::ResimulationCVars::SimProxyRepMode >= 0)
			&& Owner->GetLocalRole() == ENetRole::ROLE_SimulatedProxy)
		{
			EPhysicsReplicationMode RepMode = GetSettings().GeneralSettings.bOverrideSimProxyRepMode ? GetSettings().GeneralSettings.SimProxyRepMode : static_cast<EPhysicsReplicationMode>(PhysicsReplicationCVars::ResimulationCVars::SimProxyRepMode);
			Owner->SetPhysicsReplicationMode(RepMode);
		}
	}
	RegisterInPhysicsReplicationLOD();

	// Bind to pawn controller change delegate to register/unregister focal particle on possession changes
	if (APawn* OwnerPawn = Cast<APawn>(GetOwner()))
	{
		OwnerPawn->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &ThisClass::OnControllerChanged);
	}
}

void UNetworkPhysicsSettingsComponent::OnComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange)
{
	if (StateChange == EComponentPhysicsStateChange::Created)
	{
		if (Chaos::FPhysicsObjectHandle PhysicsObject = ChangedComponent->GetPhysicsObjectByName(NAME_None))
		{
			if (NetworkPhysicsSettings_Internal)
			{
				if (FNetworkPhysicsSettingsAsyncInput* AsyncInput = NetworkPhysicsSettings_Internal->GetProducerInputData_External())
				{
					AsyncInput->PhysicsObject = PhysicsObject;
				}
			}

			// Apply resimulation error correction settings for render interpolation to the physics proxy
			ApplyResimErrorCorrectionSettings(PhysicsObject);
		}

		RegisterInPhysicsReplicationLOD();
	}
	else if (StateChange == EComponentPhysicsStateChange::Destroyed)
	{
		// The custom error correction settings go away with the proxy
		bInstalledResimErrorCorrectionOverride = false;
	}
}

void UNetworkPhysicsSettingsComponent::RegisterInPhysicsReplicationLOD()
{
	if (!GetSettings().GeneralSettings.bFocalParticleInPhysicsReplicationLOD)
	{
		return;
	}

	if (AActor* Owner = GetOwner())
	{
		if (Owner->GetLocalRole() == ENetRole::ROLE_AutonomousProxy)
		{
			Owner->RegisterAsFocalPointInPhysicsReplicationLOD();
		}
	}
}

void UNetworkPhysicsSettingsComponent::UnregisterFromPhysicsReplicationLOD()
{
	if (AActor* Owner = GetOwner())
	{
		Owner->UnregisterAsFocalPointInPhysicsReplicationLOD();
	}
}

void UNetworkPhysicsSettingsComponent::OnControllerChanged(APawn* InPawn, AController* OldController, AController* NewController)
{
	if (!GetSettings().GeneralSettings.bFocalParticleInPhysicsReplicationLOD)
	{
		return;
	}

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	ClearFocalPointRegistrationRetry();

	if (NewController == nullptr)
	{
		UnregisterFromPhysicsReplicationLOD();
		return;
	}

	if (Owner->GetLocalRole() == ENetRole::ROLE_AutonomousProxy)
	{
		Owner->RegisterAsFocalPointInPhysicsReplicationLOD();
		return;
	}

	UnregisterFromPhysicsReplicationLOD();

	// When a pawn is possessed again, the client can receive its own player controller before the role changes back to
	// ROLE_AutonomousProxy. No other path registers the focal particle after that, so check the role again on the next ticks.
	// IsLocalController() is true for every player controller on a client, so require a ULocalPlayer. 
	// A recorded controller during demo playback, or an AI controller, never makes this client autonomous.
	const APlayerController* NewPlayerController = Cast<APlayerController>(NewController);
	if (PhysicsReplicationLODCVars::FocalPointRegistrationRetrySeconds > 0.0f
		&& Owner->GetLocalRole() == ENetRole::ROLE_SimulatedProxy
		&& NewPlayerController != nullptr
		&& NewPlayerController->GetLocalPlayer() != nullptr)
	{
		FocalPointRegistrationRetrySecondsLeft = PhysicsReplicationLODCVars::FocalPointRegistrationRetrySeconds;
		ScheduleFocalPointRegistrationRetry();
	}
}

void UNetworkPhysicsSettingsComponent::ScheduleFocalPointRegistrationRetry()
{
	if (UWorld* World = GetWorld())
	{
		FocalPointRegistrationRetryHandle = World->GetTimerManager().SetTimerForNextTick(this, &ThisClass::RetryFocalPointRegistration);
	}
}

void UNetworkPhysicsSettingsComponent::RetryFocalPointRegistration()
{
	FocalPointRegistrationRetryHandle.Invalidate();

	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (OwnerPawn == nullptr || OwnerPawn->GetController() == nullptr)
	{
		// The controller is gone again. OnControllerChanged has already handled it.
		return;
	}

	if (OwnerPawn->GetLocalRole() == ENetRole::ROLE_AutonomousProxy)
	{
		if (GetSettings().GeneralSettings.bFocalParticleInPhysicsReplicationLOD)
		{
			OwnerPawn->RegisterAsFocalPointInPhysicsReplicationLOD();
		}
		return;
	}

	// The gap is network time, so count real undilated seconds. The timer does not tick while the world is paused,
	// so only the time between two checks counts, and a pause does not use up the budget.
	FocalPointRegistrationRetrySecondsLeft -= FApp::GetDeltaTime();
	if (FocalPointRegistrationRetrySecondsLeft > 0.0)
	{
		ScheduleFocalPointRegistrationRetry();
		return;
	}

	// Giving up leaves every replicated actor on this client in the LOD outer zone, so make it visible.
	UE_LOGF(LogPhysics, Warning, "[ReplicationLOD] %ls has a controller but no ROLE_AutonomousProxy role after %.2f s. It is not registered as a focal particle. Raise p.ReplicationLOD.FocalPointRegistrationRetrySeconds if this repeats.",
		*GetNameSafe(OwnerPawn), PhysicsReplicationLODCVars::FocalPointRegistrationRetrySeconds);
}

void UNetworkPhysicsSettingsComponent::ClearFocalPointRegistrationRetry()
{
	FocalPointRegistrationRetrySecondsLeft = 0.0;
	if (FocalPointRegistrationRetryHandle.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(FocalPointRegistrationRetryHandle);
		}
		FocalPointRegistrationRetryHandle.Invalidate();
	}
}

UNetworkPhysicsSettingsComponent* UNetworkPhysicsSettingsComponent::GetSettingsForActor(AActor* Owner)
{
	UNetworkPhysicsSettingsComponent** Value = UNetworkPhysicsSettingsComponent::ObjectToSettings_External.Find(Owner);
	return Value ? *Value : nullptr;
}

void UNetworkPhysicsSettingsComponent::SetSettingsDataAsset(UNetworkPhysicsSettingsDataAsset* InSettingsDataAsset)
{
	const AActor* OwningActor = GetOwner();
	if (OwningActor && (OwningActor->IsActorInitialized() || UE::NetworkPhysicsSettings::Private::HasInitializedNetworkPhysicsComponent(*OwningActor)))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Can't set the settings data asset of %s after its actor is initialized."), *GetPathName()));
		return;
	}

	Modify();

	// Undo the error correction settings this component installed; OnRegister applies the new asset's only when it overrides them
	if (bInstalledResimErrorCorrectionOverride)
	{
		FNetworkPhysicsSettingsResimulationErrorCorrection::ResetSettings_External(UE::NetworkPhysicsSettings::Private::GetRootPhysicsObject(OwningActor));
		bInstalledResimErrorCorrectionOverride = false;
	}

	// OnRegister hands the settings to the physics thread
	FComponentReregisterContext ReregisterContext(this);
	SettingsDataAsset = InSettingsDataAsset;
}

void UNetworkPhysicsSettingsComponent::ApplyResimErrorCorrectionSettings(Chaos::FPhysicsObjectHandle PhysicsObject)
{
	const FNetworkPhysicsSettingsResimulationErrorCorrection& ErrorCorrectionSettings = GetSettings().ResimulationSettings.ResimulationErrorCorrectionSettings;
	ErrorCorrectionSettings.ApplySettings_External(PhysicsObject);
	if (PhysicsObject && ErrorCorrectionSettings.bOverrideResimErrorInterpolationSettings)
	{
		bInstalledResimErrorCorrectionOverride = true;
	}
}

FNetworkPhysicsReplicationState UNetworkPhysicsSettingsComponent::GetPhysicsReplicationState(const AActor* Actor)
{
	FNetworkPhysicsReplicationState State;
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Can't read the network physics replication state of a null actor."));
		return State;
	}

	State.RequestedMode = Actor->GetPhysicsReplicationMode();
	if (const UNetworkPhysicsSettingsComponent* SettingsComponent = Actor->FindComponentByClass<UNetworkPhysicsSettingsComponent>())
	{
		State.SettingsDataAsset = SettingsComponent->SettingsDataAsset;
	}

	UPrimitiveComponent* RootPrimComp = Cast<UPrimitiveComponent>(Actor->GetRootComponent());
	const UWorld* World = Actor->GetWorld();
	const FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
	const IPhysicsReplication* PhysicsReplication = PhysScene ? PhysScene->GetPhysicsReplication() : nullptr;
	FPhysicsReplicationTargetStatus TargetStatus;
	if (RootPrimComp && PhysicsReplication && PhysicsReplication->GetTargetStatus(RootPrimComp, TargetStatus))
	{
		State.bHasReplicationTarget = true;
		State.EffectiveMode = TargetStatus.EffectiveMode;
		State.FallbackReason = TargetStatus.FallbackReason;
		State.LastResult = TargetStatus.Result;
	}
	return State;
}

void FNetworkPhysicsSettingsResimulationErrorCorrection::ApplySettings_External(Chaos::FPhysicsObjectHandle PhysicsObject, const bool bInForceOverride/* = false*/) const
{
	if (!PhysicsObject)
	{
		return;
	}

	if (bOverrideResimErrorInterpolationSettings || bInForceOverride)
	{
		FLockedWritePhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockWrite({ &PhysicsObject, 1 });

		if (const Chaos::FGeometryParticle* Particle = Interface->GetParticle(PhysicsObject))
		{
			if (!Particle->GetProxy())
			{
				return;
			}

			auto ApplySettingsHelper = [this](auto Proxy)
			{
				// Get the proxies error interpolation, create one if not already present
				if (FProxyInterpolationError* InterpolationError = Proxy->template GetOrCreateErrorInterpolationData<FProxyInterpolationError>())
				{
					// Apply the custom settings
					FErrorInterpolationSettings& Settings = InterpolationError->GetOrCreateErrorInterpolationSettings();
					Settings.ErrorCorrectionDuration = ResimErrorCorrectionDuration;
					Settings.MaximumErrorCorrectionBeforeSnapping = ResimErrorMaximumDistanceBeforeSnapping;
					Settings.MaximumErrorCorrectionDesyncTimeBeforeSnapping = ResimErrorMaximumDesyncTimeBeforeSnapping;
					Settings.ErrorDirectionalDecayMultiplier = ResimErrorDirectionalDecayMultiplier;
					Settings.bApplyExponentialDecay = bRenderInterpApplyExponentialDecay;
					Settings.ExponentialDecayLinearHalfLife = RenderInterpExponentialDecayLinearHalfLife;
					Settings.ExponentialDecayAngularHalfLife = RenderInterpExponentialDecayAngularHalfLife;
					Settings.MinimumLinearThreshold = RenderInterpMinimumLinearThreshold;
					Settings.MinimumAngularThreshold = RenderInterpMinimumAngularThreshold;
				}
			};

			switch (Particle->GetProxy()->GetType())
			{
				case EPhysicsProxyType::SingleParticleProxy:
				{
					Chaos::FSingleParticlePhysicsProxy* SPProxy = static_cast<Chaos::FSingleParticlePhysicsProxy*>(Particle->GetProxy());
					if (ensure(SPProxy))
					{
						ApplySettingsHelper(SPProxy);
					}
					break;
				}
				case EPhysicsProxyType::ClusterUnionProxy:
				{
					Chaos::FClusterUnionPhysicsProxy* CUProxy = static_cast<Chaos::FClusterUnionPhysicsProxy*>(Particle->GetProxy());
					if (ensure(CUProxy))
					{
						ApplySettingsHelper(CUProxy);
					}
					break;
				}
				case EPhysicsProxyType::GeometryCollectionType:
				{
					FGeometryCollectionPhysicsProxy* GCProxy = static_cast<FGeometryCollectionPhysicsProxy*>(Particle->GetProxy());
					if (ensure(GCProxy))
					{
						ApplySettingsHelper(GCProxy);
					}
					break;
				}
				default:
				{
					ensure(false);
					break;
				}
			};
		}
	}
}

void FNetworkPhysicsSettingsResimulationErrorCorrection::ResetSettings_External(Chaos::FPhysicsObjectHandle PhysicsObject)
{
	if (!PhysicsObject)
	{
		return;
	}

	FLockedWritePhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockWrite({ &PhysicsObject, 1 });

	if (const Chaos::FGeometryParticle* Particle = Interface->GetParticle(PhysicsObject))
	{
		if (!Particle->GetProxy())
		{
			return;
		}

		auto ResetSettingsHelper = [](auto Proxy)
			{
				if (FProxyInterpolationError* InterpolationError = Proxy->template GetOrCreateErrorInterpolationData<FProxyInterpolationError>())
				{
					InterpolationError->ResetErrorInterpolationSettings();
				}
			};

		switch (Particle->GetProxy()->GetType())
		{
			case EPhysicsProxyType::SingleParticleProxy:
			{
				Chaos::FSingleParticlePhysicsProxy* SPProxy = static_cast<Chaos::FSingleParticlePhysicsProxy*>(Particle->GetProxy());
				if (ensure(SPProxy))
				{
					ResetSettingsHelper(SPProxy);
				}
				break;
			}
			case EPhysicsProxyType::ClusterUnionProxy:
			{
				Chaos::FClusterUnionPhysicsProxy* CUProxy = static_cast<Chaos::FClusterUnionPhysicsProxy*>(Particle->GetProxy());
				if (ensure(CUProxy))
				{
					ResetSettingsHelper(CUProxy);
				}
				break;
			}
			case EPhysicsProxyType::GeometryCollectionType:
			{
				FGeometryCollectionPhysicsProxy* GCProxy = static_cast<FGeometryCollectionPhysicsProxy*>(Particle->GetProxy());
				if (ensure(GCProxy))
				{
					ResetSettingsHelper(GCProxy);
				}
				break;
			}
			default:
			{
				ensure(false);
				break;
			}
		};
	}
}

bool FNetworkPhysicsSettingsResimulationErrorCorrection::FromPhysicObject(Chaos::FPhysicsObjectHandle PhysicsObject, FNetworkPhysicsSettingsResimulationErrorCorrection& OutValue)
{
	if (!PhysicsObject)
	{
		return false;
	}

	FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead({ &PhysicsObject, 1 });

	if (const Chaos::FGeometryParticle* Particle = Interface->GetParticle(PhysicsObject))
	{
		if (!Particle->GetProxy())
		{
			return false;
		}

		auto GetSettingsHelper = [&OutValue](auto Proxy)
		{
			// Get the proxies error interpolation, create one if not already present
			if (const FProxyInterpolationError* InterpolationError = Proxy->template GetErrorInterpolationData<FProxyInterpolationError>())
			{
				// Apply the custom settings
				if (const FErrorInterpolationSettings* Settings = InterpolationError->GetErrorInterpolationSettings())
				{
					OutValue.ResimErrorCorrectionDuration = Settings->ErrorCorrectionDuration;
					OutValue.ResimErrorMaximumDistanceBeforeSnapping = Settings->MaximumErrorCorrectionBeforeSnapping;
					OutValue.ResimErrorMaximumDesyncTimeBeforeSnapping = Settings->MaximumErrorCorrectionDesyncTimeBeforeSnapping;
					OutValue.ResimErrorDirectionalDecayMultiplier = Settings->ErrorDirectionalDecayMultiplier;
					OutValue.bRenderInterpApplyExponentialDecay = Settings->bApplyExponentialDecay;
					OutValue.RenderInterpExponentialDecayLinearHalfLife = Settings->ExponentialDecayLinearHalfLife;
					OutValue.RenderInterpExponentialDecayAngularHalfLife = Settings->ExponentialDecayAngularHalfLife;
					OutValue.RenderInterpMinimumLinearThreshold = Settings->MinimumLinearThreshold;
					OutValue.RenderInterpMinimumAngularThreshold = Settings->MinimumAngularThreshold;
					return true;
				}
			}
			return false;
		};

		switch (Particle->GetProxy()->GetType())
		{
			case EPhysicsProxyType::SingleParticleProxy:
			{
				const Chaos::FSingleParticlePhysicsProxy* SPProxy = static_cast<Chaos::FSingleParticlePhysicsProxy*>(Particle->GetProxy());
				if (ensure(SPProxy))
				{
					return GetSettingsHelper(SPProxy);
				}
				break;
			}
			case EPhysicsProxyType::ClusterUnionProxy:
			{
				const Chaos::FClusterUnionPhysicsProxy* CUProxy = static_cast<Chaos::FClusterUnionPhysicsProxy*>(Particle->GetProxy());
				if (ensure(CUProxy))
				{
					return GetSettingsHelper(CUProxy);
				}
				break;
			}
			case EPhysicsProxyType::GeometryCollectionType:
			{
				const FGeometryCollectionPhysicsProxy* GCProxy = static_cast<FGeometryCollectionPhysicsProxy*>(Particle->GetProxy());
				if (ensure(GCProxy))
				{
					return GetSettingsHelper(GCProxy);
				}
				break;
			}
			default:
			{
				ensure(false);
				return false;
			}
		};
	}
	return false;
}

#pragma region // FNetworkPhysicsSettingsComponentAsync

FNetworkPhysicsSettingsComponentAsync::FNetworkPhysicsSettingsComponentAsync() : TSimCallbackObject()
	, Settings()
	, PhysicsObject(nullptr)
{}

void FNetworkPhysicsSettingsComponentAsync::OnPreSimulate_Internal()
{
	ConsumeAsyncInput();
};

void FNetworkPhysicsSettingsComponentAsync::ConsumeAsyncInput()
{
	// Receive data on PT from GT
	if (const FNetworkPhysicsSettingsAsyncInput* AsyncInput = GetConsumerInput_Internal())
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (AsyncInput->Settings.IsSet())
		{
			Settings = *AsyncInput->Settings;
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		if (AsyncInput->Settings_Internal.IsSet() && (*AsyncInput->Settings_Internal).IsValid())
		{
			Settings_Internal = (*AsyncInput->Settings_Internal).Pin();
		}

		if (AsyncInput->PhysicsObject.IsSet())
		{
			PhysicsObject = *AsyncInput->PhysicsObject;
			RegisterSettingsInPhysicsReplication();
		}
	}
}

void FNetworkPhysicsSettingsComponentAsync::RegisterSettingsInPhysicsReplication()
{
	if (Chaos::FPBDRigidsSolver* RigidsSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver()))
	{
		if (IPhysicsReplicationAsync* PhysRep = RigidsSolver->GetPhysicsReplication_Internal())
		{
			PhysRep->RegisterSettings(PhysicsObject, Settings_Internal.ToWeakPtr());
		}
	}
}

#pragma endregion // FNetworkPhysicsSettingsComponentAsync
