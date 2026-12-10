// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Tests/AutomationCommon.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::NetworkPhysicsSettings::Tests
{
	enum class EErrorCorrectionState : uint8
	{
		None = 0,
		NoProxy,
		NoInterpolationData,
		DefaultSettings,
		CustomSettings,
	};

	static EErrorCorrectionState GetErrorCorrectionState(const UPrimitiveComponent& Component)
	{
		const Chaos::FConstPhysicsObjectHandle PhysicsObject = Component.GetPhysicsObjectByName(NAME_None);
		if (!PhysicsObject)
		{
			return EErrorCorrectionState::NoProxy;
		}

		FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead(PhysicsObject);
		const Chaos::FGeometryParticle* Particle = Interface->GetParticle(PhysicsObject);
		if (!Particle || !Particle->GetProxy() || Particle->GetProxy()->GetType() != EPhysicsProxyType::SingleParticleProxy)
		{
			return EErrorCorrectionState::NoProxy;
		}

		const Chaos::FSingleParticlePhysicsProxy* Proxy = static_cast<const Chaos::FSingleParticlePhysicsProxy*>(Particle->GetProxy());
		const FProxyInterpolationError* InterpolationError = Proxy->GetErrorInterpolationData<FProxyInterpolationError>();
		if (!InterpolationError)
		{
			return EErrorCorrectionState::NoInterpolationData;
		}
		return InterpolationError->GetErrorInterpolationSettings() ? EErrorCorrectionState::CustomSettings : EErrorCorrectionState::DefaultSettings;
	}

	/** Settings is private to the data asset, so write it through reflection, as an editor or script edit does */
	static FNetworkPhysicsSettingsResimulationErrorCorrection& GetErrorCorrectionSettings(UNetworkPhysicsSettingsDataAsset& Asset)
	{
		const FStructProperty* SettingsProperty = FindFProperty<FStructProperty>(UNetworkPhysicsSettingsDataAsset::StaticClass(), TEXT("Settings"));
		check(SettingsProperty);
		return SettingsProperty->ContainerPtrToValuePtr<FNetworkPhysicsSettingsData>(&Asset)->ResimulationSettings.ResimulationErrorCorrectionSettings;
	}

	/** Spawns a movable cube that is not initialized, as in an editor world, with a registered settings component */
	static UNetworkPhysicsSettingsComponent* SpawnCubeWithSettingsComponent(UWorld& World, UStaticMeshComponent*& OutMeshComponent)
	{
		AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>();
		OutMeshComponent = Actor->GetStaticMeshComponent();
		OutMeshComponent->SetMobility(EComponentMobility::Movable);
		OutMeshComponent->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));

		UNetworkPhysicsSettingsComponent* SettingsComponent = NewObject<UNetworkPhysicsSettingsComponent>(Actor);
		Actor->AddInstanceComponent(SettingsComponent);
		SettingsComponent->RegisterComponent();
		return SettingsComponent;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSettingsErrorCorrectionOverrideTest, "System.Physics.NetworkPhysicsSettings.ErrorCorrectionOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNetworkPhysicsSettingsErrorCorrectionOverrideTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysicsSettings::Tests;

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Could not create the test world."));
		return false;
	}
	UWorld& World = *WorldWrapper.GetTestWorld();

	UNetworkPhysicsSettingsDataAsset* OverridingAsset = NewObject<UNetworkPhysicsSettingsDataAsset>();
	GetErrorCorrectionSettings(*OverridingAsset).bOverrideResimErrorInterpolationSettings = true;
	UNetworkPhysicsSettingsDataAsset* PlainAsset = NewObject<UNetworkPhysicsSettingsDataAsset>();

	{
		UStaticMeshComponent* MeshComponent = nullptr;
		UNetworkPhysicsSettingsComponent* SettingsComponent = SpawnCubeWithSettingsComponent(World, MeshComponent);
		const EErrorCorrectionState StateBefore = GetErrorCorrectionState(*MeshComponent);
		SettingsComponent->SetSettingsDataAsset(PlainAsset);
		SettingsComponent->SetSettingsDataAsset(nullptr);
		const EErrorCorrectionState StateAfter = GetErrorCorrectionState(*MeshComponent);
		TestTrue(FString::Printf(TEXT("Swapping assets that don't override leaves the proxy's error correction as it was (before %d, after %d)"), static_cast<int32>(StateBefore), static_cast<int32>(StateAfter)), StateBefore == StateAfter);
		TestTrue(TEXT("The proxy has no custom error correction settings"), StateAfter != EErrorCorrectionState::CustomSettings);
	}

	{
		UStaticMeshComponent* MeshComponent = nullptr;
		UNetworkPhysicsSettingsComponent* SettingsComponent = SpawnCubeWithSettingsComponent(World, MeshComponent);
		SettingsComponent->SetSettingsDataAsset(OverridingAsset);
		TestTrue(TEXT("An overriding asset puts custom settings on the proxy"), GetErrorCorrectionState(*MeshComponent) == EErrorCorrectionState::CustomSettings);

		GetErrorCorrectionSettings(*OverridingAsset).bOverrideResimErrorInterpolationSettings = false;
		SettingsComponent->SetSettingsDataAsset(nullptr);
		TestTrue(TEXT("Replacing the asset removes the custom settings after the asset stops overriding"), GetErrorCorrectionState(*MeshComponent) == EErrorCorrectionState::DefaultSettings);
	}

	return true;
}

#endif
