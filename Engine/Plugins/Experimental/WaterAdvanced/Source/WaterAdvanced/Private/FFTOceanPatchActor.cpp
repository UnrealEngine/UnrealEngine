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
	: Super(ObjectInitializer)
{	
	SetHidden(false);
}

void AFFTOceanPatchActor::PostLoad()
{
	Super::PostLoad();

	if (NiagaraOceanSimulation == nullptr)
	{
		NiagaraOceanSimulation = LoadObject<UNiagaraSystem>(nullptr, TEXT("/WaterAdvanced/Niagara/Systems/Grid2D_OceanPatch.Grid2D_OceanPatch"));
	}

	if (FFTOceanSystem == nullptr)
	{
		FFTOceanSystem = NewObject<UNiagaraComponent>(this, NAME_None, RF_Public);	
	
		if (GetWorld() && GetWorld()->bIsWorldInitialized)
		{
			if (!FFTOceanSystem->IsRegistered())
			{
				FFTOceanSystem->RegisterComponentWithWorld(GetWorld());
			}
		}
	}

	Initialize();
}

void AFFTOceanPatchActor::Initialize()
{		
	FFTOceanSystem->SetVisibleFlag(true);
	FFTOceanSystem->SetAsset(NiagaraOceanSimulation);

	OceanNormalRT = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
	OceanNormalRT->InitAutoFormat(1, 1);
	FFTOceanSystem->SetVariableTextureRenderTarget(FName("OceanNormalRT"), OceanNormalRT);
	FFTOceanSystem->ReinitializeSystem();
	FFTOceanSystem->ResetSystem();
	FFTOceanSystem->Activate();
}
