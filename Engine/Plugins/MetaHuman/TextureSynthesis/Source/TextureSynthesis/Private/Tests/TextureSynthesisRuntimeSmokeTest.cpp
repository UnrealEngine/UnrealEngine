// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/StringView.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "HeadMeshFromRenderData.h"
#include "Math/Box.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/SecureHash.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RHIGlobals.h"
#include "Shader.h"
#include "TextureModel.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisSettings.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::TextureSynthesis::Tests::RuntimeSmoke
{
const TCHAR* const ConfigPackage = TEXT("/TextureSynthesis/DA_StylizedTextureSynthesisConfig");
const TCHAR* const ConfigAssetName = TEXT("DA_StylizedTextureSynthesisConfig");
/**
 * The FNv1 head of the smoke test: -TextureSynthesisSmokeHead=<object path of a skeletal mesh> on the command line, else
 * the Fort face archetype, the head the expected values below were recorded for.
 */
const TCHAR* const DefaultFaceMeshPath = TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Face/SKM_Fort_FaceArchetype.SKM_Fort_FaceArchetype");

FString GetFaceMeshPath()
{
	FString Path;
	if (FParse::Value(FCommandLine::Get(), TEXT("TextureSynthesisSmokeHead="), Path, /*bShouldStopOnSeparator*/ false) && !Path.IsEmpty())
	{
		return Path;
	}
	return DefaultFaceMeshPath;
}

// The head's positions are not checked against recorded values: the DDC entry of SKM_Fort_FaceArchetype's render data
// differs between cache stores under one key (some hold a rebuild from its stale mesh description), so the head
// depends on the machine's DDC. The topology does not.
constexpr int32 ExpectedHeadCorners = 13566;
constexpr int32 ExpectedNumShaderTypes = 39;
constexpr int32 HFIndex = 94;
const TCHAR* const ShaderTypePrefix = TEXT("FTextureSynthesis");
const TCHAR* const NoRHIError = TEXT("FNv1 layout, GPU data: The GPU passes need a shader model 5 RHI. Commandlets need -AllowCommandletRendering and no -nullrhi.");

FString HashBytes(const void* Data, uint64 NumBytes)
{
	FSHAHash Hash;
	FSHA1::HashBuffer(Data, NumBytes, Hash.Hash);
	return Hash.ToString();
}

FString HashHead(const FHeadMesh& Head)
{
	FSHA1 Sha;
	Sha.Update(reinterpret_cast<const uint8*>(Head.Positions.GetData()), Head.Positions.Num() * sizeof(FVector3f));
	Sha.Update(reinterpret_cast<const uint8*>(Head.UVs.GetData()), Head.UVs.Num() * sizeof(FVector2f));
	Sha.Final();
	FSHAHash Hash;
	Sha.GetHash(Hash.Hash);
	return Hash.ToString();
}

template <typename ElementType>
bool AreBitwiseEqual(const TArray<ElementType>& A, const TArray<ElementType>& B)
{
	return A.Num() == B.Num() && FMemory::Memcmp(A.GetData(), B.GetData(), A.Num() * sizeof(ElementType)) == 0;
}

int32 CountNonFinite(const FHeadMesh& Head)
{
	int32 Count = 0;
	for (const FVector3f& Position : Head.Positions)
	{
		Count += FMath::IsFinite(Position.X) && FMath::IsFinite(Position.Y) && FMath::IsFinite(Position.Z) ? 0 : 1;
	}
	for (const FVector2f& UV : Head.UVs)
	{
		Count += FMath::IsFinite(UV.X) && FMath::IsFinite(UV.Y) ? 0 : 1;
	}
	return Count;
}

FString DescribeHead(const FHeadMesh& Head)
{
	const FBox3f Bounds(Head.Positions);
	const int32 Num = Head.Positions.Num();
	return FString::Printf(TEXT("bounds %s - %s, corners 0 / %d / %d at %s / %s / %s"), *Bounds.Min.ToString(), *Bounds.Max.ToString(), Num / 2, Num - 1,
		*Head.Positions[0].ToString(), *Head.Positions[Num / 2].ToString(), *Head.Positions[Num - 1].ToString());
}

/** TestTrue with the reason of a failure, formatted after the call under test wrote it. */
bool Check(FAutomationTestBase& Test, const FString& What, bool bSucceeded, const FString& Error)
{
	return Test.TestTrue(FString::Printf(TEXT("%s: %s"), *What, *Error), bSucceeded);
}

/** Checks that every TS global shader type has a shader in the global shader map of the current shader platform. */
void CheckGlobalShaders(FAutomationTestBase& Test)
{
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	if (!Test.TestNotNull(TEXT("Global shader map"), ShaderMap))
	{
		return;
	}
	int32 NumTypes = 0;
	int32 NumTypesFound = 0;
	TArray<FString> Missing;
	for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); It; It.Next())
	{
		FShaderType* Type = *It;
		if (!Type->GetGlobalShaderType() || !FStringView(Type->GetName()).StartsWith(ShaderTypePrefix, ESearchCase::CaseSensitive))
		{
			continue;
		}
		++NumTypes;
		int32 NumFound = 0;
		for (int32 Permutation = 0; Permutation < Type->GetPermutationCount(); ++Permutation)
		{
			NumFound += ShaderMap->GetShader(Type, Permutation).IsValid() ? 1 : 0;
		}
		if (NumFound > 0)
		{
			++NumTypesFound;
		}
		else
		{
			Missing.Add(Type->GetName());
		}
		Test.AddInfo(FString::Printf(TEXT("Global shader %s: %d of %d permutations in the global shader map"), Type->GetName(), NumFound, Type->GetPermutationCount()));
	}
	Test.AddInfo(FString::Printf(TEXT("TS global shader types: %d, with a shader in the map: %d%s%s"), NumTypes, NumTypesFound,
		Missing.IsEmpty() ? TEXT("") : TEXT("; none for "), *FString::Join(Missing, TEXT(", "))));
	Test.TestEqual(TEXT("TS global shader types"), NumTypes, ExpectedNumShaderTypes);
	Test.TestEqual(TEXT("Every TS global shader type has a shader in the global shader map"), NumTypesFound, NumTypes);
}

