// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// What a material layer palette adds to the shader map id of an instance, in the cooker process without Engine.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "CoreGlobals.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCollection.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDeltaTime.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionEditorOnlyData.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionInterfaceEditorFunctions.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialFunctionMaterialLayerBlend.h"
#include "Materials/MaterialFunctionMaterialLayerBlendInstance.h"
#include "Materials/MaterialFunctionMaterialLayerInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterfaceEditorEvents.h"
#include "Materials/MaterialLayerPalette.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialShaderMapBuild.h"
#include "RenderCooker/TextureBuildData.h"
#include "RenderCookerTestShaders.h"
#include "Serialization/CompactBinary.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticParameterSet.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"
#include "UObject/ObjectSaveContext.h"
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

// An instance with a palette of one layer. The base material has no expressions, so what its id holds comes from the layer.
struct FPaletteKeyFixture
{
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer = CreatePaletteFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteKeyFixture"), 1);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstance = CreatePaletteFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyFixture"), *Layer);
	const TStrongObjectPtr<UMaterial> Material{NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient)};
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance{NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient)};
	const TUniquePtr<FMaterialResource> Resource = MakeUnique<FMaterialResource>();

	FPaletteKeyFixture()
	{
		Instance->Parent = Material.Get();
		Resource->SetMaterial(Material.Get(), Instance.Get(), SP_PCD3D_SM6, EMaterialQualityLevel::High);
		const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
		REQUIRE(Property);
		Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(Instance.Get())->MaterialLayerPalette.Layers.Add(LayerInstance.Get());
	}

	template <typename ExpressionType>
	ExpressionType* AddExpression() const
	{
		ExpressionType* Expression = NewObject<ExpressionType>(Layer.Get());
		Layer->GetEditorOnlyData()->ExpressionCollection.AddExpression(Expression);
		Expression->Function = Layer.Get();
		return Expression;
	}

	FMaterialShaderMapId BuildId() const
	{
		FMaterialShaderMapId Id;
		Resource->BuildShaderMapId(Id, nullptr);
		return Id;
	}
};

// Without the files in the id, an edit of one leaves the shaders of the instance stale.
TEST_CASE("RenderCooker::MaterialLayerPaletteKey::The files an entry includes are in the shader map id and the cook dependencies", "[RenderCooker][Materials]")
{
	const FString Existing = TEXT("/Engine/Public/Platform.ush");
	const FString Missing = TEXT("/Engine/Private/PaletteKeyTestMissing.ush");
	const FPaletteKeyFixture Fixture;
	const uint64 HashWithoutInclude = Fixture.BuildId().ExpressionIncludesHash;

	// A missing file can't be hashed, and is left out as it is for a material's own expressions.
	UMaterialExpressionCustom* Custom = Fixture.AddExpression<UMaterialExpressionCustom>();
	Custom->IncludeFilePaths = { Missing };
	CHECK(Fixture.BuildId().ExpressionIncludesHash == HashWithoutInclude);
	Custom->IncludeFilePaths = { Missing, Existing };
	CHECK(Fixture.BuildId().ExpressionIncludesHash != HashWithoutInclude);

	// An incremental cook hashes the recorded files again to tell whether the instance has to be cooked.
	const ITargetPlatform* TargetPlatform = GetTestTargetPlatform();
	REQUIRE(TargetPlatform);
	FObjectSaveContextData SaveContext(Fixture.Instance->GetPackage(), TargetPlatform, TEXT(""), SAVE_None);
	FMaterialResourceForCooking ResourceForCooking;
	ResourceForCooking.Resource = Fixture.Resource.Get();
	ResourceForCooking.Platform = SP_PCD3D_SM6;
	UE::MaterialInterface::Private::RecordMaterialDependenciesForCook(FCookEventContext(SaveContext), { ResourceForCooking });
	const TArray<FCookDependency>* Dependencies = SaveContext.BuildResultDependencies.Find(BuildResult::NAME_Load);
	REQUIRE(Dependencies);
	REQUIRE(Dependencies->Num() == 1);

	// The arguments are a version and the resources, each of which starts with its platform and its files.
	TArray<FString> Recorded;
	FCbFieldViewIterator Argument = (*Dependencies)[0].GetFunctionArgs();
	++Argument;
	for (FCbFieldView RecordedResource : Argument.AsArrayView())
	{
		FCbFieldViewIterator Element = RecordedResource.AsArrayView().CreateViewIterator();
		++Element;
		for (FCbFieldView Path : Element.AsArrayView())
		{
			Recorded.Emplace(Path.AsString());
		}
	}
	CHECK(Recorded.Contains(Existing));
	CHECK_FALSE(Recorded.Contains(Missing));
}

