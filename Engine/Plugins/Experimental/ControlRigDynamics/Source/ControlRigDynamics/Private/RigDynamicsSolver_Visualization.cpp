// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsSolver.h"

#include "Engine/Engine.h"

#include "Materials/MaterialInstanceDynamic.h"

#include "Math/Color.h"

TAutoConsoleVariable<int> CVarControlRigDynamicsShowParticlesOverride(
	TEXT("ControlRig.Dynamics.ShowParticlesOverride"), -1,
	TEXT("Whether to draw particles (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowCollidersOverride(
	TEXT("ControlRig.Dynamics.ShowCollidersOverride"), -1,
	TEXT("Whether to draw colliders (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowConfinersOverride(
	TEXT("ControlRig.Dynamics.ShowConfinersOverride"), -1,
	TEXT("Whether to draw confiners (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowSkeletalConstraintsOverride(
	TEXT("ControlRig.Dynamics.ShowSkeletalConstraintsOverride"), -1,
	TEXT("Whether to draw skeletal distance constraints (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowHardConstraintsOverride(
	TEXT("ControlRig.Dynamics.ShowHardConstraintsOverride"), -1,
	TEXT("Whether to draw hard distance constraints (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowSoftConstraintsOverride(
	TEXT("ControlRig.Dynamics.ShowSoftConstraintsOverride"), -1,
	TEXT("Whether to draw soft distance constraints (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowAngleLimitsOverride(
	TEXT("ControlRig.Dynamics.ShowAngleLimitsOverride"), -1,
	TEXT("Whether to draw per-particle angle limits (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<int> CVarControlRigDynamicsShowConeLimitsOverride(
	TEXT("ControlRig.Dynamics.ShowConeLimitsOverride"), -1,
	TEXT("Whether to draw cone limits (requires visualization to be enabled). -1 uses the visualization setting, 0 forces drawing to be disabled, 1 forces it to be enabled."));

TAutoConsoleVariable<FString> CVarControlRigDynamicsParticleValueDisplayOverride(
	TEXT("ControlRig.Dynamics.ParticleValueDisplayOverride"), TEXT(""),
	TEXT("Override for the per-particle numeric overlay. Empty string uses the visualization setting; otherwise the name of an ERigDynamicsParticleValueDisplay value (None, Radius, Mass, GravityMultiplier, Strength, DampingRatio, ExtraDamping, Drag, TargetMode, AngleLimit, AngleLimitStrength). Invalid strings silently fall back to the setting."));

//======================================================================================================================
inline bool GetControlRigDynamicsShow(const bool SettingsValue, const TAutoConsoleVariable<int>& CVar)
{
	const int32 ShowOverride = CVar.GetValueOnAnyThread();
	return ShowOverride < 0 ? SettingsValue : (ShowOverride != 0);
}

//======================================================================================================================
inline ERigDynamicsParticleValueDisplay GetControlRigDynamicsParticleValueDisplay(
	ERigDynamicsParticleValueDisplay SettingsValue, const TAutoConsoleVariable<FString>& CVar)
{
	const FString OverrideString = CVar.GetValueOnAnyThread();
	if (OverrideString.IsEmpty())
	{
		return SettingsValue;
	}
	const UEnum* EnumPtr = StaticEnum<ERigDynamicsParticleValueDisplay>();
	const int64 Value = EnumPtr ? EnumPtr->GetValueByNameString(OverrideString) : INDEX_NONE;
	return Value == INDEX_NONE ? SettingsValue : static_cast<ERigDynamicsParticleValueDisplay>(Value);
}

//======================================================================================================================
namespace RigDynamicsSolverDraw
{
	const FLinearColor SimulatedParticleColor = FColor::Yellow;
	const FLinearColor KinematicParticleColor = FColor::Blue;
	const FLinearColor ColliderColor          = FColor::Red;
	const FLinearColor ConfinerColor          = FColor::Cyan;
	const FLinearColor ConstraintColor        = FColor::White;  // target/satisfied portion
	const FLinearColor StretchColor           = FColor::Green;  // over-extended portion
	const FLinearColor CompressColor          = FColor::Red;    // "needs to grow" overhang

	// Angle-limit and cone-limit cones share a primitive but use different colour families so they
	// can be told apart at a glance when both are enabled. The "exceeded" variants are red with the
	// same amount of the inside-tint channel mixed in, so each cone keeps its identity even
	// after the limit is broken.
	const FLinearColor AngleLimitInsideColor  = FLinearColor(0.7f, 1.0f, 0.7f);  // pale green
	const FLinearColor AngleLimitOutsideColor = FLinearColor(1.0f, 0.3f, 0.0f);  // red + green
	const FLinearColor ConeLimitInsideColor   = FLinearColor(0.7f, 0.7f, 1.0f);  // pale blue
	const FLinearColor ConeLimitOutsideColor  = FLinearColor(1.0f, 0.0f, 0.3f);  // red + blue

	static float GetParticlePropertyValue(
		const FRigDynamicsParticleProperties& Props, ERigDynamicsParticleValueDisplay Which)
	{
		switch (Which)
		{
		case ERigDynamicsParticleValueDisplay::Radius:             return Props.Radius;
		case ERigDynamicsParticleValueDisplay::Mass:               return Props.Mass;
		case ERigDynamicsParticleValueDisplay::GravityMultiplier:  return Props.GravityMultiplier;
		case ERigDynamicsParticleValueDisplay::Strength:           return Props.Strength;
		case ERigDynamicsParticleValueDisplay::DampingRatio:       return Props.DampingRatio;
		case ERigDynamicsParticleValueDisplay::ExtraDamping:       return Props.ExtraDamping;
		case ERigDynamicsParticleValueDisplay::Drag:               return Props.Drag;
		case ERigDynamicsParticleValueDisplay::TargetMode:         return Props.TargetMode;
		case ERigDynamicsParticleValueDisplay::AngleLimit:         return Props.AngleLimit;
		case ERigDynamicsParticleValueDisplay::AngleLimitStrength: return Props.AngleLimitStrength;
		default:                                                   return 0.0f;
		}
	}

	//==================================================================================================================
	// Draws a distance constraint between two particles, showing the target distance:
	//   Current > Target (stretched): white central segment of length Target, green extensions
	//                                 out to the particles on each side.
	//   Current < Target (compressed): white line between the particles, red extensions beyond
	//                                  each particle so total end-to-end length equals Target.
	//   |Current - Target| tiny, or Target/Current degenerate: single white line.
	static void DrawDistanceConstraintLine(
		FRigVMDrawInterface* DI, const FVector& PosA, const FVector& PosB, float TargetDistance, float Thickness)
	{
		const FVector Delta = PosB - PosA;
		const float Current = Delta.Size();

		if (TargetDistance < KINDA_SMALL_NUMBER
			|| Current < KINDA_SMALL_NUMBER
			|| FMath::Abs(Current - TargetDistance) < KINDA_SMALL_NUMBER)
		{
			DI->DrawLine(FTransform::Identity, PosA, PosB, ConstraintColor, Thickness);
			return;
		}

		const FVector Dir = Delta / Current;

		if (Current > TargetDistance)
		{
			const FVector Mid = (PosA + PosB) * 0.5f;
			const FVector HalfTargetOffset = Dir * (TargetDistance * 0.5f);
			const FVector W1 = Mid - HalfTargetOffset;
			const FVector W2 = Mid + HalfTargetOffset;
			DI->DrawLine(FTransform::Identity, PosA, W1, StretchColor, Thickness);
			DI->DrawLine(FTransform::Identity, W1, W2, ConstraintColor, Thickness);
			DI->DrawLine(FTransform::Identity, W2, PosB, StretchColor, Thickness);
		}
		else
		{
			const FVector HalfOverhang = Dir * ((TargetDistance - Current) * 0.5f);
			DI->DrawLine(FTransform::Identity, PosA - HalfOverhang, PosA, CompressColor, Thickness);
			DI->DrawLine(FTransform::Identity, PosA, PosB, ConstraintColor, Thickness);
			DI->DrawLine(FTransform::Identity, PosB, PosB + HalfOverhang, CompressColor,   Thickness);
		}
	}

	//==================================================================================================================
	template<typename TInfo, typename TConstraint>
	static void DrawConstraintSet(
		FRigVMDrawInterface*                               DI,
		const RigParticleSimulation::FSimulationState&     SimulationState,
		const FRigDynamicsSimulationSpaceState&             SimulationSpaceState,
		const TArray<TInfo>&                               Infos,
		const TArray<TConstraint>&                         Constraints,
		const float                                        Thickness)
	{
		const int32 NumConstraints = Constraints.Num();
		for (int32 Index = 0; Index < NumConstraints; ++Index)
		{
			const TInfo& Info = Infos[Index];
			const FVector A = SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(
				SimulationState.Particles[Info.ParentIndex].Position);
			const FVector B = SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(
				SimulationState.Particles[Info.ChildIndex].Position);
			DrawDistanceConstraintLine(DI, A, B, Constraints[Index].TargetDistance, Thickness);
		}
	}

	//==================================================================================================================
	// Draws a wireframe cone representing an angle limit. Apex is at the parent, axis is along
	// TargetDir, and the cone's slant (apex-to-rim) equals the current bone length so the child
	// particle sits exactly on the rim when its direction is at the limit. Valid for all angles
	// from 0 to 180 degrees; the mouth slides back past the apex for angles > 90 (the "cone"
	// points backwards), which is visually ambiguous but well-defined. Drawn in InsideColor when
	// the current bone direction is within the limit, OutsideColor when it has swung outside.
	static void DrawAngleLimit(
		FRigVMDrawInterface* DI,
		const FVector&       ParentPos,
		const FVector&       ChildPos,
		const FVector&       TargetDir,
		const float          CosAngleLimit,
		const float          SinAngleLimit,
		const float          Thickness,
		const int32          NumSides,
		const FLinearColor&  InsideColor,
		const FLinearColor&  OutsideColor)
	{
		const FVector Bone = ChildPos - ParentPos;
		const float BoneLength = Bone.Size();
		if (BoneLength < KINDA_SMALL_NUMBER)
		{
			return;  // Colocated; no current direction to compare.
		}

		const FVector CurrentDir = Bone / BoneLength;
		const bool bInside = FVector::DotProduct(CurrentDir, TargetDir) >= CosAngleLimit;
		const FLinearColor& Color = bInside ? InsideColor : OutsideColor;

		// Orthonormal basis around TargetDir.
		const FVector UpGuess = (FMath::Abs(TargetDir.Z) < 0.9f)
			? FVector(0.0f, 0.0f, 1.0f) : FVector(1.0f, 0.0f, 0.0f);
		const FVector Perp1 = FVector::CrossProduct(TargetDir, UpGuess).GetSafeNormal();
		const FVector Perp2 = FVector::CrossProduct(TargetDir, Perp1);

		// Slant = BoneLength. Mouth centre is BoneLength*cos(α) along the axis (negative for α>90°),
		// mouth radius is BoneLength*sin(α). Well-defined for the full 0..180° range.
		const FVector MouthCenter = ParentPos + TargetDir * (BoneLength * CosAngleLimit);
		const float MouthRadius = BoneLength * SinAngleLimit;

		TArray<FVector, TInlineAllocator<32>> MouthPoints;
		MouthPoints.Reserve(NumSides);
		for (int32 I = 0; I < NumSides; ++I)
		{
			const float T = (2.0f * PI * I) / NumSides;
			const FVector Offset = (Perp1 * FMath::Cos(T) + Perp2 * FMath::Sin(T)) * MouthRadius;
			MouthPoints.Add(MouthCenter + Offset);
		}

		// Perimeter ring.
		for (int32 I = 0; I < NumSides; ++I)
		{
			const int32 J = (I + 1) % NumSides;
			DI->DrawLine(FTransform::Identity, MouthPoints[I], MouthPoints[J], Color, Thickness);
		}

		// Radial lines from apex. Cap at 8 to avoid a spiderweb on fine details.
		const int32 NumRadialLines = FMath::Min(NumSides, 8);
		for (int32 I = 0; I < NumRadialLines; ++I)
		{
			const int32 Idx = (I * NumSides) / NumRadialLines;
			DI->DrawLine(FTransform::Identity, ParentPos, MouthPoints[Idx], Color, Thickness);
		}
	}
}

//======================================================================================================================
void FRigDynamicsSolver::Draw(
	FRigVMDrawInterface*                     DI,
	const URigHierarchy&                     Hierarchy,
	const UWorld*                            DebugWorld,
	const FRigDynamicsVisualizationSettings& VisualizationSettings) const
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RigDynamics_Draw);

	if (!DI)
	{
		return;
	}

	// Draw colliders at their current positions, converting from simulation space to component space
	if (GetControlRigDynamicsShow(VisualizationSettings.bShowColliders, CVarControlRigDynamicsShowCollidersOverride))
	{
		for (const RigParticleSimulation::FShapeCollection& Collider : SimulationState.Colliders)
		{
			for (const RigParticleSimulation::FPlaneShape& PlaneShape : Collider.PlaneShapes)
			{
				if (GEngine && GEngine->ConstraintLimitMaterialPrismatic)
				{
					DI->DrawPlane(
						SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(PlaneShape.TM * Collider.TM),
						FVector2D(PlaneShape.Extents * 0.5f), RigDynamicsSolverDraw::ColliderColor, true,
						RigDynamicsSolverDraw::ColliderColor,
						GEngine->ConstraintLimitMaterialPrismatic->GetRenderProxy());
				}
			}
			for (const RigParticleSimulation::FBoxShape& BoxShape : Collider.BoxShapes)
			{
				DI->DrawBox(
					SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(BoxShape.TM * Collider.TM),
					FTransform(FQuat::Identity, FVector::ZeroVector, FVector(BoxShape.Extents)),
					RigDynamicsSolverDraw::ColliderColor, VisualizationSettings.LineThickness);
			}
			for (const RigParticleSimulation::FCapsuleShape& CapsuleShape : Collider.CapsuleShapes)
			{
				const FTransform ShapeTM =
					SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(CapsuleShape.TM * Collider.TM);
				if (CapsuleShape.Length < KINDA_SMALL_NUMBER)
				{
					DI->DrawSphere(ShapeTM, FTransform(), CapsuleShape.Radius,
						RigDynamicsSolverDraw::ColliderColor, VisualizationSettings.LineThickness,
						VisualizationSettings.ShapeDetail);
				}
				else
				{
					DI->DrawCapsule(ShapeTM, FTransform(), CapsuleShape.Radius, CapsuleShape.Length,
						RigDynamicsSolverDraw::ColliderColor, VisualizationSettings.LineThickness,
						VisualizationSettings.ShapeDetail);
				}
			}
		}
	}

	// Draw confiners. Shape layout mirrors colliders; the distinct colour marks them as
	// containment volumes (particles are pushed inside them rather than outside).
	if (GetControlRigDynamicsShow(VisualizationSettings.bShowConfiners, CVarControlRigDynamicsShowConfinersOverride))
	{
		for (const RigParticleSimulation::FShapeCollection& Confiner : SimulationState.Confiners)
		{
			for (const RigParticleSimulation::FPlaneShape& PlaneShape : Confiner.PlaneShapes)
			{
				if (GEngine && GEngine->ConstraintLimitMaterialPrismatic)
				{
					DI->DrawPlane(
						SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(PlaneShape.TM * Confiner.TM),
						FVector2D(PlaneShape.Extents * 0.5f), RigDynamicsSolverDraw::ConfinerColor,
						true, RigDynamicsSolverDraw::ConfinerColor, 
						GEngine->ConstraintLimitMaterialPrismatic->GetRenderProxy());
				}
			}
			for (const RigParticleSimulation::FBoxShape& BoxShape : Confiner.BoxShapes)
			{
				DI->DrawBox(
					SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(BoxShape.TM * Confiner.TM),
					FTransform(FQuat::Identity, FVector::ZeroVector, FVector(BoxShape.Extents)),
					RigDynamicsSolverDraw::ConfinerColor, VisualizationSettings.LineThickness);
			}
			for (const RigParticleSimulation::FCapsuleShape& CapsuleShape : Confiner.CapsuleShapes)
			{
				const FTransform ShapeTM =
					SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(CapsuleShape.TM * Confiner.TM);
				if (CapsuleShape.Length < KINDA_SMALL_NUMBER)
				{
					DI->DrawSphere(ShapeTM, FTransform(), CapsuleShape.Radius,
						RigDynamicsSolverDraw::ConfinerColor, VisualizationSettings.LineThickness,
						VisualizationSettings.ShapeDetail);
				}
				else
				{
					DI->DrawCapsule(ShapeTM, FTransform(), CapsuleShape.Radius, CapsuleShape.Length,
						RigDynamicsSolverDraw::ConfinerColor, VisualizationSettings.LineThickness,
						VisualizationSettings.ShapeDetail);
				}
			}
		}
	}

	// Distance constraints (skeletal/hard/soft).
	if (GetControlRigDynamicsShow(
		VisualizationSettings.bShowSkeletalConstraints, CVarControlRigDynamicsShowSkeletalConstraintsOverride))
	{
		RigDynamicsSolverDraw::DrawConstraintSet(
			DI, SimulationState, SimulationSpaceState, SimulationState.SkeletalConstraintInfos,
			SimulationState.SkeletalConstraints, VisualizationSettings.LineThickness);
	}
	if (GetControlRigDynamicsShow(
		VisualizationSettings.bShowHardConstraints, CVarControlRigDynamicsShowHardConstraintsOverride))
	{
		RigDynamicsSolverDraw::DrawConstraintSet(
			DI, SimulationState, SimulationSpaceState, SimulationState.HardDistanceConstraintInfos,
			SimulationState.HardDistanceConstraints, VisualizationSettings.LineThickness);
	}
	if (GetControlRigDynamicsShow(
		VisualizationSettings.bShowSoftConstraints, CVarControlRigDynamicsShowSoftConstraintsOverride))
	{
		RigDynamicsSolverDraw::DrawConstraintSet(
			DI, SimulationState, SimulationSpaceState, SimulationState.SoftDistanceConstraintInfos,
			SimulationState.SoftDistanceConstraints, VisualizationSettings.LineThickness);
	}

	if (GetControlRigDynamicsShow(
		VisualizationSettings.bShowAngleLimits, CVarControlRigDynamicsShowAngleLimitsOverride))
	{
		const int32 NumParticles = SimulationState.Particles.Num();
		for (int32 Index = 0; Index < NumParticles; ++Index)
		{
			const RigParticleSimulation::FParticleInfo& Info = SimulationState.ParticleInfos[Index];
			if (Info.ParentParticleIndex == INDEX_NONE)
			{
				continue;
			}

			const RigParticleSimulation::FParticleTarget& Target = SimulationState.ParticleTargets[Index];
			if (Target.AngleLimitCompliance <= 0.0f)
			{
				continue;
			}

			const RigParticleSimulation::FSimVector& SimParent =
				SimulationState.Particles[Info.ParentParticleIndex].Position;
			const FVector ParentPos = SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(SimParent);
			const FVector ChildPos  = SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(
				SimulationState.Particles[Index].Position);

			// Sim->component is a rigid transform, so offset the parent by the unit target direction,
			// convert, and take the delta to get the component-space direction.
			const FVector ParentPlusDirCS = SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(
				SimParent + Target.TargetDirectionFromParent);
			const FVector TargetDirCS = (ParentPlusDirCS - ParentPos).GetSafeNormal();

			RigDynamicsSolverDraw::DrawAngleLimit(
				DI, ParentPos, ChildPos, TargetDirCS, Target.CosAngleLimit, Target.SinAngleLimit,
				VisualizationSettings.LineThickness, VisualizationSettings.ShapeDetail,
				RigDynamicsSolverDraw::AngleLimitInsideColor, RigDynamicsSolverDraw::AngleLimitOutsideColor);
		}
	}

	// Cone limits (triple-particle grandparent/parent/child angular constraint). Apex at the parent,
	// axis along the incoming bone direction (grandparent->parent), slant = current parent->child
	// length so the child sits exactly on the rim when its direction is at the limit.
	if (GetControlRigDynamicsShow(
		VisualizationSettings.bShowConeLimits, CVarControlRigDynamicsShowConeLimitsOverride))
	{
		const int32 NumConeLimits = SimulationState.ConeLimits.Num();
		for (int32 Index = 0; Index < NumConeLimits; ++Index)
		{
			const RigParticleSimulation::FConeLimitInfo& Info = SimulationState.ConeLimitInfos[Index];
			const RigParticleSimulation::FConeLimit&     ConeLimit = SimulationState.ConeLimits[Index];

			const RigParticleSimulation::FSimVector& SimGrandparent =
				SimulationState.Particles[Info.GrandparentIndex].Position;
			const RigParticleSimulation::FSimVector& SimParent =
				SimulationState.Particles[Info.ParentIndex].Position;

			const FVector GrandparentPos =
				SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(SimGrandparent);
			const FVector ParentPos =
				SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(SimParent);
			const FVector ChildPos = SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(
				SimulationState.Particles[Info.ChildIndex].Position);

			const FVector IncomingBone = ParentPos - GrandparentPos;
			const float   IncomingLen  = IncomingBone.Size();
			if (IncomingLen < KINDA_SMALL_NUMBER)
			{
				continue;  // Grandparent and parent colocated; no axis to draw against.
			}
			const FVector TargetDirCS = IncomingBone / IncomingLen;

			const float CosAngle = FMath::Cos(ConeLimit.Angle);
			const float SinAngle = FMath::Sin(ConeLimit.Angle);

			RigDynamicsSolverDraw::DrawAngleLimit(
				DI, ParentPos, ChildPos, TargetDirCS, CosAngle, SinAngle,
				VisualizationSettings.LineThickness, VisualizationSettings.ShapeDetail,
				RigDynamicsSolverDraw::ConeLimitInsideColor, RigDynamicsSolverDraw::ConeLimitOutsideColor);
		}
	}

	if (GetControlRigDynamicsShow(VisualizationSettings.bShowParticles, CVarControlRigDynamicsShowParticlesOverride))
	{
		const int32 NumParticles = SimulationState.Particles.Num();
		for (int32 Index = 0; Index != NumParticles; ++Index)
		{
			const RigParticleSimulation::FParticle& Particle = SimulationState.Particles[Index];
			const RigParticleSimulation::FParticleCollider& ParticleCollider = SimulationState.ParticleColliders[Index];

			FTransform ParticleComponentTM = Hierarchy.GetGlobalTransform(
				ParticleOwnerComponents[Index].GetElementKey());
			ParticleComponentTM.SetTranslation(
				SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(Particle.Position));

			DI->DrawSphere(
				ParticleComponentTM, FTransform(), ParticleCollider.Radius, Particle.InvMass != 0.0f 
				? RigDynamicsSolverDraw::SimulatedParticleColor : RigDynamicsSolverDraw::KinematicParticleColor,
				VisualizationSettings.LineThickness, VisualizationSettings.ShapeDetail);
		}
	}

	const ERigDynamicsParticleValueDisplay EffectiveValueDisplay =
		GetControlRigDynamicsParticleValueDisplay(
			VisualizationSettings.ParticleValueDisplay, CVarControlRigDynamicsParticleValueDisplayOverride);

	if (EffectiveValueDisplay != ERigDynamicsParticleValueDisplay::None)
	{
		const int32 NumParticles = SimulationState.Particles.Num();
		for (int32 Index = 0; Index != NumParticles; ++Index)
		{
			const FRigDynamicsParticleComponent* ParticleComponent =
				GetParticle(Hierarchy, ParticleOwnerComponents[Index].GetComponentKey());
			if (!ParticleComponent)
			{
				continue;
			}

			const float Value = RigDynamicsSolverDraw::GetParticlePropertyValue(
				ParticleComponent->ParticleProperties, EffectiveValueDisplay);

			const RigParticleSimulation::FParticle& Particle = SimulationState.Particles[Index];
			const FVector ComponentSpacePos =
				SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(Particle.Position);

			DI->DrawText(
				FTransform::Identity, ComponentSpacePos, FString::Printf(TEXT("%.2f"), Value), FLinearColor::White);
		}
	}
}