/** Sets the head on a loaded model, the picker colors in Params and sizes OutPixels for the request. */
bool PrepareRequest(FAutomationTestBase& Test, const FString& What, FTextureModel& Model, const FHeadMesh& Head, FSynthesizeParams& Params,
	TArray<FColor>& OutPixels)
{
	FString Error;
	if (!Check(Test, What + TEXT(": SetHeadMesh FNv1"), Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error)
		|| !Check(Test, What + TEXT(": skin picker color"), Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, Params.SkinColor, Error), Error)
		|| !Check(Test, What + TEXT(": lip picker color"), Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, Params.LipColor, Error), Error))
	{
		return false;
	}
	Params.HFIndex = HFIndex;
	Params.Resolution = Model.GetTextureSize();
	OutPixels.SetNumUninitialized(Params.Resolution.X * Params.Resolution.Y);
	return true;
}
}

/**
 * The texture synthesis in a cooked game: the default TS config asset of the texture synthesis settings, a head from the render data of
 * the cooked FNv1 Fort face archetype (MakeHeadMeshFromRenderData), and texture requests on it. The head must be deterministic,
 * complete, finite and read with full precision UVs; two requests on one model and a request on a second model with the same
 * inputs must give the same bytes. The head and texture SHA1 are logged on one line ("Runtime smoke result:") for comparing an
 * editor's log with a game's. Without an RHI (-nullrhi) the head or the request must be refused with an error instead of crashing.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisRuntimeSmokeTest, "TextureSynthesis.Runtime.Smoke",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisRuntimeSmokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests::RuntimeSmoke;

	const UTextureSynthesisSettings* Settings = GetDefault<UTextureSynthesisSettings>();
	AddInfo(FString::Printf(TEXT("Settings: DefaultConfig %s (config file %s)"), *Settings->DefaultConfig.ToString(), *Settings->GetDefaultConfigFilename()));
	AddInfo(FString::Printf(TEXT("Before the first load: the config package is %s, cooked build %s, can render %s"),
		FindPackage(nullptr, ConfigPackage) ? TEXT("loaded") : TEXT("not loaded"), FPlatformProperties::RequiresCookedData() ? TEXT("yes") : TEXT("no"),
		FApp::CanEverRender() ? TEXT("yes") : TEXT("no")));

	const FString FaceMeshPath = GetFaceMeshPath();
	const FString FaceMeshPackage = FPackageName::ObjectPathToPackageName(FaceMeshPath);
	const FPrimaryAssetId ConfigId(UTextureSynthesisConfig::PrimaryAssetType, ConfigAssetName);
	const FSoftObjectPath ConfigPath = UAssetManager::Get().GetPrimaryAssetPath(ConfigId);
	AddInfo(FString::Printf(TEXT("Asset manager: %s -> %s"), *ConfigId.ToString(), *ConfigPath.ToString()));
	// An editor of another project has no AssetManager rule for the config asset, or not the Fort content; a cooked game
	// that runs this test must have both.
	if (!FPlatformProperties::RequiresCookedData() && (!ConfigPath.IsValid() || !FPackageName::DoesPackageExist(*FaceMeshPackage)))
	{
		AddInfo(FString::Printf(TEXT("Not tested: this editor has %s and %s."),
			ConfigPath.IsValid() ? TEXT("an AssetManager rule for the TS config asset") : TEXT("no AssetManager rule for the TS config asset"),
			FPackageName::DoesPackageExist(*FaceMeshPackage) ? TEXT("the smoke test head") : TEXT("no smoke test head")));
		return true;
	}
	TestTrue(TEXT("The asset manager knows the TS config asset"), ConfigPath.IsValid());

	if (FApp::CanEverRender())
	{
		CheckGlobalShaders(*this);
	}

	FString Error;
	FTextureModel Model;
	Model.SetLogName(TEXT("RuntimeSmoke"));
	const bool bLoaded = Model.Load(FString(), Error);
	if (!Check(*this, TEXT("Model loads from the default config asset"), bLoaded, Error))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Model %s, %d characters, config %s"), *Model.GetModelVersion(), Model.GetNumCharacters(), *Model.GetConfigFile()));

	if (!TestTrue(FString::Printf(TEXT("%s exists"), *FaceMeshPackage), FPackageName::DoesPackageExist(*FaceMeshPackage)))
	{
		return false;
	}
	const USkeletalMesh* FaceMesh = LoadObject<USkeletalMesh>(nullptr, *FaceMeshPath);
	if (!TestNotNull(TEXT("Face archetype loads"), FaceMesh))
	{
		return false;
	}
	const IConsoleVariable* FreeBuffers = IConsoleManager::Get().FindConsoleVariable(TEXT("r.FreeSkeletalMeshBuffers"));
	const FSkeletalMeshLODInfo* LODInfo = FaceMesh->GetLODInfo(0);
	AddInfo(FString::Printf(TEXT("r.FreeSkeletalMeshBuffers %d, LOD 0 Allow CPU Access %s"), FreeBuffers ? FreeBuffers->GetInt() : -1,
		LODInfo && LODInfo->bAllowCPUAccess ? TEXT("yes") : TEXT("no")));

	FHeadMesh Head;
	bool bFullPrecisionUVs = false;
	const bool bHead = MakeHeadMeshFromRenderData(FaceMesh, NAME_None, 0, Head, bFullPrecisionUVs, Error);
	if (!Check(*this, TEXT("Head mesh from the render data"), bHead, Error))
	{
		return false;
	}
	FHeadMesh SecondHead;
	const bool bSecondHead = MakeHeadMeshFromRenderData(FaceMesh, NAME_None, SecondHead, Error);
	if (!Check(*this, TEXT("Second head mesh from the render data (LOD 0 form)"), bSecondHead, Error))
	{
		return false;
	}
	if (!TestEqual(TEXT("Head corners"), Head.Positions.Num(), ExpectedHeadCorners) || !TestEqual(TEXT("Head UVs per corner"), Head.UVs.Num(), Head.Positions.Num()))
	{
		return false;
	}
	TestEqual(TEXT("Head positions and UVs that are not finite"), CountNonFinite(Head), 0);
	TestTrue(TEXT("LOD 0 of the face archetype stores full precision UVs"), bFullPrecisionUVs);
	TestTrue(TEXT("Two reads of the render data give bitwise identical heads"), AreBitwiseEqual(Head.Positions, SecondHead.Positions) && AreBitwiseEqual(Head.UVs, SecondHead.UVs));

	const FString HeadHash = HashHead(Head);
	FString DerivedDataKeyHash = TEXT("n/a");
#if WITH_EDITORONLY_DATA
	if (const FSkeletalMeshRenderData* RenderData = FaceMesh->GetResourceForRendering())
	{
		DerivedDataKeyHash = HashBytes(*RenderData->DerivedDataKey, RenderData->DerivedDataKey.Len() * sizeof(TCHAR));
	}
#endif
	AddInfo(FString::Printf(TEXT("Head: %d corners, positions and UVs SHA1 %s; %s; render data DDC key SHA1 %s"), Head.Positions.Num(), *HeadHash,
		*DescribeHead(Head), *DerivedDataKeyHash));

	if (!FApp::CanEverRender())
	{
		// The layout's GPU data is uploaded by SetHeadMesh, so without an RHI the head is refused there.
		const bool bSet = Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error);
		TestFalse(TEXT("Without an RHI SetHeadMesh fails"), bSet);
		TestEqual(TEXT("Without an RHI the SetHeadMesh error"), Error, FString(NoRHIError));
		return true;
	}

	FSynthesizeParams Params;
	TArray<FColor> Pixels;
	if (!PrepareRequest(*this, TEXT("RuntimeSmoke"), Model, Head, Params, Pixels))
	{
		return false;
	}
	if (!Check(*this, TEXT("GetTexture"), Model.GetTexture(Pixels, Params, Error), Error))
	{
		return false;
	}
	TArray<FColor> RepeatPixels;
	RepeatPixels.SetNumUninitialized(Pixels.Num());
	if (Check(*this, TEXT("Second GetTexture on the same model"), Model.GetTexture(RepeatPixels, Params, Error), Error))
	{
		TestTrue(TEXT("Two requests on the same head give identical bytes"), AreBitwiseEqual(Pixels, RepeatPixels));
	}

	// A second model with its own load and the second head: the same inputs through FTextureModel must give the same bytes.
	FTextureModel ReferenceModel;
	ReferenceModel.SetLogName(TEXT("RuntimeSmokeReference"));
	FSynthesizeParams ReferenceParams;
	TArray<FColor> ReferencePixels;
	if (Check(*this, TEXT("Second model loads from the default config asset"), ReferenceModel.Load(FString(), Error), Error)
		&& PrepareRequest(*this, TEXT("RuntimeSmokeReference"), ReferenceModel, SecondHead, ReferenceParams, ReferencePixels)
		&& Check(*this, TEXT("GetTexture on the second model"), ReferenceModel.GetTexture(ReferencePixels, ReferenceParams, Error), Error))
	{
		TestTrue(TEXT("Both models have the same picker colors"), ReferenceParams.SkinColor == Params.SkinColor && ReferenceParams.LipColor == Params.LipColor);
		TestTrue(TEXT("A second model with the same head and inputs gives identical bytes"), AreBitwiseEqual(Pixels, ReferencePixels));
	}

	const FString TextureHash = HashBytes(Pixels.GetData(), Pixels.Num() * sizeof(FColor));
	AddInfo(FString::Printf(TEXT("Texture %dx%d BGRA8 (character %d, skin %s, lips %s): SHA1 %s"), Params.Resolution.X, Params.Resolution.Y, HFIndex,
		*Params.SkinColor.ToHex(), *Params.LipColor.ToHex(), *TextureHash));
	AddInfo(FString::Printf(TEXT("Runtime smoke result: build %s, head %s, texture %s"), FPlatformProperties::RequiresCookedData() ? TEXT("cooked") : TEXT("editor"),
		*HeadHash, *TextureHash));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
