// Copyright Epic Games, Inc. All Rights Reserved.

#include "Stateless/Modules/NiagaraStatelessModule_SolveVelocitiesAndForces.h"

#include "VectorField/VectorField.h"
#include "VectorField/VectorFieldStatic.h"
#include "RHIStaticStates.h"

namespace NiagaraStatelessModuleSolveVelocitiesAndForcesPrivate
{
	struct FModuleBuiltData
	{
		NiagaraStateless::FPhysicsBuildData	PhysicsData;
		int32								PositionVariableOffset = INDEX_NONE;
		int32								VelocityVariableOffset = INDEX_NONE;
		int32								PreviousPositionVariableOffset = INDEX_NONE;
		int32								PreviousVelocityVariableOffset = INDEX_NONE;
	};

	static FVector3f IntegratePosition(float Age, float Drag, const FVector3f& Velocity, const FVector3f& Wind, const FVector3f& Acceleration)
	{
		if (Drag > 0.0001f)
		{
			const FVector3f TerminalVelocity = Acceleration / Drag + Wind;
			const FVector3f IntVelocity = Velocity - TerminalVelocity;
			const float LambdaAge = (1.0f - FMath::Exp(-(Age * Drag))) / Drag;
			return IntVelocity * LambdaAge + TerminalVelocity * Age;
		}

		// without drag, we can use the simpler formula for Newtonian motion v*t + 1/2*a*t²
		return Age * (Velocity + Wind) + 0.5f * Acceleration * Age * Age;
	}

