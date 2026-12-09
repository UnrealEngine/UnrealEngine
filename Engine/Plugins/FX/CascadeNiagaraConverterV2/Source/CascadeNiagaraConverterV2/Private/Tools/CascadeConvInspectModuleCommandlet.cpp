// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CascadeConvInspectModuleCommandlet.h"

#include "CascadeNiagaraConverterV2Module.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Modules/ModuleManager.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraTypes.h"
#include "Engine/UserDefinedEnum.h"

namespace
{
	FString DescribeType(const FNiagaraTypeDefinition& Type)
	{
		FString Desc = Type.GetName();
		if (const UEnum* Enum = Type.GetEnum())
		{
			TArray<FString> Values;
			for (int32 i = 0; i < Enum->NumEnums() - 1; ++i) // last entry is the hidden _MAX
			{
				Values.Add(Enum->GetDisplayNameTextByIndex(i).ToString());
			}
			Desc += FString::Printf(TEXT("  { %s }"), *FString::Join(Values, TEXT(" | ")));
		}
		return Desc;
	}

	bool InspectScript(const FString& AssetPath)
	{
		UNiagaraScript* Script = LoadObject<UNiagaraScript>(nullptr, *AssetPath);
		if (Script == nullptr)
		{
			return false;
		}

		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Script->GetLatestSource());
		if (Source == nullptr || Source->NodeGraph == nullptr)
		{
			UE_LOGF(LogFXConverterV2, Error, "[Inspect] Script has no source graph: %ls", *AssetPath);
			return true;
		}
		UNiagaraGraph* Graph = Source->NodeGraph;

		UE_LOGF(LogFXConverterV2, Display, "================ SCRIPT %ls ================", *AssetPath);

		// Available versions (for choosing the right script version specifier).
		const TArray<FNiagaraAssetVersion> Versions = Script->GetAllAvailableVersions();
		if (Versions.Num() > 0)
		{
			const FGuid ExposedGuid = Script->GetExposedVersion().VersionGuid;
			TArray<FString> VersionStrs;
			for (const FNiagaraAssetVersion& V : Versions)
			{
				VersionStrs.Add(FString::Printf(TEXT("%d.%d%s"), V.MajorVersion, V.MinorVersion, V.VersionGuid == ExposedGuid ? TEXT("*(exposed)") : TEXT("")));
			}
			UE_LOGF(LogFXConverterV2, Display, "  Versions: %ls", *FString::Join(VersionStrs, TEXT(", ")));
		}

		// Module-namespace inputs (variables read by the graph).
		const TMap<FNiagaraVariable, FInputPinsAndOutputPins> VarToPinsMap = Graph->CollectVarsToInOutPinsMap();
		UE_LOGF(LogFXConverterV2, Display, "  -- Inputs (Module.*) --");
		for (auto It = VarToPinsMap.CreateConstIterator(); It; ++It)
		{
			if (It->Value.OutputPins.Num() == 0)
			{
				continue;
			}
			const FNiagaraVariable& Var = It->Key;
			FName NamespacelessName;
			TArray<FName> Namespaces = FNiagaraEditorUtilities::DecomposeVariableNamespace(Var.GetName(), NamespacelessName);
			if (Namespaces.Contains(FName("Module")))
			{
				UE_LOGF(LogFXConverterV2, Display, "    \"%ls\" : %ls", *NamespacelessName.ToString(), *DescribeType(Var.GetType()));
			}
		}

		// Variables the graph writes outside the Module namespace (attributes, Output.*, Transient.*).
		UE_LOGF(LogFXConverterV2, Display, "  -- Writes --");
		for (auto It = VarToPinsMap.CreateConstIterator(); It; ++It)
		{
			if (It->Value.InputPins.Num() > 0 && !It->Key.GetName().ToString().StartsWith(TEXT("Module.")))
			{
				UE_LOGF(LogFXConverterV2, Display, "    \"%ls\" : %ls", *It->Key.GetName().ToString(), *DescribeType(It->Key.GetType()));
			}
		}

