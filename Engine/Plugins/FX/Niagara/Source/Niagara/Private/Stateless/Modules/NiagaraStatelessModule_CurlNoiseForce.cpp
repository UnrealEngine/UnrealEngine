// Copyright Epic Games, Inc. All Rights Reserved.

#include "Stateless/Modules/NiagaraStatelessModule_CurlNoiseForce.h"
#include "NiagaraSimplexNoise.h"

void UNiagaraStatelessModule_CurlNoiseForce::BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const
{
	if (!IsModuleEnabled())
	{
		return;
	}

	NiagaraStateless::FPhysicsBuildData& PhysicsBuildData = BuildContext.GetTransientBuildData<NiagaraStateless::FPhysicsBuildData>();
	PhysicsBuildData.bNoiseEnabled = true;
	PhysicsBuildData.NoiseAmplitude = NoiseAmplitude;
	PhysicsBuildData.NoiseFrequency = NoiseFrequency;
	//PhysicsBuildData.NoiseTexture = NoiseTexture;
	PhysicsBuildData.NoiseMode = int32(NoiseMode);

	// Build LUT
	{
		static int32 NumChannelsToBuild = 64;
		static int32 ChannelWidth = 64;

		TArray<float> ChannelData;
		ChannelData.Reserve(NumChannelsToBuild * ChannelWidth);

		for (int32 Channel=0; Channel < NumChannelsToBuild; ++Channel)
		{
			FVector3f NoisePosition = FVector3f(FMath::RandRange(-64.0f, 64.0f), FMath::RandRange(-64.0f, 64.0f), FMath::RandRange(-64.0f, 64.0f));
			FVector3f NoiseTravel = FVector3f(FMath::RandRange(-1.0f, 1.0f), FMath::RandRange(-1.0f, 1.0f), FMath::RandRange(-1.0f, 1.0f));

			float NoiseValue = 0.0f;
			for (int32 Width=0; Width < ChannelWidth; ++Width)
			{
				//NoiseValue += FMath::RandRange(-1.0f, 1.0f);

				FNiagaraMatrix3x4 J = JacobianSimplex_ALU(NoisePosition);
				NoiseValue += J[1][2] - J[2][1];
				NoisePosition += NoiseTravel;

				ChannelData.Add(NoiseValue);
			}
		}

		PhysicsBuildData.NoiseLUTOffset			= BuildContext.AddStaticData(ChannelData);
		PhysicsBuildData.NoiseLUTNumChannel		= NumChannelsToBuild;
		PhysicsBuildData.NoiseLUTChannelWidth	= ChannelWidth;
	}
}
