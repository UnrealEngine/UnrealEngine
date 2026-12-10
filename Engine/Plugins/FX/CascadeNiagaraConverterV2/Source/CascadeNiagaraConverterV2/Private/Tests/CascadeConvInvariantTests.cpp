// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Converters/FFXConverterRegistry.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterScalabilitySettings.h"
#include "NiagaraScript.h"
#include "NiagaraSettings.h"
#include "NiagaraSystem.h"
#include "Particles/ParticleModule.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/TypeData/ParticleModuleTypeDataBase.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace CascadeConvInvariantTestsPrivate
{
	// Cascade classes that deliberately have no converter. Add to this list when a module is knowingly left unconverted.
	const TCHAR* const UnconvertedModuleClasses[] =
	{
		TEXT("ParticleModuleVectorFieldGlobal"),
	};

	const TCHAR* const UnconvertedTypeDataClasses[] =
	{
		TEXT("ParticleModuleTypeDataAnimTrail"),
	};

	bool IsListed(const UClass* Class, TConstArrayView<const TCHAR*> List)
	{
		const FString ClassName = Class->GetName();
		return List.ContainsByPredicate([&ClassName](const TCHAR* Name) { return ClassName == Name; });
	}

	// Concrete classes derived from BaseClass that ship in CascadeRuntime, so project or game modules don't affect the result.
	TArray<UClass*> GetConcreteCascadeClasses(const UClass* BaseClass)
	{
		TArray<UClass*> Result;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class->IsChildOf(BaseClass) && !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) && Class->GetOutermost()->GetName() == TEXT("/Script/CascadeRuntime"))
			{
				Result.Add(Class);
			}
		}
		Result.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });
		return Result;
	}

	// Paths may be package-only ("/Path/Asset"); expand to an object path ("/Path/Asset.Asset") for loading.
	FString ToObjectPath(const FString& Path)
	{
		if (Path.Contains(TEXT(".")))
		{
			return Path;
		}
		return Path + TEXT(".") + FPaths::GetBaseFilename(Path);
	}

	void CheckScripts(FAutomationTestBase& Test, TConstArrayView<const TCHAR*> Paths, ENiagaraScriptUsage ExpectedUsage, const TCHAR* Kind)
	{
		for (const TCHAR* Path : Paths)
		{
			const UNiagaraScript* Script = LoadObject<UNiagaraScript>(nullptr, *ToObjectPath(Path));
			if (Script == nullptr)
			{
				Test.AddError(FString::Printf(TEXT("%s does not load as a Niagara script: %s"), Kind, Path));
			}
			else if (Script->GetUsage() != ExpectedUsage)
			{
				Test.AddError(FString::Printf(TEXT("%s has unexpected script usage: %s"), Kind, Path));
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvModuleCoverageTest, "CascadeConvV2.Invariants.ModuleCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvModuleCoverageTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvInvariantTestsPrivate;

	const FFXConverterRegistry& Registry = FFXConverterRegistry::Get();
	TArray<UClass*> ModuleClasses = GetConcreteCascadeClasses(UParticleModule::StaticClass());
	TestTrue(TEXT("Found Cascade module classes"), ModuleClasses.Num() > 0);

	for (UClass* Class : ModuleClasses)
	{
		// The Required module is converted by the emitter properties converter, as it is not in the LOD's module list.
		if (Class->IsChildOf(UParticleModuleTypeDataBase::StaticClass()) || Class == UParticleModuleRequired::StaticClass())
		{
			continue;
		}

		const bool bHasConverter = Registry.FindModuleConverter(Class) != nullptr;
		const bool bListed = IsListed(Class, UnconvertedModuleClasses);
		if (!bHasConverter && !bListed)
		{
			AddError(FString::Printf(TEXT("%s has no converter; add one or list it in UnconvertedModuleClasses."), *Class->GetName()));
		}
		else if (bHasConverter && bListed)
		{
			AddError(FString::Printf(TEXT("%s now has a converter; remove it from UnconvertedModuleClasses."), *Class->GetName()));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvRendererCoverageTest, "CascadeConvV2.Invariants.RendererCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvRendererCoverageTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvInvariantTestsPrivate;

	const FFXConverterRegistry& Registry = FFXConverterRegistry::Get();
	TestNotNull(TEXT("Default sprite (null type data) has a renderer converter"), Registry.FindRendererConverter(nullptr));
	TestNotNull(TEXT("Emitter properties converter is registered"), Registry.GetEmitterPropertiesConverter());

	for (UClass* Class : GetConcreteCascadeClasses(UParticleModuleTypeDataBase::StaticClass()))
	{
		const bool bHasConverter = Registry.FindRendererConverter(Class) != nullptr;
		const bool bListed = IsListed(Class, UnconvertedTypeDataClasses);
		if (!bHasConverter && !bListed)
		{
			AddError(FString::Printf(TEXT("%s has no renderer converter; add one or list it in UnconvertedTypeDataClasses."), *Class->GetName()));
		}
		else if (bHasConverter && bListed)
		{
			AddError(FString::Printf(TEXT("%s now has a renderer converter; remove it from UnconvertedTypeDataClasses."), *Class->GetName()));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvAssetPathsTest, "CascadeConvV2.Invariants.AssetPaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvAssetPathsTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvInvariantTestsPrivate;
	using namespace CascadeConvPaths;

	const TCHAR* const ModuleScripts[] =
	{
		Script_AccelerationForce, Script_AddVelocity, Script_AddVelocityFromPoint, Script_ApplyVectorField, Script_BeamEmitterSetup,
		Script_CameraOffset, Script_Collision, Script_Color, Script_Drag, Script_DynamicMaterialParameters, Script_EmitterState,
		Script_GenerateDeathEvent, Script_GenerateLocationEvent, Script_InheritParentVelocity, Script_InitialMeshOrientation, Script_InitializeParticle,
		Script_KillParticles, Script_KillParticlesInVolume, Script_LightProperties, Script_LineAttractor, Script_LocationShape,
		Script_MeshCameraFacingOption, Script_Orbit, Script_ParticleState, Script_PointAttractor, Script_ReceiveDeathEvent, Script_ReceiveLocationEvent,
		Script_SampleVectorField, Script_ScaleColor, Script_ScaleMeshSize, Script_ScaleMeshSizeBySpeed, Script_ScaleRibbonWidth,
		Script_ScaleSpriteSize, Script_ScaleSpriteSizeBySpeed, Script_ScaleVelocity, Script_SkeletalMeshLocation,
		Script_SolveForcesAndVelocity, Script_SolveOrbit, Script_SourceMovement, Script_SpawnBeam, Script_SpawnBurst,
		Script_SpawnPerUnit, Script_SpawnRate, Script_SpriteFacingAndAlignment, Script_SpriteRotationRate, Script_SubImageIndex,
		Script_SubUVAnimationV2, Script_UpdateBeam, Script_UpdateMeshOrientation,
	};

	const TCHAR* const DynamicInputs[] =
	{
		DI_AbsFloat, DI_AddFloats, DI_AddVector, DI_AddVectorToPosition, DI_AngleConversion, DI_BreakVec2, DI_BreakVector, DI_CascadeRandomFloat, DI_CascadeRandomVector, DI_ClampFloat,
		DI_ColorFromCurve, DI_ColorFromVecAndFloat, DI_DivideFloat, DI_FloatFromCurve, DI_FloatFromInt, DI_FloatFromVec2,
		DI_FloatFromVector, DI_IntFromFloat, DI_LerpFloat, DI_LerpVec2, DI_LerpVector, DI_MakeCustomFloatFromBool, DI_MakeCustomVectorFromBool, DI_MakeQuaternion, DI_MakeVector,
		DI_MakeVector2D, DI_MakeVector4FromVectorAndFloat, DI_MultiplyFloat, DI_MultiplyInt, DI_MultiplyLinearColor,
		DI_MultiplyQuaternions, DI_MultiplyVec2, DI_MultiplyVector,
		DI_MultiplyVectorByFloat, DI_ModuloInt, DI_NormalizedAngleToDegrees, DI_PosToVec, DI_QuaternionFromAxisAngle,
		DI_RandomRangeFloat, DI_RandomRangeInt, DI_RandomRangeVec2, DI_RandomRangeVector, DI_RotateVectorByQuaternion,
		DI_SelectVectorFromArray, DI_SetBoolByFloatComparison, DI_SplitVector, DI_SubtractVector, DI_TransformPosition,
		DI_TransformVector, DI_Vec2FromCurve, DI_Vec2FromFloat, DI_VecToPos, DI_VectorFromCurve, DI_VectorFromFloat,
		DI_VectorLengthSafe,
	};

	const TCHAR* const Enums[] =
	{
		Enum_AngleInput, Enum_ArraySamplingMode, Enum_AttributeSamplingApplyOutput, Enum_BoneSamplingMode, Enum_BooleanLogicOps,
		Enum_CascadeNiagaraTwoVecChannels, Enum_CoordinateSpace, Enum_DynamicMaterialParametersInputMode, Enum_EmitterLifeCycleMode,
		Enum_EmitterStateOptions, Enum_FPSPlayrate, Enum_GPUCollisionType, Enum_InactiveMode, Enum_InfiniteLoopDuration,
		Enum_IntegerConversionMode, Enum_KillVolumeOptions, Enum_LWCConvertPosToVec, Enum_MeshOrientationOptions, Enum_OffsetMode,
		Enum_OrbitChainMode, Enum_OrientationAxis, Enum_PositionInitializationMode, Enum_RandomnessEvaluation, Enum_RotationMode,
		Enum_ScaleMode, Enum_ScaleSpriteSize, Enum_ShapePrimitive, Enum_SizeScaleMode, Enum_SkelSamplingModeFull, Enum_SocketSamplingMode,
		Enum_SpriteRotationMode, Enum_SubUVLookupModeV2, Enum_UnsetDirectSet, Enum_Vec3Channel, Enum_VelocityMode,
		Enum_Vector3Channels, Enum_WrapClamp,
	};

	CheckScripts(*this, ModuleScripts, ENiagaraScriptUsage::Module, TEXT("Module script"));
	CheckScripts(*this, DynamicInputs, ENiagaraScriptUsage::DynamicInput, TEXT("Dynamic input"));

	for (const TCHAR* Path : Enums)
	{
		if (LoadObject<UEnum>(nullptr, *ToObjectPath(Path)) == nullptr)
		{
			AddError(FString::Printf(TEXT("Enum does not load: %s"), Path));
		}
	}

	TestNotNull(TEXT("Empty emitter template loads"), LoadObject<UObject>(nullptr, *ToObjectPath(Template_CompletelyEmpty)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvQualityLevelSpawnScaleTest, "CascadeConvV2.Invariants.QualityLevelSpawnScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvQualityLevelSpawnScaleTest::RunTest(const FString& Parameters)
{
	const IConsoleVariable* ReferenceLevelCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.QualityLevelSpawnRateScaleReferenceLevel"));
	const int32 ReferenceLevel = ReferenceLevelCVar != nullptr ? ReferenceLevelCVar->GetInt() : 2;
	const int32 NumQualityLevels = GetDefault<UNiagaraSettings>()->QualityLevels.Num();

	FNiagaraEmitterScalabilityOverrides Unscaled;
	TestEqual(TEXT("Scale 1 adds no overrides"), CascadeConv::Utils::AddQualityLevelSpawnCountScale(Unscaled, 1.0f), 0);

	// Cascade clamps the scale to [0, 1] on load, so scales above 1 are unscaled.
	FNiagaraEmitterScalabilityOverrides AboveOne;
	TestEqual(TEXT("Scale 2 adds no overrides"), CascadeConv::Utils::AddQualityLevelSpawnCountScale(AboveOne, 2.0f), 0);

	FNiagaraEmitterScalabilityOverrides Zero;
	TestEqual(TEXT("Scale 0 overrides every quality level"), CascadeConv::Utils::AddQualityLevelSpawnCountScale(Zero, 0.0f), NumQualityLevels);
	for (const FNiagaraEmitterScalabilityOverride& Override : Zero.Overrides)
	{
		TestEqual(TEXT("Scale 0 disables spawning"), Override.SpawnCountScale, 0.0f);
	}

	for (const float Scale : { 0.2f, 0.5f })
	{
		FNiagaraEmitterScalabilityOverrides Overrides;
		const int32 NumAdded = CascadeConv::Utils::AddQualityLevelSpawnCountScale(Overrides, Scale);
		TestEqual(FString::Printf(TEXT("Scale %g returned count"), Scale), NumAdded, Overrides.Overrides.Num());

		int32 OverrideIndex = 0;
		for (int32 QualityLevel = 0; QualityLevel < NumQualityLevels; ++QualityLevel)
		{
			const float Expected = FMath::Min(1.0f, FMath::Pow(Scale, float(ReferenceLevel - QualityLevel)));
			if (Expected >= 1.0f)
			{
				continue;
			}
			if (!TestTrue(FString::Printf(TEXT("Scale %g has an override for QL %d"), Scale, QualityLevel), Overrides.Overrides.IsValidIndex(OverrideIndex)))
			{
				break;
			}

			const FNiagaraEmitterScalabilityOverride& Override = Overrides.Overrides[OverrideIndex++];
			TestEqual(FString::Printf(TEXT("Scale %g QL %d mask"), Scale, QualityLevel), Override.Platforms.QualityLevelMask, FNiagaraPlatformSet::CreateQualityLevelMask(QualityLevel));
			TestTrue(FString::Printf(TEXT("Scale %g QL %d enabled"), Scale, QualityLevel), Override.bOverrideSpawnCountScale && Override.bScaleSpawnCount);
			TestEqual(FString::Printf(TEXT("Scale %g QL %d value"), Scale, QualityLevel), Override.SpawnCountScale, Expected, UE_KINDA_SMALL_NUMBER);
		}
		TestEqual(FString::Printf(TEXT("Scale %g has no extra overrides"), Scale), OverrideIndex, Overrides.Overrides.Num());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvEmitterNamesTest, "CascadeConvV2.Invariants.EmitterNamesKept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvEmitterNamesTest::RunTest(const FString& Parameters)
{
	// Repeated names and nested trailing numbers must still give every emitter its own name, never the template's.
	const TCHAR* const CascadeNames[] = { TEXT("Fast"), TEXT("Fast"), TEXT("Fast"), TEXT("Foo_1"), TEXT("Foo_1_1"), TEXT("Foo_1_2") };
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	for (const TCHAR* CascadeName : CascadeNames)
	{
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(CascadeName);
		Emitter->CreateLODLevel(0);
		Source->Emitters.Add(Emitter);
	}

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_EmitterNames"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	TSet<FName> PlainNames;
	TestEqual(TEXT("Every Cascade emitter converted"), Converted->GetEmitterHandles().Num(), static_cast<int32>(UE_ARRAY_COUNT(CascadeNames)));
	for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
	{
		const FString Name = Handle.GetName().ToString();
		TestFalse(FString::Printf(TEXT("%s isn't the template name"), *Name), Name.StartsWith(TEXT("CompletelyEmpty")));
		TestTrue(FString::Printf(TEXT("%s keeps its Cascade name"), *Name), Name.StartsWith(TEXT("Fast")) || Name.StartsWith(TEXT("Foo_1")));
		bool bAlreadyUsed = false;
		PlainNames.Add(FName(Handle.GetName(), 0), &bAlreadyUsed);
		TestFalse(FString::Printf(TEXT("%s differs from the others by more than a trailing number"), *Name), bAlreadyUsed);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
