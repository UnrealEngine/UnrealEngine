// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CascadeConvLWEClassifier.h"

#include "Conversion/CascadeNiagaraDistributions.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModule.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataBase.h"

namespace CascadeConvLWE
{
	const TCHAR* VerdictToString(EVerdict Verdict)
	{
		switch (Verdict)
		{
		case EVerdict::Eligible:    return TEXT("ELIGIBLE");
		case EVerdict::Partial:     return TEXT("PARTIAL");
		case EVerdict::NeedsReview: return TEXT("NEEDS-REVIEW");
		default:                    return TEXT("BLOCKED");
		}
	}

	EVerdict Worse(EVerdict A, EVerdict B)
	{
		return static_cast<EVerdict>(FMath::Max(static_cast<uint8>(A), static_cast<uint8>(B)));
	}

	static EVerdict ClassifyModule(const FString& InClassName, FString& OutReason)
	{
		// Normalize away the "_Seeded" variants so both map to the same base behaviour.
		FString Name = InClassName;
		Name.RemoveFromEnd(TEXT("_Seeded"));

		// Modules with a direct stateless-palette equivalent.
		static const TSet<FString> Eligible = {
			TEXT("ParticleModuleRequired"), TEXT("ParticleModuleSpawn"), TEXT("ParticleModuleLifetime"),
			TEXT("ParticleModuleColor"), TEXT("ParticleModuleColorOverLife"), TEXT("ParticleModuleColorScaleOverLife"),
			TEXT("ParticleModuleSize"), TEXT("ParticleModuleSizeMultiplyLife"), TEXT("ParticleModuleSizeScale"), TEXT("ParticleModuleSizeScaleBySpeed"),
			TEXT("ParticleModuleVelocity"), TEXT("ParticleModuleVelocityOverLifetime"), TEXT("ParticleModuleVelocityCone"),
			TEXT("ParticleModuleAcceleration"), TEXT("ParticleModuleAccelerationConstant"), TEXT("ParticleModuleAccelerationOverLifetime"), TEXT("ParticleModuleAccelerationDrag"),
			TEXT("ParticleModuleRotation"), TEXT("ParticleModuleRotationRate"), TEXT("ParticleModuleRotationOverLifetime"), TEXT("ParticleModuleRotationRateMultiplyLife"),
			TEXT("ParticleModuleMeshRotation"), TEXT("ParticleModuleMeshRotationRate"), TEXT("ParticleModuleMeshRotationRateOverLife"), TEXT("ParticleModuleMeshRotationRateMultiplyLife"),
			TEXT("ParticleModuleLocation"), TEXT("ParticleModuleLocationWorldOffset"), TEXT("ParticleModuleLocationPrimitiveSphere"), TEXT("ParticleModuleLocationPrimitiveCylinder"),
			TEXT("ParticleModuleSubUV"), TEXT("ParticleModuleSubUVMovie"), TEXT("ParticleModuleOrientationAxisLock"),
			TEXT("ParticleModuleCameraOffset"), TEXT("ParticleModuleKillBox"), TEXT("ParticleModuleParameterDynamic"),
			TEXT("ParticleModuleLight"), TEXT("ParticleModuleMeshMaterial")
		};
		// Maps, but with a semantic caveat (approximation or reduced fidelity in the stateless pipeline).
		static const TMap<FString, FString> Partial = {
			{ TEXT("ParticleModuleOrbit"),                 TEXT("RotateAroundPoint approximates orbit; chained orbit semantics differ") },
			{ TEXT("ParticleModuleKillHeight"),            TEXT("no stateless plane-kill; KillBox only approximates an infinite half-space") },
			{ TEXT("ParticleModulePivotOffset"),           TEXT("pivot handled via InitializeParticle; verify") },
			{ TEXT("ParticleModuleCollision"),             TEXT("SolveVelocitiesAndForcesWithCollision; collision modes are reduced") },
			{ TEXT("ParticleModuleCollisionGPU"),          TEXT("SolveVelocitiesAndForcesWithCollision; collision modes are reduced") },
			{ TEXT("ParticleModuleVelocityInheritParent"), TEXT("limited parent-velocity support in stateless") },
		};
		// No stateless equivalent -> forces a stateful emitter.
		static const TMap<FString, FString> Blocked = {
			{ TEXT("ParticleModuleEventGenerator"),             TEXT("stateless has no event system") },
			{ TEXT("ParticleModuleEventReceiverSpawn"),         TEXT("stateless has no event system") },
			{ TEXT("ParticleModuleEventReceiverKillParticles"), TEXT("stateless has no event system") },
			{ TEXT("ParticleModuleLocationBoneSocket"),         TEXT("no per-particle skeletal-mesh sampling in stateless") },
			{ TEXT("ParticleModuleLocationSkelVertSurface"),    TEXT("no per-particle skeletal-mesh sampling in stateless") },
			{ TEXT("ParticleModuleLocationEmitter"),            TEXT("no inter-emitter reads in stateless") },
			{ TEXT("ParticleModuleLocationEmitterDirect"),      TEXT("no inter-emitter reads in stateless") },
			{ TEXT("ParticleModuleSourceMovement"),             TEXT("no inter-emitter reads in stateless") },
			{ TEXT("ParticleModuleLocationPrimitiveTriangle"),  TEXT("ShapeLocation has no triangle primitive") },
			{ TEXT("ParticleModuleSpawnPerUnit"),               TEXT("stateless spawning is time-based, not distance-based") },
			{ TEXT("ParticleModuleTrailSource"),                TEXT("trails are not stateless") },
		};

		if (Eligible.Contains(Name)) { return EVerdict::Eligible; }
		if (const FString* R = Partial.Find(Name)) { OutReason = *R; return EVerdict::Partial; }
		if (const FString* R = Blocked.Find(Name)) { OutReason = *R; return EVerdict::Blocked; }
		if (Name.Contains(TEXT("VectorField"))) { OutReason = TEXT("no arbitrary vector fields (only CurlNoiseForce)"); return EVerdict::Blocked; }
		if (Name.Contains(TEXT("Attractor")))   { OutReason = TEXT("no attractor module in stateless"); return EVerdict::Blocked; }
		OutReason = TEXT("unmapped module class - manual review");
		return EVerdict::NeedsReview;
	}

