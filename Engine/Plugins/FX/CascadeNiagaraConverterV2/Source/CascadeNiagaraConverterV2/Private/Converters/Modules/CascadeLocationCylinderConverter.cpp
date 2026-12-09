// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeShapeLocationShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationPrimitiveCylinder.h"

class FCascadeLocationCylinderConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationPrimitiveCylinder::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeCylinderLocationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationPrimitiveCylinder* Module = CastChecked<UParticleModuleLocationPrimitiveCylinder>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		const bool PX = Module->Positive_X, PY = Module->Positive_Y, PZ = Module->Positive_Z;
		const bool NX = Module->Negative_X, NY = Module->Negative_Y, NZ = Module->Negative_Z;

		// Cascade restricts the spawn region per Positive/Negative XYZ; Niagara's cylinder can't express that natively.
		// Fold the shape vector into the requested octant instead (uniform-correct for local-space emitters).
		const bool bFolded = !(PX && PY && PZ && NX && NY && NZ);

		// Prepare the StartLocation offset BEFORE the shape module so its Set (when shared) is ordered ahead of the
		// ShapeLocation module that reads it.
		const CascadeConvShapeLocation::FShapeOffset Offset = CascadeConvShapeLocation::PrepareShapeOffset(Emitter, Module->StartLocation.Distribution, Module->Velocity || bFolded);

		UCascadeConvScriptContext* ShapeScript = CascadeConvShapeLocation::AddShapeLocationScript(Emitter);

		ShapeScript->SetParameter(TEXT("Shape Primitive"), CreateScriptInputEnum(CascadeConvPaths::Enum_ShapePrimitive, TEXT("Cylinder")));

		// OwnerRotation is not reflected correctly in Axis Angle, so orient the cylinder height axis via Yaw/Pitch/Roll.
		FVector Euler(0.0, 0.0, 0.0);
		switch (Module->HeightAxis)
		{
		case PMLPC_HEIGHTAXIS_X: Euler.Y = 0.25; break;
		case PMLPC_HEIGHTAXIS_Y: Euler.Z = 0.25; break;
		case PMLPC_HEIGHTAXIS_Z: break;
		default:
			Emitter->Log(TEXT("Failed to get valid height axis from cylinder location module!"), ENiagaraMessageSeverity::Error);
			return;
		}

		ShapeScript->SetParameter(TEXT("Cylinder Radius"), CreateScriptInputForDistribution(Module->StartRadius.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		ShapeScript->SetParameter(TEXT("Cylinder Height"), CreateScriptInputForDistribution(Module->StartHeight.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		ShapeScript->SetParameter(TEXT("Cylinder Height Midpoint"), CreateScriptInputFloat(0.5f));
		ShapeScript->SetParameter(TEXT("Rotation Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_RotationMode, TEXT("Yaw / Pitch / Roll")));
		ShapeScript->SetParameter(TEXT("Yaw / Pitch / Roll"), CreateScriptInputVector(Euler));

		UCascadeConvScriptInput* FoldedVelocityVector = nullptr;
		if (bFolded)
		{
			FoldedVelocityVector = CascadeConvShapeLocation::ApplyAxisRestrictionFold(Emitter, ShapeScript, Args.RequiredModule, Offset.VelocityOffset != nullptr, Module->Velocity, PX, NX, PY, NY, PZ, NZ);
		}

		// Cascade counts every zero-height sample as a cap hit, which fills the disc.
		if (Module->SurfaceOnly && !DistributionAlwaysEqualsFloat(Module->StartHeight.Distribution, 0.0f))
		{
			ShapeScript->SetParameter(TEXT("Surface Only Band Thickness"), CreateScriptInputFloat(0.0f), true, true);
			ShapeScript->SetParameter(TEXT("Use Endcaps In Surface Only Mode"), CreateScriptInputBool(false));
			ShapeScript->SetParameter(TEXT("Hemicircle Internal Cap"), CreateScriptInputBool(false));
		}

		// Apply the prepared offset to the shape module (config only; the Set was already emitted before the module).
		CascadeConvShapeLocation::ApplyShapeOffset(ShapeScript, Offset);
		if (!bFolded)
		{
			CascadeConvShapeLocation::ApplyEmitterRotation(Emitter, ShapeScript, Args.RequiredModule);
		}

		if (Module->Velocity)
		{
			UCascadeConvScriptContext* AddVelocityScript = Emitter->AddUniqueModuleScript(
				TEXT("AddCylinderVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocity), FCascadeConvScriptVersion(1, 2)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn);

			// Radial velocity = FixShapeVector: (ShapeVector - Offset), removing the (shared) StartLocation offset baked
			// into the shape vector. Transformed into simulation space below (up-axis mask/VelocityScale applied first).
			UCascadeConvScriptInput* VelocityInput = FoldedVelocityVector != nullptr ? FoldedVelocityVector : CascadeConvShapeLocation::BuildRadialVelocityVector(ShapeScript, Offset.VelocityOffset, Emitter->GetLocalSpace());

			// Radial velocity zeroes the component along the cylinder's up axis, in the emitter's frame as Cascade does.
			if (Module->RadialVelocity)
			{
				FVector Mask(1.0, 1.0, 1.0);
				switch (Module->HeightAxis)
				{
				case PMLPC_HEIGHTAXIS_X: Mask = FVector(0.0, 1.0, 1.0); break;
				case PMLPC_HEIGHTAXIS_Y: Mask = FVector(1.0, 0.0, 1.0); break;
				case PMLPC_HEIGHTAXIS_Z: Mask = FVector(1.0, 1.0, 0.0); break;
				default: break;
				}

				UCascadeConvScriptContext* MaskScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
				MaskScript->SetParameter(TEXT("A"), VelocityInput);
				MaskScript->SetParameter(TEXT("B"), CreateScriptInputVector(Mask));
				VelocityInput = CreateScriptInputDynamic(MaskScript, ECascadeConvScriptInputType::Vec3);
			}

			// Cascade scales the radial velocity by VelocityScale (default 1.0), so only skip the multiply when it is the
			// identity 1.0 — a scale of 0.0 must still apply (it zeroes the velocity).
			if (!DistributionAlwaysEqualsFloat(Module->VelocityScale.Distribution, 1.0f))
			{
				UCascadeConvScriptInput* VelocityScaleInput = CreateScriptInputForDistribution(Module->VelocityScale.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);

				UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
				MultiplyScript->SetParameter(TEXT("Vector"), VelocityInput);
				MultiplyScript->SetParameter(TEXT("Float"), VelocityScaleInput);
				VelocityInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Vec3);
			}

			AddVelocityScript->SetParameter(TEXT("Velocity"), Utils::TransformLocalToSimulation(Utils::RotateByEmitterRotation(VelocityInput, Args.RequiredModule)));
			if (!Emitter->GetLocalSpace())
			{
				// The velocity is already in simulation space; Add Velocity would rotate it by the owner again.
				AddVelocityScript->SetParameter(TEXT("Rotation Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
			}

			Emitter->FindOrAddModuleScript(
				TEXT("SolveForcesAndVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationCylinderConverter()
{
	return MakeUnique<FCascadeLocationCylinderConverter>();
}