		// Static switches.
		const TArray<FNiagaraVariable> StaticSwitchVars = Graph->FindStaticSwitchInputs();
		if (StaticSwitchVars.Num() > 0)
		{
			UE_LOGF(LogFXConverterV2, Display, "  -- Static switches --");
			for (const FNiagaraVariable& Var : StaticSwitchVars)
			{
				const FString Name = FNiagaraEditorUtilities::GetNamespacelessVariableNameString(Var.GetName());
				UE_LOGF(LogFXConverterV2, Display, "    [switch] \"%ls\" : %ls", *Name, *DescribeType(Var.GetType()));
			}
		}
		return true;
	}

	bool InspectEnum(const FString& AssetPath)
	{
		UEnum* Enum = LoadObject<UUserDefinedEnum>(nullptr, *AssetPath);
		if (Enum == nullptr)
		{
			Enum = LoadObject<UEnum>(nullptr, *AssetPath);
		}
		if (Enum == nullptr)
		{
			return false;
		}

		TArray<FString> Values;
		for (int32 i = 0; i < Enum->NumEnums() - 1; ++i)
		{
			Values.Add(Enum->GetDisplayNameTextByIndex(i).ToString());
		}
		UE_LOGF(LogFXConverterV2, Display, "================ ENUM %ls ================", *AssetPath);
		UE_LOGF(LogFXConverterV2, Display, "    { %ls }", *FString::Join(Values, TEXT(" | ")));
		return true;
	}

	void InspectAsset(const FString& AssetPath)
	{
		if (InspectScript(AssetPath))
		{
			return;
		}
		if (InspectEnum(AssetPath))
		{
			return;
		}
		UE_LOGF(LogFXConverterV2, Error, "[Inspect] Could not load as Niagara script or enum: %ls", *AssetPath);
	}

	// Default set: every module/dynamic-input/enum the converters reference, so a no-arg run audits the whole surface.
	TArray<FString> GetDefaultAssetSet()
	{
		using namespace CascadeConvPaths;
		return {
			// Module scripts
			Script_AccelerationForce, Script_AddVelocity, Script_AddVelocityFromPoint,
			Script_BeamEmitterSetup, Script_CameraOffset, Script_Collision, Script_Color, Script_Drag,
			Script_DynamicMaterialParameters, Script_EmitterState, Script_InheritParentVelocity,
			Script_InitialMeshOrientation, Script_InitializeParticle, Script_KillParticlesInVolume, Script_LocationShape,
			Script_ParticleState, Script_ScaleColor, Script_ScaleMeshSize, Script_ScaleMeshSizeBySpeed, Script_ScaleRibbonWidth,
			Script_ScaleSpriteSize, Script_ScaleSpriteSizeBySpeed, Script_ScaleVelocity, Script_SolveForcesAndVelocity,
			Script_SpawnBeam, Script_SpawnBurst, Script_SpawnPerUnit, Script_SpawnRate, Script_SpriteFacingAndAlignment,
			Script_SpriteRotationRate, Script_SubUVAnimationV2, Script_UpdateBeam, Script_UpdateMeshOrientation,
			// Dynamic inputs that named parameters are set on
			DI_AddFloats, DI_AddVector, DI_AddVectorToPosition, DI_AngleConversion, DI_ClampFloat, DI_ColorFromVecAndFloat,
			DI_DivideFloat, DI_FloatFromInt, DI_IntFromFloat, DI_MakeQuaternion, DI_MakeVector, DI_MakeVector2D,
			DI_MultiplyFloat, DI_MultiplyQuaternions, DI_MultiplyVector, DI_MultiplyVectorByFloat, DI_RandomRangeFloat,
			DI_RandomRangeInt, DI_RandomRangeVec2, DI_RandomRangeVector, DI_SplitVector, DI_SubtractVector, DI_TransformVector,
			DI_VectorLengthSafe,
			// Enums (value strings the converters pass)
			Enum_AngleInput, Enum_CoordinateSpace, Enum_EmitterLifeCycleMode, Enum_EmitterStateOptions,
			Enum_GPUCollisionType, Enum_InactiveMode, Enum_IntegerConversionMode, Enum_KillVolumeOptions,
			Enum_MeshOrientationOptions, Enum_OffsetMode, Enum_PositionInitializationMode, Enum_RandomnessEvaluation,
			Enum_RotationMode, Enum_ScaleSpriteSize, Enum_ShapePrimitive, Enum_SizeScaleMode, Enum_SpriteRotationMode,
			Enum_SubUVLookupModeV2, Enum_UnsetDirectSet, Enum_VelocityMode,
		};
	}
}

int32 UCascadeConvInspectModuleCommandlet::Main(const FString& Params)
{
	FString AssetsValue;
	TArray<FString> AssetPaths;

	// -EnumerateDirs=/Niagara/Modules+/Niagara/DynamicInputs : recursively inspect every UNiagaraScript under the
	// given package paths (builds a reference of all modules/dynamic inputs and their inputs/switches).
	FString EnumerateDirsValue;
	if (FParse::Value(*Params, TEXT("EnumerateDirs="), EnumerateDirsValue, false))
	{
		TArray<FString> Dirs;
		EnumerateDirsValue.ParseIntoArray(Dirs, TEXT("+"), true);

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		AssetRegistry.SearchAllAssets(/*bSynchronousSearch*/ true);

		FARFilter Filter;
		Filter.ClassPaths.Add(UNiagaraScript::StaticClass()->GetClassPathName());
		Filter.bRecursivePaths = true;
		for (const FString& Dir : Dirs)
		{
			Filter.PackagePaths.Add(FName(*Dir.TrimStartAndEnd()));
		}

		TArray<FAssetData> Assets;
		AssetRegistry.GetAssets(Filter, Assets);
		for (const FAssetData& Asset : Assets)
		{
			AssetPaths.Add(Asset.GetObjectPathString());
		}
		AssetPaths.Sort();
	}
	else if (FParse::Value(*Params, TEXT("Assets="), AssetsValue, false))
	{
		AssetsValue.ParseIntoArray(AssetPaths, TEXT(","), true);
		if (AssetPaths.Num() == 1)
		{
			TArray<FString> PlusSplit;
			AssetPaths[0].ParseIntoArray(PlusSplit, TEXT("+"), true);
			if (PlusSplit.Num() > 1)
			{
				AssetPaths = PlusSplit;
			}
		}
	}
	else
	{
		AssetPaths = GetDefaultAssetSet();
	}

	UE_LOGF(LogFXConverterV2, Display, "[Inspect] Inspecting %d Niagara asset(s).", AssetPaths.Num());
	for (const FString& AssetPath : AssetPaths)
	{
		InspectAsset(AssetPath.TrimStartAndEnd());
	}
	return 0;
}