	static EVerdict ClassifyTypeData(const FString& TypeDataName, FString& OutReason)
	{
		if (TypeDataName == TEXT("Sprite") || TypeDataName == TEXT("ParticleModuleTypeDataMesh") || TypeDataName == TEXT("ParticleModuleTypeDataGpu"))
		{
			return EVerdict::Eligible;
		}
		if (TypeDataName == TEXT("ParticleModuleTypeDataRibbon"))
		{
			OutReason = TEXT("ribbon stateless support is limited; verify");
			return EVerdict::Partial;
		}
		OutReason = FString::Printf(TEXT("%s renderer is not supported by stateless (sprite/mesh only)"), *TypeDataName);
		return EVerdict::Blocked;
	}

	FEmitterResult ClassifyEmitter(UParticleEmitter* Emitter)
	{
		FEmitterResult Result;
		Result.EmitterName = Emitter->GetEmitterName().ToString();

		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		if (Lod == nullptr)
		{
			Result.TypeData = TEXT("<no LOD0>");
			Result.Verdict = EVerdict::Blocked;
			return Result;
		}

		UParticleModuleTypeDataBase* TypeData = Lod->TypeDataModule;
		Result.TypeData = TypeData ? TypeData->GetClass()->GetName() : TEXT("Sprite");
		FString TypeDataReason;
		Result.Verdict = ClassifyTypeData(Result.TypeData, TypeDataReason);
		if (!TypeDataReason.IsEmpty())
		{
			Result.Modules.Add({ FString::Printf(TEXT("[TypeData] %s"), *Result.TypeData), Result.Verdict, TypeDataReason });
		}

		// The stateful path applies the emitter frame per module; stateless can only pre-rotate constants.
		const UParticleModuleRequired* Required = Lod->RequiredModule;
		if (Required != nullptr && (!Required->EmitterRotation.IsZero() || Required->EmitterOrigin != FVector::ZeroVector))
		{
			Result.Verdict = Worse(Result.Verdict, EVerdict::Blocked);
			Result.Modules.Add({ TEXT("[Required] Emitter Origin / Rotation"), EVerdict::Blocked, TEXT("non-identity emitter transform is only converted on the stateful path") });
		}

		// Lod->Modules covers the stack (incl. SpawnPerUnit, the spawn-related blocker). The standard rate/burst
		// SpawnModule is always LWE-eligible (maps to stateless spawn info), so it's not scanned here.
		TArray<UParticleModule*> Modules = Lod->Modules;
		bool bHasLifetime = false;
		bool bImmortalLifetime = true;
		for (UParticleModule* Module : Modules)
		{
			if (Module == nullptr || !Module->bEnabled) { continue; }
			if (const UParticleModuleLifetime* LifetimeModule = Cast<UParticleModuleLifetime>(Module))
			{
				// Cascade sums lifetime modules, so only all-zero lifetimes are immortal.
				bHasLifetime = true;
				bImmortalLifetime &= CascadeConv::DistributionAlwaysEqualsFloat(LifetimeModule->Lifetime.Distribution, 0.0f);
			}
			FModuleResult MR;
			MR.ModuleName = Module->GetClass()->GetName();
			MR.Verdict = ClassifyModule(MR.ModuleName, MR.Reason);
			Result.Verdict = Worse(Result.Verdict, MR.Verdict);
			Result.Modules.Add(MoveTemp(MR));
		}

		// Without a Lifetime module Cascade particles never die, which stateless emitters cannot represent.
		if (!bHasLifetime)
		{
			Result.Verdict = Worse(Result.Verdict, EVerdict::Blocked);
			Result.Modules.Add({ TEXT("[Lifetime] none"), EVerdict::Blocked, TEXT("particles are immortal without a Lifetime module; stateless needs a finite lifetime") });
		}
		else if (bImmortalLifetime)
		{
			Result.Verdict = Worse(Result.Verdict, EVerdict::Blocked);
			Result.Modules.Add({ TEXT("[Lifetime] 0"), EVerdict::Blocked, TEXT("a Cascade lifetime of 0 is immortal; stateless needs a finite lifetime") });
		}
		return Result;
	}
}