// The state id of a nested instance does not change with the texture, so without the texture in the id the layer samples it the old way.
TEST_CASE("RenderCooker::MaterialLayerPaletteKey::The textures a nested function instance binds are in the shader map id", "[RenderCooker][Materials]")
{
	const FPaletteKeyFixture Fixture;
	const TStrongObjectPtr<UMaterialFunction> Nested = CreatePaletteFunction<UMaterialFunction>(TEXT("MF_PaletteKeyNested"), 2);
	const TStrongObjectPtr<UMaterialFunctionInstance> NestedInstance = CreatePaletteFunctionInstance<UMaterialFunctionInstance>(TEXT("MFI_PaletteKeyNested"), *Nested);
	NestedInstance->StateId = FGuid(3, 0, 0, 0);
	UMaterialExpressionMaterialFunctionCall* Call = Fixture.AddExpression<UMaterialExpressionMaterialFunctionCall>();
	Call->MaterialFunction = NestedInstance.Get();
	Fixture.Layer->GetPartial<FMaterialFunctionInterfaceEditorFunctions>().UpdateDependentFunctionCandidates();

	// An instance without such an override adds nothing but the state ids.
	CHECK(Fixture.BuildId().ReferencedFunctions.Num() == 5);

	const TStrongObjectPtr<UTexture2D> Texture = CreatePaletteObject<UTexture2D>(TEXT("T_PaletteKeyNested"));
	NestedInstance->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("Texture")), Texture.Get());
	const TArray<FGuid> Ids = Fixture.BuildId().ReferencedFunctions;
	CHECK(Ids.Num() == 6);
	CHECK(Fixture.BuildId().ReferencedFunctions == Ids);
	Texture->AddressX = TA_Clamp;
	CHECK(Fixture.BuildId().ReferencedFunctions != Ids);

	// An instance of that instance inherits the texture.
	const TStrongObjectPtr<UMaterialFunctionInstance> NestedChild = CreatePaletteFunctionInstance<UMaterialFunctionInstance>(TEXT("MFI_PaletteKeyNestedChild"), *NestedInstance);
	NestedChild->StateId = FGuid(4, 0, 0, 0);
	Call->MaterialFunction = NestedChild.Get();
	Fixture.Layer->GetPartial<FMaterialFunctionInterfaceEditorFunctions>().UpdateDependentFunctionCandidates();
	const TArray<FGuid> ChildIds = Fixture.BuildId().ReferencedFunctions;
	Texture->AddressX = TA_Mirror;
	CHECK(Fixture.BuildId().ReferencedFunctions != ChildIds);
}

// The load gives a collection a new id when its base changed since it was saved, or when it has none.
TEST_CASE("RenderCooker::MaterialLayerPaletteKey::The shader map id has the id a parameter collection gets when it loads", "[RenderCooker][Materials]")
{
	const FPaletteKeyFixture Fixture;
	const TStrongObjectPtr<UMaterialParameterCollection> Collection = CreatePaletteObject<UMaterialParameterCollection>(TEXT("MPC_PaletteKeyNotLoaded"));
	Collection->StateId = FGuid();
	Collection->SetFlags(RF_NeedPostLoad);
	Fixture.LayerInstance->ParameterCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("Collection")), Collection.Get());

	const FMaterialShaderMapId Id = Fixture.BuildId();
	CHECK(Collection->StateId.IsValid());
	CHECK(Id.ReferencedParameterCollections == TArray<FGuid>({ Collection->StateId }));
}

