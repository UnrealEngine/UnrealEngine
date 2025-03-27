// Copyright Epic Games, Inc. All Rights Reserved.

#include "FFTOceanPatchActor.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"

#include "WaterBodyActor.h"
#include "WaterBodyRiverComponent.h"
#include "WaterSplineComponent.h"
#include "WaterSubsystem.h"

#include "BakedShallowWaterSimulationComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/SplineMeshComponent.h"
#include "PhysicsEngine/ConvexElem.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/OverlapResult.h"
#include "UObject/ConstructorHelpers.h"

#include "TextureResource.h"
#include "ShallowWaterCommon.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Math/Float16Color.h"
#include "Kismet/GameplayStatics.h"
#include "Landscape.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceSubsystem.h"

AFFTOceanPatchActor::AFFTOceanPatchActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer), bIsInitialized(false)
{	
	SetHidden(false);

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		ConstructorHelpers::FObjectFinder<UNiagaraSystem> DefaultOceanPatchNiagaraSystem(TEXT("/WaterAdvanced/Niagara/Systems/Grid2D_OceanPatch.Grid2D_OceanPatch"));
		NiagaraOceanSimulation = DefaultOceanPatchNiagaraSystem.Object;
	}
}

void AFFTOceanPatchActor::PostLoad()
{
	Super::PostLoad();
}

void AFFTOceanPatchActor::Initialize(UWorld *InWorld)
{	
	bIsInitialized = false;
	
	if (NiagaraOceanSimulation)
	{

	}

	if (FFTOceanSystem == nullptr)
	{
		FFTOceanSystem = UNiagaraFunctionLibrary::SpawnSystemAtLocation(InWorld, NiagaraOceanSimulation,
			FVector(0,0,0), FRotator::ZeroRotator, FVector::OneVector, false,
			false,
			ENCPoolMethod::None, false);
		
		if (FFTOceanSystem == nullptr)
		{
			UE_LOG(LogShallowWater, Warning, TEXT("AFFTOceanPatchActor::PostLoad - Cannot spawn fft ocean system"));	
			return;
		}

		if (InWorld && InWorld->bIsWorldInitialized)
		{
			if (!FFTOceanSystem->IsRegistered())
			{
				FFTOceanSystem->RegisterComponentWithWorld(InWorld);
			}
		}
		else
		{
			UE_LOG(LogShallowWater, Warning, TEXT("AFFTOceanPatchActor::PostLoad - World not initialized"));	
			return;
		}
	}

	FFTOceanSystem->SetVisibleFlag(true);
	FFTOceanSystem->SetAsset(NiagaraOceanSimulation);

	OceanNormalRT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	OceanNormalRT->InitAutoFormat(1, 1);
	FFTOceanSystem->SetVariableTextureRenderTarget(FName("OceanNormalRT"), OceanNormalRT);
	FFTOceanSystem->Activate();

	bIsInitialized = true;
}
