// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stateless/NiagaraStatelessEmitterData.h"
#include "Stateless/NiagaraStatelessEmitterTemplate.h"
#include "Stateless/NiagaraStatelessParticleSimExecData.h"
#include "Stateless/NiagaraStatelessSimulationShader.h"

#include "Engine/Engine.h"
#include "Misc/App.h"

FNiagaraStatelessEmitterData::~FNiagaraStatelessEmitterData()
{
	check(IsInRenderingThread());
	StaticDataBufferGpu.Release();

	if (ParticleSimExecData)
	{
		delete ParticleSimExecData;
		ParticleSimExecData = nullptr;
	}
}

void FNiagaraStatelessEmitterData::InitRenderResources()
{
	// Only the GPU path reads the buffer, and HasComputeShader keeps data built here off it. A process that has not
	// brought up an RHI has nothing to create the buffer with.
	if (!FApp::CanEverRender())
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(InitNiagaraStatelessEmitterData)
	(
		[this](FRHICommandListImmediate& RHICmdList)
		{
			StaticDataBufferGpu.InitializeWithData(RHICmdList, TEXT("NiagaraStatelessEmitterData_StaticDataBuffer"), StaticDataBufferCpu.Num(), EBufferUsageFlags::Static,
				[this](FRHIBufferInitializer& Initializer)
				{
					Initializer.WriteData(StaticDataBufferCpu.GetData(), StaticDataBufferCpu.Num());
				});
		}
	);
}

bool FNiagaraStatelessEmitterData::HasComputeShader() const
{
	return FApp::CanEverRender() && EmitterTemplate && EmitterTemplate->HasComputeShader();
}

const FShaderParametersMetadata* FNiagaraStatelessEmitterData::GetShaderParametersMetadata() const
{
	check(EmitterTemplate);
	return EmitterTemplate->GetShaderParametersMetadata();
}

//float FNiagaraStatelessEmitterData::CalculateCompletionAge(int32 InRandomSeed, TConstArrayView<FNiagaraStatelessRuntimeSpawnInfo> RuntimeSpawnInfos) const
//{
//	float CompletionAge = -1.0f;
//	//for (const FNiagaraStatelessSpawnInfo& SpawnInfo : SpawnInfos)
//	//{
//	//	CompletionAge = FMath::Max(CompletionAge, SpawnInfo.AgeEnd);
//	//}
//
//	return CompletionAge >= 0.0f ? CompletionAge + LifetimeRange.Y : 0.0f;
//}

uint32 FNiagaraStatelessEmitterData::CalculateActiveParticles(int32 InRandomSeed, TConstArrayView<FNiagaraStatelessRuntimeSpawnInfo> RuntimeSpawnInfos, TOptional<float> Age, TArray<FNiagaraStatelessSpawnInfoGpuData>* OutGpuSpawnData) const
{
	uint32	TotalActiveParticles = 0;

	if (OutGpuSpawnData)
	{
		OutGpuSpawnData->Reset(RuntimeSpawnInfos.Num());
	}

	for (const FNiagaraStatelessRuntimeSpawnInfo& SpawnInfo : RuntimeSpawnInfos)
	{
		const bool bIsValidForAge = !Age.IsSet() || (Age.GetValue() >= SpawnInfo.SpawnTimeStart && Age.GetValue() < SpawnInfo.SpawnTimeEnd + SpawnInfo.LifetimeMax);
		if (bIsValidForAge == false)
		{
			continue;
		}

		uint32	NumActive		= SpawnInfo.Amount;
		uint32	ParticleOffset	= 0;
		float	SpawnRate		= 0.0f;
		float	SpawnTimeStart	= SpawnInfo.SpawnTimeStart;
		switch (SpawnInfo.Type)
		{
			case ENiagaraStatelessSpawnInfoType::Burst:
				break;

			case ENiagaraStatelessSpawnInfoType::Rate:
				// If the age is set we can make a narrowed number of active particles calculation
				if (Age.IsSet())
				{
					const uint32 MaxActive = SpawnInfo.Amount;
					ParticleOffset = FMath::FloorToInt(FMath::Max(Age.GetValue() - SpawnInfo.SpawnTimeStart - SpawnInfo.LifetimeMax, 0.0f) * SpawnInfo.Rate);
					ParticleOffset = FMath::Min(ParticleOffset, MaxActive);
					NumActive = FMath::FloorToInt(FMath::Max(Age.GetValue() - SpawnInfo.SpawnTimeStart, 0.0f) * SpawnInfo.Rate);
					NumActive = FMath::Min(NumActive, MaxActive);
					NumActive -= ParticleOffset;
				}
				SpawnRate = 1.0f / SpawnInfo.Rate;
				SpawnTimeStart += SpawnRate;
				break;

			default:
				checkNoEntry();
				break;
		}

		if (NumActive == 0)
		{
			continue;
		}

		if (OutGpuSpawnData)
		{
			FNiagaraStatelessSpawnInfoGpuData& OutData = OutGpuSpawnData->AddDefaulted_GetRef();
			OutData.NumActive		= NumActive;
			OutData.ParticleOffset	= ParticleOffset;
			OutData.UniqueOffset	= SpawnInfo.UniqueOffset;
			OutData.Time			= SpawnTimeStart;
			OutData.Rate			= SpawnRate;
			OutData.Probability		= SpawnInfo.Probability;
			OutData.LifetimeScale	= SpawnInfo.LifetimeMax - SpawnInfo.LifetimeMin;
			OutData.LifetimeBias	= SpawnInfo.LifetimeMin;
		}
		TotalActiveParticles += NumActive;
	}

	return TotalActiveParticles;
}

