// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// What a material layer palette adds to the shader map id of an instance, in the cooker process without Engine.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "Engine/TextureCollection.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionDeltaTime.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionEditorOnlyData.h"
#include "Materials/MaterialFunctionInterfaceEditorFunctions.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialFunctionMaterialLayerBlend.h"
#include "Materials/MaterialFunctionMaterialLayerBlendInstance.h"
#include "Materials/MaterialFunctionMaterialLayerInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialLayerPalette.h"
#include "Materials/MaterialParameterCollection.h"
#include "RenderCooker/TextureBuildData.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticParameterSet.h"
#include "TestHarness.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "VT/RuntimeVirtualTexture.h"

namespace UE::Cook::Tests
{

// The ids hash object paths, so the objects have fixed names.
template <typename ObjectType>
static TStrongObjectPtr<ObjectType> CreatePaletteObject(const TCHAR* Name)
{
	return TStrongObjectPtr<ObjectType>(NewObject<ObjectType>(GetTransientPackage(), Name, RF_Transient));
}

template <typename FunctionType>
static TStrongObjectPtr<FunctionType> CreatePaletteFunction(const TCHAR* Name, uint32 StateId)
{
	TStrongObjectPtr<FunctionType> Function = CreatePaletteObject<FunctionType>(Name);
	Function->StateId = FGuid(StateId, 0, 0, 0);
	return Function;
}

template <typename InstanceType>
static TStrongObjectPtr<InstanceType> CreatePaletteFunctionInstance(const TCHAR* Name, UMaterialFunctionInterface& Parent)
{
	TStrongObjectPtr<InstanceType> Instance = CreatePaletteObject<InstanceType>(Name);
	Instance->Parent = &Parent;
	return Instance;
}

// The values are those of System.Engine.Materials.MaterialLayers.Palette.PinnedShaderMapId, which builds the same palette with Engine.
// Other values here give the same instance another key in each cooker. A missing palette leaves the shaders of an instance stale
// when its palette changes.
TEST_CASE("RenderCooker::MaterialLayerPaletteKey::A palette adds the same ids to the shader map id as with Engine", "[RenderCooker][Materials]")
{
	// A layer that calls a function, a layer without one and a blend. The second layer instance has a parent instance.
	const TStrongObjectPtr<UMaterialFunction> Called = CreatePaletteFunction<UMaterialFunction>(TEXT("MF_PaletteKeyTest"), 1);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> LayerA = CreatePaletteFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteKeyTest_A"), 2);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> LayerB = CreatePaletteFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteKeyTest_B"), 3);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerBlend> Blend = CreatePaletteFunction<UMaterialFunctionMaterialLayerBlend>(TEXT("MLB_PaletteKeyTest"), 4);
	UMaterialExpressionMaterialFunctionCall* Call = NewObject<UMaterialExpressionMaterialFunctionCall>(LayerA.Get());
	LayerA->GetEditorOnlyData()->ExpressionCollection.AddExpression(Call);
	Call->Function = LayerA.Get();
	Call->MaterialFunction = Called.Get();
	LayerA->GetPartial<FMaterialFunctionInterfaceEditorFunctions>().UpdateDependentFunctionCandidates();

	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstanceA = CreatePaletteFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyTest_A"), *LayerA);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> ParentInstanceB = CreatePaletteFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyTest_ParentB"), *LayerB);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstanceB = CreatePaletteFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyTest_B"), *ParentInstanceB);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerBlendInstance> BlendInstance = CreatePaletteFunctionInstance<UMaterialFunctionMaterialLayerBlendInstance>(TEXT("MLBI_PaletteKeyTest"), *Blend);

	// One override of each kind the ids hash.
	const TStrongObjectPtr<UMaterialParameterCollection> Collection = CreatePaletteObject<UMaterialParameterCollection>(TEXT("MPC_PaletteKeyTest"));
	Collection->StateId = FGuid(5, 0, 0, 0);
	const TStrongObjectPtr<UTextureCollection> TextureCollection = CreatePaletteObject<UTextureCollection>(TEXT("TC_PaletteKeyTest"));
	const TStrongObjectPtr<UTexture2D> Texture = CreatePaletteObject<UTexture2D>(TEXT("T_PaletteKeyTest"));
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Mirror;
	FTextureSource& TextureSource = Texture->GetPartial<FTextureBuildData>().Source;
	TextureSource.Init(8, 2, 1, 1, TSF_BGRA8);
	const TStrongObjectPtr<UStaticSparseVolumeTexture> SparseVolumeTexture = CreatePaletteObject<UStaticSparseVolumeTexture>(TEXT("SVT_PaletteKeyTest"));
	SparseVolumeTexture->AddressX = TA_Clamp;
	const TStrongObjectPtr<URuntimeVirtualTexture> RuntimeVirtualTexture = CreatePaletteObject<URuntimeVirtualTexture>(TEXT("RVT_PaletteKeyTest"));
	const FBoolProperty* AdaptiveProperty = FindFProperty<FBoolProperty>(URuntimeVirtualTexture::StaticClass(), TEXT("bAdaptive"));
	REQUIRE(AdaptiveProperty);
	AdaptiveProperty->SetPropertyValue_InContainer(RuntimeVirtualTexture.Get(), true);

	LayerInstanceB->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("Switch")), true, true, FGuid());
	ParentInstanceB->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("NotOverridden")), true, false, FGuid());
	ParentInstanceB->StaticComponentMaskParameterValues.Emplace(FMaterialParameterInfo(TEXT("Mask")), true, false, true, false, true, FGuid());
	LayerInstanceB->ParameterCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("Collection")), Collection.Get());
	LayerInstanceB->TextureCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("TextureCollection")), TextureCollection.Get());
	LayerInstanceB->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("Texture")), Texture.Get());
	LayerInstanceB->SparseVolumeTextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("SparseVolumeTexture")), SparseVolumeTexture.Get());
	LayerInstanceB->RuntimeVirtualTextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("RuntimeVirtualTexture")), RuntimeVirtualTexture.Get());

	const TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	Instance->Parent = Material.Get();
	FMaterialResource Resource;
	Resource.SetMaterial(Material.Get(), Instance.Get(), SP_PCD3D_SM6, EMaterialQualityLevel::High);
	auto BuildId = [&Resource]()
	{
		FMaterialShaderMapId Id;
		Resource.BuildShaderMapId(Id, nullptr);
		return Id;
	};
	CHECK(BuildId().ReferencedFunctions.IsEmpty());

	// The property is private, and only Engine has a setter.
	const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
	REQUIRE(Property);
	FMaterialLayerPalette& Palette = Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(Instance.Get())->MaterialLayerPalette;
	Palette.Layers.Add(LayerInstanceA.Get());
	Palette.Layers.Add(LayerInstanceB.Get());
	Palette.Blends.Add(BlendInstance.Get());

	const FMaterialShaderMapId Id = BuildId();
	const TArray<FGuid> ExpectedIds =
	{
		FGuid(0x00000002, 0x00000001, 0x444C4B30, 0x00000001), // Two layers and one blend
		FGuid(2, 0, 0, 0), // Layer A
		FGuid(1, 0, 0, 0), // The function it calls
		FGuid(0xE006C169, 0xB0B5DE5B, 0x444C4B30, 0x00000000), // Its overrides, none
		FGuid(3, 0, 0, 0), // Layer B
		FGuid(0xE205A15A, 0x1BF87536, 0x444C4B30, 0x00000000), // Its overrides, one of each kind
		FGuid(4, 0, 0, 0), // The blend
		FGuid(0xE006C169, 0xB0B5DE5B, 0x444C4B30, 0x00000000), // Its overrides, none
	};
	REQUIRE(Id.ReferencedFunctions.Num() == ExpectedIds.Num());
	for (int32 Index = 0; Index < ExpectedIds.Num(); ++Index)
	{
		INFO(Index);
		CHECK(Id.ReferencedFunctions[Index].ToString() == ExpectedIds[Index].ToString());
	}
	CHECK(Id.ReferencedParameterCollections == TArray<FGuid>({ Collection->StateId }));

	// A virtual texture sample reads the aspect ratio of its texture's source, not its size.
	TextureSource.Init(16, 4, 1, 1, TSF_BGRA8);
	CHECK(BuildId().ReferencedFunctions == Id.ReferencedFunctions);
	TextureSource.Init(8, 4, 1, 1, TSF_BGRA8);
	CHECK(BuildId().ReferencedFunctions != Id.ReferencedFunctions);

	// The base material does not list what the expressions of an entry reference, so the palette adds it.
	UMaterialExpressionDeltaTime* DeltaTime = NewObject<UMaterialExpressionDeltaTime>(LayerB.Get());
	LayerB->GetEditorOnlyData()->ExpressionCollection.AddExpression(DeltaTime);
	DeltaTime->Function = LayerB.Get();
	CHECK(BuildId().ExternalCodeReferencesHash != Id.ExternalCodeReferencesHash);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
