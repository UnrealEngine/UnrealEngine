// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

class USpecularProfile;
class USubsurfaceProfile;
class UToonProfile;

/**
 * Specifies the Substrate runtime shading model summarized from the material graph
 * Not exposed in UI, only used in code.
 * Those states are deducted from the material graph and map to a specific domain/shading state.
 */
enum ESubstrateShadingModel : int
{
	SSM_Unlit,
	SSM_DefaultLit,
	SSM_ThinTranslucent,
	SSM_SubsurfaceMFP,
	SSM_SubsurfaceProfile,
	SSM_SubsurfaceWrap,
	SSM_SubsurfaceThinTwoSided,
	SSM_VolumetricFogCloud,
	SSM_Hair,
	SSM_Eye,
	SSM_Cloth,
	SSM_ClearCoat,
	SSM_SingleLayerWater,
	SSM_LightFunction,
	SSM_PostProcess,
	SSM_Decal,
	SSM_UI,
	SSM_Toon,
	SSM_Volumetric6Axis,
	/** Number of unique shading models. */
	SSM_NUM,
};
static_assert(SSM_NUM <= 32, "Do not exceed 32 shading models without expanding FSubstrateMaterialInfo::ShadingModelField to support more bits!");

// The maximum depth of a Substrate tree. A deeper graph is rejected, which includes one with a loop.
#define SUBSTRATE_TREE_MAX_DEPTH 48

/** Gather information from the Substrate material graph to setup material for runtime. */
struct FSubstrateMaterialInfo
{
public:
	FSubstrateMaterialInfo(bool bGatherGuids = false) { bGatherMaterialExpressionGuids = bGatherGuids; }
	FSubstrateMaterialInfo(ESubstrateShadingModel InShadingModel) { AddShadingModel(InShadingModel); }

	// Shading model
	void AddShadingModel(ESubstrateShadingModel InShadingModel) { check(InShadingModel < SSM_NUM); ShadingModelField |= (1u << (uint32)InShadingModel); }
	void SetSingleShadingModel(ESubstrateShadingModel InShadingModel) { check(InShadingModel < SSM_NUM); ShadingModelField = (1u << (uint32)InShadingModel); }
	bool HasShadingModel(ESubstrateShadingModel InShadingModel) const { return (ShadingModelField & (1u << (uint32)InShadingModel)) != 0; }
	bool HasOnlyShadingModel(ESubstrateShadingModel InShadingModel) const { return ShadingModelField == (1u << (uint32)InShadingModel); }
	uint32 GetShadingModelField() const { return ShadingModelField; }
	int32 CountShadingModels() const { return FMath::CountBits(ShadingModelField); }

	// Subsurface profiles
	void AddSubsurfaceProfile(USubsurfaceProfile* InProfile) { if (InProfile) SubsurfaceProfiles.Add(InProfile); }
	int32 CountSubsurfaceProfiles() const { return SubsurfaceProfiles.Num(); }
	USubsurfaceProfile* GetSubsurfaceProfile(int32 Index) const { return SubsurfaceProfiles.IsValidIndex(Index) ? SubsurfaceProfiles[Index] : nullptr; }

	// Specular profiles
	void AddSpecularProfile(USpecularProfile* InProfile) { if (InProfile) SpecularProfiles.Add(InProfile); }
	int32 CountSpecularProfiles() const { return SpecularProfiles.Num(); }
	USpecularProfile* GetSpecularProfile(int32 Index) const { return SpecularProfiles.IsValidIndex(Index) ? SpecularProfiles[Index] : nullptr; }

	// Toon profiles
	struct FDefaultToonProfileEntry
	{
		TObjectPtr<UToonProfile> ToonProfile;
		FName ParameterName;
	};
	void AddToonProfile(UToonProfile* InProfile, const FName& InParameterName) { if (InProfile) ToonProfiles.Add({InProfile, InParameterName}); }
	int32 CountToonProfiles() const { return ToonProfiles.Num(); }
	const FDefaultToonProfileEntry* GetToonProfile(int32 Index) const { return ToonProfiles.IsValidIndex(Index) ? &ToonProfiles[Index] : nullptr; }

	// Shading model from expression
	void SetShadingModelFromExpression(bool bIn) { bHasShadingModelFromExpression = bIn ? 1u : 0u; }
	bool HasShadingModelFromExpression() const { return bHasShadingModelFromExpression > 0u; }

	// Substrate material expression GUIDs
	void AddGuid(const FGuid& In) { if (bGatherMaterialExpressionGuids) { MaterialExpressionGuids.Add(In); } }
	const TArray<FGuid>& GetGuids() const { return MaterialExpressionGuids; }

	uint64 GetPropertyConnected() const { return ConnectedPropertyMask; }
	void AddPropertyConnected(uint64 In) { ConnectedPropertyMask |= (1ull << In); }
	bool HasPropertyConnected(uint64 In) const { return !!(ConnectedPropertyMask & (1ull << In)); }
	static bool HasPropertyConnected(uint64 InConnectedPropertyMask, uint64 In) { return !!(InConnectedPropertyMask & (1ull << In)); }

	bool IsValid() const { return (ShadingModelField > 0) && (ShadingModelField < (1 << SSM_NUM)); }

	bool operator==(const FSubstrateMaterialInfo& Other) const { return ShadingModelField == Other.GetShadingModelField(); }
	bool operator!=(const FSubstrateMaterialInfo& Other) const { return ShadingModelField != Other.GetShadingModelField(); }

#if WITH_EDITOR
	// Returns true if everything went fine (not out of Substrate tree stack)
	bool PushSubstrateTreeStack()
	{
		bOutOfStackDepthWhenParsing = bOutOfStackDepthWhenParsing || (++ParsingStackDepth > SUBSTRATE_TREE_MAX_DEPTH);
		return !bOutOfStackDepthWhenParsing;
	}
	void PopSubstrateTreeStack()
	{
		ParsingStackDepth--;
		check(ParsingStackDepth >= 0);
	}
	bool GetSubstrateTreeOutOfStackDepthOccurred()
	{
		return bOutOfStackDepthWhenParsing;
	}
#endif

private:
	uint32 ShadingModelField = 0;

	/* Indicates if the shading model is constant or data-driven from the shader graph */
	uint8 bHasShadingModelFromExpression = 0;

	/* Indicates which (legacy) inputs are connected */
	uint64 ConnectedPropertyMask = 0;

	TArray<TObjectPtr<USubsurfaceProfile>> SubsurfaceProfiles;

	TArray<TObjectPtr<USpecularProfile>> SpecularProfiles;

	TArray<FDefaultToonProfileEntry> ToonProfiles;

	/* Material expression GUIDs for all the traversed Substrate nodes */
	bool bGatherMaterialExpressionGuids = false;
	TArray<FGuid> MaterialExpressionGuids;

#if WITH_EDITOR
	// A simple way to detect and prevent node re-entry due to cycling graph; stop the compilation and avoid crashing.
	bool bOutOfStackDepthWhenParsing = false;
	int32 ParsingStackDepth = 0;
#endif
};
