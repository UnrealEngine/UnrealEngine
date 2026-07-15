// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeShapeLocationShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationPrimitiveSphere.h"

class FCascadeLocationSphereConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationPrimitiveSphere::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeSphereLocationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationPrimitiveSphere* Module = CastChecked<UParticleModuleLocationPrimitiveSphere>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* ShapeScript = Emitter->FindOrAddModuleScript(
			TEXT("ShapeLocation"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_LocationShape)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		const bool PX = Module->Positive_X, PY = Module->Positive_Y, PZ = Module->Positive_Z;
		const bool NX = Module->Negative_X, NY = Module->Negative_Y, NZ = Module->Negative_Z;

		ShapeScript->SetParameter(TEXT("Shape Primitive"), CreateScriptInputEnum(CascadeConvPaths::Enum_ShapePrimitive, TEXT("Sphere")));
		ShapeScript->SetParameter(TEXT("Sphere Radius"), CreateScriptInputForDistribution(Module->StartRadius.Distribution));

		// Generate a full sphere; the Positive/Negative XYZ restriction is applied by folding the shape vector below.
		ShapeScript->SetParameter(TEXT("Hemisphere Distribution"), CreateScriptInputVec2(FVector2D(1.0, 1.0)), true, true);

		// The sphere shape can't express arbitrary octants natively; fold the shape vector into the requested octant
		// (uniform-correct for local-space emitters).
		if (!(PX && PY && PZ && NX && NY && NZ))
		{
			CascadeConvShapeLocation::ApplyAxisRestrictionFold(Emitter, PX, NX, PY, NY, PZ, NZ);
			if (!Emitter->GetLocalSpace())
			{
				Emitter->LogWithTitle(
					TEXT("Sphere location has Positive/Negative XYZ axis restrictions on a world-space emitter. The restriction is folded in simulation space, so a rotated emitter's spawn region may not match Cascade. Verify visually."),
					TEXT("Sphere axis restriction may not match Cascade (world space)"),
					ENiagaraMessageSeverity::Warning);
			}
		}

		if (Module->SurfaceOnly)
		{
			ShapeScript->SetParameter(TEXT("Sphere Surface Distribution"), CreateScriptInputFloat(1.0f), true, true);
		}

		if (Module->Velocity)
		{
			UCascadeConvScriptContext* AddVelocityScript = Emitter->FindOrAddModuleScript(
				TEXT("AddSphereVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocity), FCascadeConvScriptVersion(1, 2)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn);

			// ShapeLocation writes the pure radial shape vector to the persistent Particles attribute; read that
			// (the Particles namespace, not Output) — exact and compile-safe (no "Fail If Previously Not Set").
			UCascadeConvScriptInput* VelocityInput = CreateScriptInputLinkedParameter(TEXT("Particles.ShapeLocation.ShapeVector"), ECascadeConvScriptInputType::Vec3);

			// Cascade scales the radial velocity by VelocityScale (default 1.0), so only skip the multiply when it is the
			// identity 1.0 — a scale of 0.0 must still apply (it zeroes the velocity).
			if (!DistributionAlwaysEqualsFloat(Module->VelocityScale.Distribution, 1.0f))
			{
				FDistributionConversionOptions Options;
				Options.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);
				UCascadeConvScriptInput* VelocityScaleInput = CreateScriptInputForDistribution(Module->VelocityScale.Distribution, Options);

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
			FDistributionConversionOptions Options;
			Options.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);
			UCascadeConvScriptInput* StartLocationInput = CreateScriptInputForDistribution(Module->StartLocation.Distribution, Options);

			ShapeScript->SetParameter(TEXT("Offset Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_OffsetMode, TEXT("Default")));

			// Feed offset + coordinate space straight into the module; nothing else reads them, so no shared particle
			// attribute (whose Set would otherwise have to precede this spawn module) is needed.
			ShapeScript->SetParameter(TEXT("Offset"), StartLocationInput);
			ShapeScript->SetParameter(TEXT("Offset Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationSphereConverter()
{
	return MakeUnique<FCascadeLocationSphereConverter>();
}