// The expressions of a function instance are those of its base function, so the texture it binds isn't found through them. Without
// it in the id, a material keeps reading the texture the old way after a setting such as sRGB changes.
TEST_CASE("RenderCooker::MaterialShaderMapKey::The textures a called function instance binds are in the shader map id", "[RenderCooker][Materials]")
{
	const TStrongObjectPtr<UMaterialFunction> Function = CreatePaletteFunction<UMaterialFunction>(TEXT("MF_TextureKey"), 1);
	const TStrongObjectPtr<UMaterialFunctionInstance> FunctionInstance = CreatePaletteFunctionInstance<UMaterialFunctionInstance>(TEXT("MFI_TextureKey"), *Function);
	FunctionInstance->StateId = FGuid(2, 0, 0, 0);
	const auto NewCaller = [](UMaterialFunctionInterface& Called)
	{
		TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		UMaterialExpressionMaterialFunctionCall* Call = NewObject<UMaterialExpressionMaterialFunctionCall>(Material.Get());
		Call->Material = Material.Get();
		Call->MaterialFunction = &Called;
		Material->GetEditorOnlyData()->ExpressionCollection.AddExpression(Call);
		Material->UpdateCachedExpressionData();
		return Material;
	};
	const TStrongObjectPtr<UMaterial> Caller = NewCaller(*FunctionInstance);
	const TStrongObjectPtr<UMaterial> Other = NewCaller(*Function);
	const auto BuildId = [](UMaterial& Material, UMaterialInstance* Instance = nullptr)
	{
		FMaterialResource Resource;
		Resource.SetMaterial(&Material, Instance, SP_PCD3D_SM6, EMaterialQualityLevel::High);
		FMaterialShaderMapId Id;
		Resource.BuildShaderMapId(Id, nullptr);
		return Id;
	};
	const FMaterialShaderMapId Without = BuildId(*Caller);
	const FMaterialShaderMapId OtherId = BuildId(*Other);

	const TStrongObjectPtr<UTexture2D> Texture = CreatePaletteObject<UTexture2D>(TEXT("T_TextureKey"));
	Texture->SRGB = true;
	FunctionInstance->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("Texture")), Texture.Get());
	const FMaterialShaderMapId With = BuildId(*Caller);
	CHECK(With != Without);
	CHECK(BuildId(*Caller) == With);

	// An edit of the texture gives another id, and the editor recompiles the material for it.
	Texture->SRGB = false;
	CHECK(BuildId(*Caller) != With);
	CHECK(Caller->GetPartial<FMaterialBuildData>().NeedsRecompileForTextureEdit(Texture.Get()));

	// An instance of that instance inherits the texture.
	const TStrongObjectPtr<UMaterialFunctionInstance> ChildInstance = CreatePaletteFunctionInstance<UMaterialFunctionInstance>(TEXT("MFI_TextureKeyChild"), *FunctionInstance);
	ChildInstance->StateId = FGuid(3, 0, 0, 0);
	const TStrongObjectPtr<UMaterial> ChildCaller = NewCaller(*ChildInstance);
	const FMaterialShaderMapId ChildId = BuildId(*ChildCaller);
	Texture->SRGB = true;
	CHECK(BuildId(*ChildCaller) != ChildId);

	// Two textures that swap their settings change what each parameter samples.
	const TStrongObjectPtr<UTexture2D> SecondTexture = CreatePaletteObject<UTexture2D>(TEXT("T_TextureKeySecond"));
	SecondTexture->SRGB = false;
	FunctionInstance->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("SecondTexture")), SecondTexture.Get());
	const FMaterialShaderMapId BeforeSwap = BuildId(*Caller);
	Texture->SRGB = false;
	SecondTexture->SRGB = true;
	CHECK(BuildId(*Caller) != BeforeSwap);

	// A material without such a texture keeps its id.
	CHECK(BuildId(*Other) == OtherId);
	CHECK_FALSE(Other->GetPartial<FMaterialBuildData>().NeedsRecompileForTextureEdit(Texture.Get()));
}