	static void ParticleSimulate(const NiagaraStateless::FParticleSimulationContext& ParticleSimulationContext)
	{
		const FModuleBuiltData* ModuleBuiltData = ParticleSimulationContext.ReadBuiltData<FModuleBuiltData>();
		const UNiagaraStatelessModule_SolveVelocitiesAndForces::FParameters* Parameters = ParticleSimulationContext.ReadParameterNestedStruct<UNiagaraStatelessModule_SolveVelocitiesAndForces::FParameters>();

		const float* AgeData			= ParticleSimulationContext.GetParticleAge();
		const float* PreviousAgeData	= ParticleSimulationContext.GetParticlePreviousAge();
		const float InvDeltaTime		= ParticleSimulationContext.GetInvDeltaTime();

		for (uint32 i = 0; i < ParticleSimulationContext.GetNumInstances(); ++i)
		{
			const float Mass				= ParticleSimulationContext.RandomScaleBiasFloat(i, 0, Parameters->SolveVelocitiesAndForces_MassScale, Parameters->SolveVelocitiesAndForces_MassBias);
			const float Drag				= ParticleSimulationContext.RandomScaleBiasFloat(i, 1, Parameters->SolveVelocitiesAndForces_DragScale, Parameters->SolveVelocitiesAndForces_DragBias);
			FVector3f InitialVelocity		= ParticleSimulationContext.RandomScaleBiasFloat(i, 2, Parameters->SolveVelocitiesAndForces_VelocityScale, Parameters->SolveVelocitiesAndForces_VelocityBias);
			const FVector3f Wind			= ParticleSimulationContext.RandomScaleBiasFloat(i, 3, Parameters->SolveVelocitiesAndForces_WindScale, Parameters->SolveVelocitiesAndForces_WindBias);

			const float MassFactor	= 1 / (FMath::Max(Mass, UE_KINDA_SMALL_NUMBER)); // factor in mass for acceleration force
			FVector3f Acceleration	= MassFactor * ParticleSimulationContext.RandomScaleBiasFloat(i, 4, Parameters->SolveVelocitiesAndForces_AccelerationScale, Parameters->SolveVelocitiesAndForces_AccelerationBias);
			Acceleration			+= ParticleSimulationContext.RandomScaleBiasFloat(i, 41, Parameters->SolveVelocitiesAndForces_GravityScale, Parameters->SolveVelocitiesAndForces_GravityBias);

			FVector3f Position			= ParticleSimulationContext.ReadParticleVariable(ModuleBuiltData->PositionVariableOffset, i, FVector3f::ZeroVector);
			FVector3f PreviousPosition	= ParticleSimulationContext.ReadParticleVariable(ModuleBuiltData->PreviousPositionVariableOffset, i, FVector3f::ZeroVector);

			if (ModuleBuiltData->PhysicsData.bConeVelocity)
			{
				const float ConeAngle = ParticleSimulationContext.RandomScaleBiasFloat(i, 5, Parameters->SolveVelocitiesAndForces_ConeAngleScale, Parameters->SolveVelocitiesAndForces_ConeAngleBias);
				const float ConeRotation = ParticleSimulationContext.RandomFloat(i, 6) * UE_TWO_PI;
				const FVector2f scAng = FVector2f(FMath::Sin(ConeAngle), FMath::Cos(ConeAngle));
				const FVector2f scRot = FVector2f(FMath::Sin(ConeRotation), FMath::Cos(ConeRotation));
				const FVector3f Direction = FVector3f(scRot.X * scAng.X, scRot.Y * scAng.X, scAng.Y);

				float VelocityScale = ParticleSimulationContext.RandomScaleBiasFloat(i, 7, Parameters->SolveVelocitiesAndForces_ConeVelocityScale, Parameters->SolveVelocitiesAndForces_ConeVelocityBias);
				if (ModuleBuiltData->PhysicsData.bConeVelocity)
				{
					const float pf = FMath::Pow(FMath::Clamp(scAng.Y, 0.0f, 1.0f), Parameters->SolveVelocitiesAndForces_ConeVelocityFalloff * 10.0f);
					VelocityScale *= FMath::Lerp(1.0f, pf, Parameters->SolveVelocitiesAndForces_ConeVelocityFalloff);
				}

				InitialVelocity += ModuleBuiltData->PhysicsData.ConeQuat.RotateVector(Direction) * VelocityScale;
			}

			if (ModuleBuiltData->PhysicsData.bPointVelocity)
			{
				const FVector3f FallbackDir	= ParticleSimulationContext.RandomUnitFloat3(i, 8);
				const FVector3f Delta		= Position - Parameters->SolveVelocitiesAndForces_PointOrigin;
				const FVector3f Direction	= ParticleSimulationContext.SafeNormalize(Delta, FallbackDir);
				const float		VelocityScale = ParticleSimulationContext.RandomScaleBiasFloat(i, 9, Parameters->SolveVelocitiesAndForces_PointVelocityScale, Parameters->SolveVelocitiesAndForces_PointVelocityBias);

				InitialVelocity += Direction * VelocityScale;
			}

			if (ModuleBuiltData->PhysicsData.bNoiseEnabled)
			{
				//-TODO:
			}

			Position += IntegratePosition(FMath::Max(AgeData[i], UE_KINDA_SMALL_NUMBER), Drag, InitialVelocity, Wind, Acceleration);
			PreviousPosition += IntegratePosition(PreviousAgeData[i], Drag, InitialVelocity, Wind, Acceleration);

			ParticleSimulationContext.WriteParticleVariable(ModuleBuiltData->PositionVariableOffset, i, Position);
			ParticleSimulationContext.WriteParticleVariable(ModuleBuiltData->PreviousPositionVariableOffset, i, PreviousPosition);

			const FVector3f Velocity = (Position - PreviousPosition) * InvDeltaTime;
			ParticleSimulationContext.WriteParticleVariable(ModuleBuiltData->VelocityVariableOffset, i, Velocity);
			ParticleSimulationContext.WriteParticleVariable(ModuleBuiltData->PreviousVelocityVariableOffset, i, Velocity);
		}
	}
}

void UNiagaraStatelessModule_SolveVelocitiesAndForces::BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const
{
	using namespace NiagaraStatelessModuleSolveVelocitiesAndForcesPrivate;

	NiagaraStateless::FPhysicsBuildData& PhysicsBuildData = BuildContext.GetTransientBuildData<NiagaraStateless::FPhysicsBuildData>();

	FModuleBuiltData* BuiltData				= BuildContext.AllocateBuiltData<FModuleBuiltData>();
	BuiltData->PhysicsData					= PhysicsBuildData;

	const FNiagaraStatelessGlobals& StatelessGlobals = FNiagaraStatelessGlobals::Get();
	BuiltData->PositionVariableOffset				= BuildContext.FindParticleVariableIndex(StatelessGlobals.PositionVariable);
	BuiltData->VelocityVariableOffset				= BuildContext.FindParticleVariableIndex(StatelessGlobals.VelocityVariable);
	BuiltData->PreviousPositionVariableOffset		= BuildContext.FindParticleVariableIndex(StatelessGlobals.PreviousPositionVariable);
	BuiltData->PreviousVelocityVariableOffset		= BuildContext.FindParticleVariableIndex(StatelessGlobals.PreviousVelocityVariable);
		
	const bool bAttributesUsed =
		BuiltData->PositionVariableOffset != INDEX_NONE ||
		BuiltData->VelocityVariableOffset != INDEX_NONE ||
		BuiltData->PreviousPositionVariableOffset != INDEX_NONE ||
		BuiltData->PreviousVelocityVariableOffset != INDEX_NONE;

	if (bAttributesUsed)
	{
		BuildContext.AddParticleSimulationExecSimulate(&ParticleSimulate);
	}
}

