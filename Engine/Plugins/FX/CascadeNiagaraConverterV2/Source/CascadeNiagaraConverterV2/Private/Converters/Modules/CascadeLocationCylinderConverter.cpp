// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeShapeLocationShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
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

		UCascadeConvScriptContext* ShapeScript = Emitter->FindOrAddModuleScript(
			TEXT("ShapeLocation"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_LocationShape)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		ShapeScript->SetParameter(TEXT("Shape Primitive"), CreateScriptInputEnum(CascadeConvPaths::Enum_ShapePrimitive, TEXT("Cylinder")));

		const bool PX = Module->Positive_X, PY = Module->Positive_Y, PZ = Module->Positive_Z;
		const bool NX = Module->Negative_X, NY = Module->Negative_Y, NZ = Module->Negative_Z;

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

		FDistributionConversionOptions Options;
		Options.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);

		ShapeScript->SetParameter(TEXT("Cylinder Radius"), CreateScriptInputForDistribution(Module->StartRadius.Distribution, Options));
		ShapeScript->SetParameter(TEXT("Cylinder Height"), CreateScriptInputForDistribution(Module->StartHeight.Distribution, Options));
		ShapeScript->SetParameter(TEXT("Cylinder Height Midpoint"), CreateScriptInputFloat(0.5f));
		ShapeScript->SetParameter(TEXT("Rotation Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_RotationMode, TEXT("Yaw / Pitch / Roll")));
		ShapeScript->SetParameter(TEXT("Yaw / Pitch / Roll"), CreateScriptInputVector(Euler));

		// Cascade restricts the spawn region per Positive/Negative XYZ; Niagara's cylinder can't express that natively.
		// Fold the shape vector into the requested octant instead (uniform-correct for local-space emitters).
		if (!(PX && PY && PZ && NX && NY && NZ))
		{
			CascadeConvShapeLocation::ApplyAxisRestrictionFold(Emitter, PX, NX, PY, NY, PZ, NZ);
			if (!Emitter->GetLocalSpace())
			{
				Emitter->LogWithTitle(
					TEXT("Cylinder location has Positive/Negative XYZ axis restrictions on a world-space emitter. The restriction is folded in simulation space, so a rotated emitter's spawn region may not match Cascade. Verify visually."),
					TEXT("Cylinder axis restriction may not match Cascade (world space)"),
					ENiagaraMessageSeverity::Warning);
			}
		}

		if (Module->SurfaceOnly)
		{
			ShapeScript->SetParameter(TEXT("Surface Only Band Thickness"), CreateScriptInputFloat(0.0f), true, true);
			ShapeScript->SetParameter(TEXT("Use Endcaps In Surface Only Mode"), CreateScriptInputBool(false));
			ShapeScript->SetParameter(TEXT("Hemicircle Internal Cap"), CreateScriptInputBool(false));
		}

		if (Module->Velocity)
		{
			UCascadeConvScriptContext* AddVelocityScript = Emitter->FindOrAddModuleScript(
				TEXT("AddCylinderVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocity), FCascadeConvScriptVersion(1, 2)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn);

			// Read the persistent Particles attribute the ShapeLocation module writes (exact radial vector, compile-safe).
			UCascadeConvScriptInput* VelocityInput = CreateScriptInputLinkedParameter(TEXT("Particles.ShapeLocation.ShapeVector"), ECascadeConvScriptInputType::Vec3);

			// Radial velocity zeroes the component along the cylinder's up axis.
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
				FDistributionConversionOptions ScaleOptions;
				ScaleOptions.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);
				UCascadeConvScriptInput* VelocityScaleInput = CreateScriptInputForDistribution(Module->VelocityScale.Distribution, ScaleOptions);

				UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
				MultiplyScript->SetParameter(TEXT("Vector"), VelocityInput);
				MultiplyScript->SetParameter(TEXT("Float"), VelocityScaleInput);
				VelocityInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Vec3);
			}

			AddVelocityScript->SetParameter(TEXT("Velocity"), VelocityInput);

			Emitter->FindOrAddModuleScript(
				TEXT("SolveForcesAndVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}

		if (!DistributionAlwaysEqualsFloat(Module->StartLocation.Distribution, 0.0f))
		{
			FDistributionConversionOptions OffsetOptions;
			OffsetOptions.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);
			UCascadeConvScriptInput* StartLocationInput = CreateScriptInputForDistribution(Module->StartLocation.Distribution, OffsetOptions);

			ShapeScript->SetParameter(TEXT("Offset Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_OffsetMode, TEXT("Default")));

			// Feed offset + coordinate space straight into the module; nothing else reads them, so no shared particle
			// attribute (whose Set would otherwise have to precede this spawn module) is needed.
			ShapeScript->SetParameter(TEXT("Offset"), StartLocationInput);
			ShapeScript->SetParameter(TEXT("Offset Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationCylinderConverter()
{
	return MakeUnique<FCascadeLocationCylinderConverter>();
}