// The base material doesn't have the layers an instance puts in place of its own, so the textures those bind must come from the instance.
TEST_CASE("RenderCooker::MaterialShaderMapKey::The textures the layers of an instance bind are in its shader map id", "[RenderCooker][Materials]")
{
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer = CreatePaletteFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_LayerTextureKey"), 1);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstance = CreatePaletteFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_LayerTextureKey"), *Layer);
	LayerInstance->StateId = FGuid(2, 0, 0, 0);
	const TStrongObjectPtr<UTexture2D> Texture = CreatePaletteObject<UTexture2D>(TEXT("T_LayerTextureKey"));
	Texture->SRGB = true;
	LayerInstance->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("Texture")), Texture.Get());

	const TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionMaterialAttributeLayers* Layers = NewObject<UMaterialExpressionMaterialAttributeLayers>(Material.Get());
	Layers->Material = Material.Get();
	Layers->DefaultLayers.AppendBlendedLayer();
	Layers->DefaultLayers.Layers[0] = Layer.Get();
	Layers->RebuildLayerGraph(false);
	Material->GetEditorOnlyData()->ExpressionCollection.AddExpression(Layers);
	Material->UpdateCachedExpressionData();

	FMaterialLayersFunctions InstanceLayers = Layers->DefaultLayers;
	InstanceLayers.Layers[0] = LayerInstance.Get();
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	Instance->Parent = Material.Get();
	const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
	REQUIRE(Property);
	FStaticParameterSetRuntimeData& StaticParameters = *Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(Instance.Get());
	StaticParameters.bHasMaterialLayers = true;
	StaticParameters.MaterialLayers = InstanceLayers.GetRuntime();
	Instance->GetEditorOnlyData()->StaticParameters.MaterialLayers = InstanceLayers.EditorOnly;
	Instance->UpdateCachedData();

	const auto BuildId = [&Material](UMaterialInstance* KeyedInstance)
	{
		FMaterialResource Resource;
		Resource.SetMaterial(Material.Get(), KeyedInstance, SP_PCD3D_SM6, EMaterialQualityLevel::High);
		FMaterialShaderMapId Id;
		Resource.BuildShaderMapId(Id, nullptr);
		return Id;
	};
	const FMaterialShaderMapId InstanceId = BuildId(Instance.Get());
	const FMaterialShaderMapId MaterialId = BuildId(nullptr);
	Texture->SRGB = false;
	CHECK(BuildId(Instance.Get()) != InstanceId);
	CHECK(BuildId(nullptr) == MaterialId);

	// A layer that is no instance binds the textures of its expressions, which the material doesn't have either.
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> OtherLayer = CreatePaletteFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_LayerTextureKeyOther"), 3);
	UMaterialExpressionTextureObject* TextureObject = NewObject<UMaterialExpressionTextureObject>(OtherLayer.Get());
	TextureObject->Function = OtherLayer.Get();
	TextureObject->Texture = Texture.Get();
	OtherLayer->GetEditorOnlyData()->ExpressionCollection.AddExpression(TextureObject);
	InstanceLayers.Layers[0] = OtherLayer.Get();
	StaticParameters.MaterialLayers = InstanceLayers.GetRuntime();
	Instance->UpdateCachedData();
	const FMaterialShaderMapId OtherLayerId = BuildId(Instance.Get());
	Texture->SRGB = true;
	CHECK(BuildId(Instance.Get()) != OtherLayerId);
	CHECK(BuildId(nullptr) == MaterialId);
}

// The id hashes the guid of each static parameter. A cooker without Engine, where GIsEditor is false, that leaves a guid out gives the
// same instance another key than a cooker with Engine, so the two don't share its shaders.
TEST_CASE("RenderCooker::MaterialShaderMapKey::A static parameter saved without a guid has the same id as with Engine", "[RenderCooker][Materials]")
{
	TGuardValue<bool> InCook(PRIVATE_GIsRunningCookCommandlet, true);
	TGuardValue<bool> NotInEditor(GIsEditor, false);

	const TStrongObjectPtr<UMaterial> Material = CreatePaletteObject<UMaterial>(TEXT("M_StaticParameterKey"));
	UMaterialExpressionStaticBoolParameter* Switch = NewObject<UMaterialExpressionStaticBoolParameter>(Material.Get(), TEXT("Switch"));
	Switch->Material = Material.Get();
	Switch->ParameterName = TEXT("Switch");
	Material->GetEditorOnlyData()->ExpressionCollection.AddExpression(Switch);

	// A parameter without a guid gets one from its path, the same with Engine, where GIsEditor is true.
	{
		TGuardValue<bool> InEditor(GIsEditor, true);
		Switch->ExpressionGUID.Invalidate();
		Switch->UpdateParameterGuid(false, false);
	}
	const FGuid GuidWithEngine = Switch->ExpressionGUID;
	REQUIRE(GuidWithEngine.IsValid());
	Switch->ExpressionGUID.Invalidate();
	Switch->UpdateParameterGuid(false, false);
	CHECK(Switch->ExpressionGUID == GuidWithEngine);

	// An override without a guid takes that of the parameter it names.
	Switch->ExpressionGUID = GuidWithEngine;
	Material->UpdateCachedExpressionData();
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreatePaletteObject<UMaterialInstanceConstant>(TEXT("MI_StaticParameterKey"));
	Instance->Parent = Material.Get();
	const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
	REQUIRE(Property);
	TArray<FStaticSwitchParameter>& Overrides = Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(Instance.Get())->StaticSwitchParameters;
	Overrides.Emplace(FMaterialParameterInfo(TEXT("Switch")), true, true, GuidWithEngine);
	const auto BuildId = [&Material, &Instance]()
	{
		FMaterialResource Resource;
		Resource.SetMaterial(Material.Get(), Instance.Get(), SP_PCD3D_SM6, EMaterialQualityLevel::High);
		FMaterialShaderMapId Id;
		Resource.BuildShaderMapId(Id, nullptr);
		return Id;
	};
	const FMaterialShaderMapId IdWithEngine = BuildId();
	Overrides[0].ExpressionGUID.Invalidate();
	REQUIRE(BuildId() != IdWithEngine);
	Instance->GetPartial<FMaterialInterfaceEditorEvents>().UpdateParameters();
	CHECK(BuildId() == IdWithEngine);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
