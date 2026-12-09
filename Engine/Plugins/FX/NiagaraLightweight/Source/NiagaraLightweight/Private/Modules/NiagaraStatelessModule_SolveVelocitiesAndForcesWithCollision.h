// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessEmitterDataBuildContext.h"
#include "Stateless/NiagaraStatelessParticleSimContext.h"

#include "NiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision.generated.h"

#if WITH_EDITOR
struct FNiagaraStatelessDrawDebugContext;
#endif

UENUM(meta = (PythonType))
enum class ENiagaraLightweightMaxBouncesReaction : uint8
{
	// Apply the remaining motion after the last bounce. May pass through geometry.
	Continue,
	// Halt the particle at the last bounce point.
	Stop,
	// Halt the particle and mark it dead.
	Kill,
};

UENUM(meta = (PythonType))
enum class ENiagaraLightweightCollisionSide : uint8
{
	// Particles stay inside the box (inward-facing normals).
	Inside,
	// Particles stay outside the box (outward-facing normals).
	Outside,
};

// Solve Forces And Velocity Module that can handle simple multi-plane based collision
UCLASS(Experimental, MinimalAPI, EditInlineNew, meta = (DisplayName = "Solve Forces And Velocity With Collision", ShowTopLevelCategories, NiagaraStatelessCategory = "Physics"))
class UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision : public UNiagaraStatelessModule
{
	GENERATED_BODY()

public:
	static constexpr int32 MaxCollisionPlanes = 6;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(float,				SolveWithCollision_MassScale)
		SHADER_PARAMETER(float,				SolveWithCollision_MassBias)
		SHADER_PARAMETER(float,				SolveWithCollision_DragScale)
		SHADER_PARAMETER(float,				SolveWithCollision_DragBias)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_VelocityScale)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_VelocityBias)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_WindScale)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_WindBias)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_AccelerationScale)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_AccelerationBias)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_GravityScale)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_GravityBias)
		SHADER_PARAMETER(uint32,			SolveWithCollision_ConeVelocityEnabled)
		SHADER_PARAMETER(FQuat4f,			SolveWithCollision_ConeQuat)
		SHADER_PARAMETER(float,				SolveWithCollision_ConeVelocityScale)
		SHADER_PARAMETER(float,				SolveWithCollision_ConeVelocityBias)
		SHADER_PARAMETER(float,				SolveWithCollision_ConeAngleScale)
		SHADER_PARAMETER(float,				SolveWithCollision_ConeAngleBias)
		SHADER_PARAMETER(float,				SolveWithCollision_ConeVelocityFalloff)
		SHADER_PARAMETER(uint32,			SolveWithCollision_PointVelocityEnabled)
		SHADER_PARAMETER(float,				SolveWithCollision_PointVelocityScale)
		SHADER_PARAMETER(float,				SolveWithCollision_PointVelocityBias)
		SHADER_PARAMETER(FVector3f,			SolveWithCollision_PointOrigin)
		SHADER_PARAMETER(int32,				SolveWithCollision_NumPlanes)
		SHADER_PARAMETER_ARRAY(FVector4f,	SolveWithCollision_Planes, [MaxCollisionPlanes])
		SHADER_PARAMETER(float,				SolveWithCollision_Restitution)
		SHADER_PARAMETER(float,				SolveWithCollision_Friction)
		SHADER_PARAMETER(int32,				SolveWithCollision_MaxBounces)
		SHADER_PARAMETER(uint32,			SolveWithCollision_MaxBouncesReaction)
		SHADER_PARAMETER(float,				SolveWithCollision_RestVelocity)
	END_SHADER_PARAMETER_STRUCT()

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (InlineEditConditionToggle))
	uint8 bPlane0Enabled : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (EditCondition = "bPlane0Enabled", DisableRangeDistribution, DisableCurveDistribution, DisableColorGradientDistribution))
	FNiagaraDistributionRangeVector4 Plane0 = FNiagaraDistributionRangeVector4(FVector4f(0.0f, 0.0f, 1.0f, 0.0f));

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (InlineEditConditionToggle))
	uint8 bPlane1Enabled : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (EditCondition = "bPlane1Enabled", DisableRangeDistribution, DisableCurveDistribution, DisableColorGradientDistribution))
	FNiagaraDistributionRangeVector4 Plane1 = FNiagaraDistributionRangeVector4(FVector4f(0.0f, 0.0f, 1.0f, 0.0f));

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (InlineEditConditionToggle))
	uint8 bPlane2Enabled : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (EditCondition = "bPlane2Enabled", DisableRangeDistribution, DisableCurveDistribution, DisableColorGradientDistribution))
	FNiagaraDistributionRangeVector4 Plane2 = FNiagaraDistributionRangeVector4(FVector4f(0.0f, 0.0f, 1.0f, 0.0f));

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (InlineEditConditionToggle))
	uint8 bPlane3Enabled : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (EditCondition = "bPlane3Enabled", DisableRangeDistribution, DisableCurveDistribution, DisableColorGradientDistribution))
	FNiagaraDistributionRangeVector4 Plane3 = FNiagaraDistributionRangeVector4(FVector4f(0.0f, 0.0f, 1.0f, 0.0f));

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (InlineEditConditionToggle))
	uint8 bPlane4Enabled : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (EditCondition = "bPlane4Enabled", DisableRangeDistribution, DisableCurveDistribution, DisableColorGradientDistribution))
	FNiagaraDistributionRangeVector4 Plane4 = FNiagaraDistributionRangeVector4(FVector4f(0.0f, 0.0f, 1.0f, 0.0f));

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (InlineEditConditionToggle))
	uint8 bPlane5Enabled : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Planes", meta = (EditCondition = "bPlane5Enabled", DisableRangeDistribution, DisableCurveDistribution, DisableColorGradientDistribution))
	FNiagaraDistributionRangeVector4 Plane5 = FNiagaraDistributionRangeVector4(FVector4f(0.0f, 0.0f, 1.0f, 0.0f));

	// Fraction of normal velocity retained after a bounce (0 = stick, 1 = perfectly elastic).
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Restitution = 0.5f;

	// Fraction of tangential velocity removed on contact (0 = frictionless, 1 = no sliding).
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Friction = 0.0f;

	// Number of collision iterations that can occur
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (ClampMin = "0", ClampMax = "8"))
	int32 MaxBounces = 4;

	// What to do when a particle would bounce more than MaxBounces times in a single frame.
	UPROPERTY(EditAnywhere, Category = "Collision")
	ENiagaraLightweightMaxBouncesReaction MaxBouncesReaction = ENiagaraLightweightMaxBouncesReaction::Stop;

	// Normal speed below which a contacting particle stops bouncing and slides along the plane.
	UPROPERTY(EditAnywhere, Category = "Collision", meta = (ClampMin = "0.0"))
	float RestVelocity = 5.0f;

	virtual void BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const override;
	virtual void BuildShaderParameters(FNiagaraStatelessShaderParametersBuilder& ShaderParametersBuilder) const override;
	virtual void SetShaderParameters(const FNiagaraStatelessSetShaderParameterContext& SetShaderParameterContext) const override;