void UNiagaraStatelessModule_SolveVelocitiesAndForces::BuildShaderParameters(FNiagaraStatelessShaderParametersBuilder& ShaderParametersBuilder) const
{
	ShaderParametersBuilder.AddParameterNestedStruct<FParameters>();
}

void UNiagaraStatelessModule_SolveVelocitiesAndForces::SetShaderParameters(const FNiagaraStatelessSetShaderParameterContext& SetShaderParameterContext) const
{
	using namespace NiagaraStatelessModuleSolveVelocitiesAndForcesPrivate;

	const FModuleBuiltData* ModuleBuiltData = SetShaderParameterContext.ReadBuiltData<FModuleBuiltData>();
	const NiagaraStateless::FPhysicsBuildData& PhysicsData = ModuleBuiltData->PhysicsData;

	const FNiagaraStatelessSpaceTransforms& SpaceTransforms = SetShaderParameterContext.GetSpaceTransforms();

	FParameters* Parameters = SetShaderParameterContext.GetParameterNestedStruct<FParameters>();
	SetShaderParameterContext.ConvertRangeToScaleBias(PhysicsData.MassRange, Parameters->SolveVelocitiesAndForces_MassScale, Parameters->SolveVelocitiesAndForces_MassBias);
	SetShaderParameterContext.ConvertRangeToScaleBias(PhysicsData.DragRange, Parameters->SolveVelocitiesAndForces_DragScale, Parameters->SolveVelocitiesAndForces_DragBias);

	SetShaderParameterContext.TransformVectorRangeToScaleBias(PhysicsData.VelocityRange, PhysicsData.VelocityCoordinateSpace, Parameters->SolveVelocitiesAndForces_VelocityScale, Parameters->SolveVelocitiesAndForces_VelocityBias);
	const float VelocityScale = SetShaderParameterContext.ConvertRangeToValue(PhysicsData.LinearVelocityScale);
	Parameters->SolveVelocitiesAndForces_VelocityScale *= VelocityScale;
	Parameters->SolveVelocitiesAndForces_VelocityBias  *= VelocityScale;

	SetShaderParameterContext.TransformVectorRangeToScaleBias(PhysicsData.WindRange, PhysicsData.WindCoordinateSpace, Parameters->SolveVelocitiesAndForces_WindScale, Parameters->SolveVelocitiesAndForces_WindBias);
	{
		FVector3f AccelerationScale, AccelerationBias;
		FVector3f GravityScale, GravityBias;
		SetShaderParameterContext.ConvertRangeToScaleBias(PhysicsData.AccelerationRange, AccelerationScale, AccelerationBias);
		SetShaderParameterContext.ConvertRangeToScaleBias(PhysicsData.GravityRange, GravityScale, GravityBias);
		Parameters->SolveVelocitiesAndForces_AccelerationScale	= SpaceTransforms.TransformVector(PhysicsData.AccelerationCoordinateSpace, AccelerationScale);
		Parameters->SolveVelocitiesAndForces_AccelerationBias	= SpaceTransforms.TransformVector(PhysicsData.AccelerationCoordinateSpace, AccelerationBias);
		Parameters->SolveVelocitiesAndForces_GravityScale	= SpaceTransforms.TransformVector(ENiagaraCoordinateSpace::World, GravityScale);
		Parameters->SolveVelocitiesAndForces_GravityBias	= SpaceTransforms.TransformVector(ENiagaraCoordinateSpace::World, GravityBias);
	}

	Parameters->SolveVelocitiesAndForces_ConeVelocityEnabled = PhysicsData.bConeVelocity ? 1 : 0;
	{
		Parameters->SolveVelocitiesAndForces_ConeQuat				= SpaceTransforms.TransformRotation(PhysicsData.ConeCoordinateSpace, PhysicsData.ConeQuat);
		SetShaderParameterContext.ConvertRangeToScaleBias(PhysicsData.ConeVelocityRange, Parameters->SolveVelocitiesAndForces_ConeVelocityScale, Parameters->SolveVelocitiesAndForces_ConeVelocityBias);
		Parameters->SolveVelocitiesAndForces_ConeAngleScale			= (PhysicsData.ConeOuterAngle - PhysicsData.ConeInnerAngle) * (UE_PI / 360.0f);
		Parameters->SolveVelocitiesAndForces_ConeAngleBias			= PhysicsData.ConeInnerAngle * (UE_PI / 360.0f);
		Parameters->SolveVelocitiesAndForces_ConeVelocityFalloff	= PhysicsData.ConeVelocityFalloff;
	}

	Parameters->SolveVelocitiesAndForces_PointVelocityEnabled = PhysicsData.bPointVelocity ? 1 : 0;
	{
		SetShaderParameterContext.ConvertRangeToScaleBias(PhysicsData.PointVelocityRange, Parameters->SolveVelocitiesAndForces_PointVelocityScale, Parameters->SolveVelocitiesAndForces_PointVelocityBias);
		Parameters->SolveVelocitiesAndForces_PointOrigin = SpaceTransforms.TransformPosition(PhysicsData.PointCoordinateSpace, PhysicsData.PointOrigin);
	}

	Parameters->SolveVelocitiesAndForces_NoiseEnabled = PhysicsData.bNoiseEnabled ? 1 : 0;
	if (PhysicsData.bNoiseEnabled)
	{
		Parameters->SolveVelocitiesAndForces_NoiseAmplitude			= PhysicsData.NoiseAmplitude;
		Parameters->SolveVelocitiesAndForces_NoiseFrequency			= FVector3f(PhysicsData.NoiseFrequency, PhysicsData.NoiseFrequency, PhysicsData.NoiseFrequency);
		//SetShaderParameterContext.SetTextureResource(&Parameters->SolveVelocitiesAndForces_NoiseTexture, ModuleBuildData->NoiseTexture);
		Parameters->SolveVelocitiesAndForces_NoiseMode				= PhysicsData.NoiseMode;
		Parameters->SolveVelocitiesAndForces_NoiseLUTOffset			= PhysicsData.NoiseLUTOffset;
		Parameters->SolveVelocitiesAndForces_NoiseLUTNumChannel		= PhysicsData.NoiseLUTNumChannel;
		Parameters->SolveVelocitiesAndForces_NoiseLUTChannelWidth	= PhysicsData.NoiseLUTChannelWidth;
	}

	//FVectorFieldTextureAccessor TextureAccessor(Cast<UVectorField>(PhysicsData.NoiseTexture));

	//ENQUEUE_RENDER_COMMAND(FUpdateNoiseTexture)(
	//	[Parameters, TextureAccessor](FRHICommandListImmediate& RHICmdList)
	//	{
	//		FRHITexture* NoiseTextureRHI = TextureAccessor.GetTexture();
	//		Parameters->SolveVelocitiesAndForces_NoiseTexture = NoiseTextureRHI;
	//		Parameters->SolveVelocitiesAndForces_NoiseSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();

	//		if (Parameters->SolveVelocitiesAndForces_NoiseMode < 2)
	//		{
	//			const FIntVector TextureSize = NoiseTextureRHI ? NoiseTextureRHI->GetSizeXYZ() : FIntVector(1, 1, 1);
	//			Parameters->SolveVelocitiesAndForces_NoiseFrequency.X *= 1.0f / float(TextureSize.X);
	//			Parameters->SolveVelocitiesAndForces_NoiseFrequency.Y *= 1.0f / float(TextureSize.Y);
	//			Parameters->SolveVelocitiesAndForces_NoiseFrequency.Z *= 1.0f / float(TextureSize.Z);
	//		}
	//	}
	//);
}

#if WITH_EDITORONLY_DATA
void UNiagaraStatelessModule_SolveVelocitiesAndForces::GetOutputVariables(TArray<FNiagaraVariableBase>& OutVariables) const
{
	const FNiagaraStatelessGlobals& StatelessGlobals = FNiagaraStatelessGlobals::Get();
	OutVariables.AddUnique(StatelessGlobals.PositionVariable);
	OutVariables.AddUnique(StatelessGlobals.VelocityVariable);
	OutVariables.AddUnique(StatelessGlobals.PreviousPositionVariable);
	OutVariables.AddUnique(StatelessGlobals.PreviousVelocityVariable);
}
#endif
