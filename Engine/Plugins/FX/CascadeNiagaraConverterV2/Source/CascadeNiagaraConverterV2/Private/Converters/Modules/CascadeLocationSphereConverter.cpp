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

		const bool PX = Module->Positive_X, PY = Module->Positive_Y, PZ = Module->Positive_Z;
		const bool NX = Module->Negative_X, NY = Module->Negative_Y, NZ = Module->Negative_Z;
		const bool bRestricted = !(PX && PY && PZ && NX && NY && NZ);

		// Prepare the StartLocation offset BEFORE the shape module so its Set (when shared) is ordered ahead of the
		// ShapeLocation module that reads it. A restricted sphere may need the fold, which reads the offset.
		const CascadeConvShapeLocation::FShapeOffset Offset = CascadeConvShapeLocation::PrepareShapeOffset(Emitter, Module->StartLocation.Distribution, Module->Velocity || bRestricted);

		UCascadeConvScriptContext* ShapeScript = CascadeConvShapeLocation::AddShapeLocationScript(Emitter);

		ShapeScript->SetParameter(TEXT("Shape Primitive"), CreateScriptInputEnum(CascadeConvPaths::Enum_ShapePrimitive, TEXT("Sphere")));
		ShapeScript->SetParameter(TEXT("Sphere Radius"), CreateScriptInputForDistribution(Module->StartRadius.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));

		// Generate a full sphere; the Positive/Negative XYZ restriction is applied by the axis mask below.
		ShapeScript->SetParameter(TEXT("Hemisphere Distribution"), CreateScriptInputVec2(FVector2D(1.0, 1.0)), true, true);

		bool bFolded = false;
		UCascadeConvScriptInput* FoldedVelocityVector = nullptr;
		if (bRestricted)
		{
			// Older module versions have no axis mask, fall back to folding the shape vector after the module
			if (ShapeScript->HasInput(TEXT("Sphere Axis")))
			{
				ShapeScript->SetParameter(TEXT("Sphere Axis"), CreateScriptInputInt(CascadeConvShapeLocation::MakeSphereAxisMask(PX, NX, PY, NY, PZ, NZ)));
			}
			else
			{
				FoldedVelocityVector = CascadeConvShapeLocation::ApplyAxisRestrictionFold(Emitter, ShapeScript, Args.RequiredModule, Offset.VelocityOffset != nullptr, Module->Velocity, PX, NX, PY, NY, PZ, NZ);
				bFolded = true;
			}
		}

		if (Module->SurfaceOnly)
		{
			ShapeScript->SetParameter(TEXT("Sphere Surface Distribution"), CreateScriptInputFloat(1.0f), true, true);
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
				TEXT("AddSphereVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocity), FCascadeConvScriptVersion(1, 2)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn);

			// Radial velocity = FixShapeVector: (ShapeVector - Offset), removing the (shared) StartLocation offset baked
			// into the shape vector. Transformed into simulation space below (VelocityScale applied first).
			UCascadeConvScriptInput* VelocityInput = FoldedVelocityVector != nullptr ? FoldedVelocityVector : CascadeConvShapeLocation::BuildRadialVelocityVector(ShapeScript, Offset.VelocityOffset, Emitter->GetLocalSpace());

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

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationSphereConverter()
{
	return MakeUnique<FCascadeLocationSphereConverter>();
}