#if WITH_EDITORONLY_DATA
	virtual const TCHAR* GetShaderTemplatePath() const override;
	virtual void GetOutputVariables(TArray<FNiagaraVariableBase>& OutVariables, EVariableFilter Filter) const override;
#endif
#if WITH_EDITOR
	virtual bool CanDebugDraw() const override { return true; }
	virtual void DrawDebug(const FNiagaraStatelessDrawDebugContext& DrawDebugContext) const override;
#endif

	bool IsPlaneEnabled(int32 Slot) const
	{
		const uint8 Enables[6] = { (uint8)bPlane0Enabled, (uint8)bPlane1Enabled, (uint8)bPlane2Enabled, (uint8)bPlane3Enabled, (uint8)bPlane4Enabled, (uint8)bPlane5Enabled };
		return Slot >= 0 && Slot < 6 ? Enables[Slot] != 0 : false;
	}

	const FNiagaraDistributionRangeVector4& GetPlane(int32 Slot) const
	{
		const FNiagaraDistributionRangeVector4* const Slots[6] = { &Plane0, &Plane1, &Plane2, &Plane3, &Plane4, &Plane5 };
		check(Slot >= 0 && Slot < 6);
		return *Slots[Slot];
	}

	FNiagaraDistributionRangeVector4& GetPlane(int32 Slot)
	{
		FNiagaraDistributionRangeVector4* const Slots[6] = { &Plane0, &Plane1, &Plane2, &Plane3, &Plane4, &Plane5 };
		check(Slot >= 0 && Slot < 6);
		return *Slots[Slot];
	}

	void SetPlaneEnabled(int32 Slot, bool bValue)
	{
		switch (Slot)
		{
			case 0: bPlane0Enabled = bValue; break;
			case 1: bPlane1Enabled = bValue; break;
			case 2: bPlane2Enabled = bValue; break;
			case 3: bPlane3Enabled = bValue; break;
			case 4: bPlane4Enabled = bValue; break;
			case 5: bPlane5Enabled = bValue; break;
			default: break;
		}
	}
};
