// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Materials whose Substrate load steps need Engine, loaded in the process without Engine. Each must give an error that names
// it, which makes the cooker fail, because it would cook wrong without those steps.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "HAL/IConsoleManager.h"
#include "MaterialCookFixture.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionCollection.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionEditorOnlyData.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeLock.h"
#include "TestHarness.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::Cook::Tests
{
namespace
{

// Collects the errors that name one asset while it lives.
class FAssetErrors final : public FOutputDevice
{
public:
	explicit FAssetErrors(const FString& InAssetPath)
		: AssetPath(InAssetPath)
	{
		GLog->FlushThreadedLogs();
		GLog->AddOutputDevice(this);
	}

	virtual ~FAssetErrors() override
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if ((Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Error && FCString::Strstr(Text, *AssetPath))
		{
			FScopeLock Lock(&Mutex);
			Lines.Add(Text);
		}
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	TArray<FString> Get() const
	{
		GLog->FlushThreadedLogs();
		FScopeLock Lock(&Mutex);
		return Lines;
	}

private:
	const FString AssetPath;
	mutable FCriticalSection Mutex;
	TArray<FString> Lines;
};

// Turns Substrate on or off while in scope.
class FSubstrateSetting
{
public:
	explicit FSubstrateSetting(bool bEnable)
		: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("r.Substrate")))
	{
		REQUIRE(Variable);
		Variable->Set(bEnable ? 1 : 0, ECVF_SetByCode);
		REQUIRE(Variable->GetBool() == bEnable);
	}

	~FSubstrateSetting()
	{
		Variable->Unset(ECVF_SetByCode);
	}

	UE_NONCOPYABLE(FSubstrateSetting);

private:
	IConsoleVariable* Variable;
};

// Sets the version of FortniteMain in the custom versions of the saved package summary, which are a count and then each key with its version.
bool SetSavedFortniteMainVersion(const FString& Filename, int32 Version)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Filename))
	{
		return false;
	}

	const FGuid Key = FFortniteMainBranchObjectVersion::GUID;
	const uint32 KeyParts[4] = { Key.A, Key.B, Key.C, Key.D };
	for (int32 Offset = 0; Offset + 20 <= Bytes.Num(); ++Offset)
	{
		if (FMemory::Memcmp(Bytes.GetData() + Offset, KeyParts, sizeof(KeyParts)) == 0)
		{
			FMemory::Memcpy(Bytes.GetData() + Offset + sizeof(KeyParts), &Version, sizeof(Version));
			return FFileHelper::SaveArrayToFile(Bytes, *Filename);
		}
	}
	return false;
}

enum class EGraph
{
	// Base color is a constant and there is no Substrate expression.
	RootNode,
	// A slab is connected to Front Material.
	FrontMaterial,
	// A slab is in the graph and connected to nothing.
	LooseSlab,
	// A slab is in a function the material calls.
	SlabInFunction,
	// The graph selects the cloth shading model, which the shading models of the material have too.
	ShadingModel,
	// The graph selects the cloth shading model, which was not in the graph when the material collected its shading models.
	NewShadingModel,
	// The same for the cloth shading model in a layer of the material.
	NewShadingModelInLayer,
	// The graph selects the cloth shading model, and had default lit too when the material collected its shading models.
	RemovedShadingModel,
	// The shading model comes from the graph, which selects none, so the material is saved as default lit.
	NoShadingModel,
	// A slab is in a layer of the material.
	SlabInLayer,
};

// Adds an expression with one layer, Function, above the empty background to Material.
void AddLayer(UMaterial& Material, UMaterialFunction& Function)
{
	UMaterialExpressionMaterialAttributeLayers* Layers = NewObject<UMaterialExpressionMaterialAttributeLayers>(&Material);
	Layers->DefaultLayers.Layers[Layers->DefaultLayers.AppendBlendedLayer()] = &Function;
	// The default names are formatted texts, which don't load once the saved file has the older version of SetSavedFortniteMainVersion.
	for (FText& Name : Layers->DefaultLayers.EditorOnly.LayerNames)
	{
		Name = FText::GetEmpty();
	}
	Material.GetEditorOnlyData()->ExpressionCollection.AddExpression(Layers);
}

// Saves a material with Substrate off, loads it with Substrate as given and returns the errors naming it. bOld gives the saved
// file the version before slabs got their subsurface type.
TArray<FString> LoadErrors(EGraph Graph, bool bSubstrate, bool bOld)
{
	FMaterialCookFixture Fixture;
	UPackage* Package = Fixture.NewPackage(TEXT("SubstrateAsset"));
	UMaterial* Material = Fixture.NewAsset<UMaterial>(*Package, TEXT("Material"));
	const FString AssetPath = Material->GetPathName();
	UMaterialEditorOnlyData* EditorOnly = Material->GetEditorOnlyData();
	REQUIRE(EditorOnly);

	if (Graph == EGraph::RootNode)
	{
		UMaterialExpressionConstant3Vector* Color = NewObject<UMaterialExpressionConstant3Vector>(Material);
		EditorOnly->ExpressionCollection.AddExpression(Color);
		EditorOnly->BaseColor.Connect(0, Color);
	}
	else if (Graph == EGraph::SlabInFunction)
	{
		UMaterialFunction* Function = Fixture.NewAsset<UMaterialFunction>(*Package, TEXT("Function"));
		Function->GetEditorOnlyData()->ExpressionCollection.AddExpression(NewObject<UMaterialExpressionSubstrateSlabBSDF>(Function));
		UMaterialExpressionMaterialFunctionCall* Call = NewObject<UMaterialExpressionMaterialFunctionCall>(Material);
		Call->MaterialFunction = Function;
		EditorOnly->ExpressionCollection.AddExpression(Call);
	}
	else if (Graph == EGraph::SlabInLayer)
	{
		UMaterialFunction* Layer = Fixture.NewAsset<UMaterialFunctionMaterialLayer>(*Package, TEXT("Layer"));
		Layer->GetEditorOnlyData()->ExpressionCollection.AddExpression(NewObject<UMaterialExpressionSubstrateSlabBSDF>(Layer));
		AddLayer(*Material, *Layer);
	}
	else if (Graph == EGraph::ShadingModel || Graph == EGraph::NewShadingModel || Graph == EGraph::NewShadingModelInLayer || Graph == EGraph::RemovedShadingModel || Graph == EGraph::NoShadingModel)
	{
		if (Graph == EGraph::NewShadingModelInLayer)
		{
			UMaterialFunction* Layer = Fixture.NewAsset<UMaterialFunctionMaterialLayer>(*Package, TEXT("Layer"));
			UMaterialExpressionShadingModel* Expression = NewObject<UMaterialExpressionShadingModel>(Layer);
			Expression->ShadingModel = MSM_Cloth;
			Layer->GetEditorOnlyData()->ExpressionCollection.AddExpression(Expression);
			AddLayer(*Material, *Layer);
		}
		else if (Graph != EGraph::NoShadingModel)
		{
			UMaterialExpressionShadingModel* Expression = NewObject<UMaterialExpressionShadingModel>(Material);
			Expression->ShadingModel = MSM_Cloth;
			EditorOnly->ExpressionCollection.AddExpression(Expression);
			EditorOnly->ShadingModelFromMaterialExpression.Connect(0, Expression);
		}

		FMaterialShadingModelField SavedShadingModels(Graph == EGraph::ShadingModel ? MSM_Cloth : MSM_DefaultLit);
		if (Graph == EGraph::RemovedShadingModel)
		{
			SavedShadingModels.AddShadingModel(MSM_Cloth);
		}

		// Only Engine sets these from the graph, and there is no setter for both.
		const FProperty* ShadingModel = UMaterial::StaticClass()->FindPropertyByName(TEXT("ShadingModel"));
		const FProperty* ShadingModels = UMaterial::StaticClass()->FindPropertyByName(TEXT("ShadingModels"));
		REQUIRE(ShadingModel);
		REQUIRE(ShadingModels);
		*ShadingModel->ContainerPtrToValuePtr<TEnumAsByte<EMaterialShadingModel>>(Material) = MSM_FromMaterialExpression;
		*ShadingModels->ContainerPtrToValuePtr<FMaterialShadingModelField>(Material) = SavedShadingModels;
	}
	else
	{
		UMaterialExpressionSubstrateSlabBSDF* Slab = NewObject<UMaterialExpressionSubstrateSlabBSDF>(Material);
		EditorOnly->ExpressionCollection.AddExpression(Slab);
		if (Graph == EGraph::FrontMaterial)
		{
			EditorOnly->FrontMaterial.Connect(0, Slab);
		}
	}

	FSubstrateSetting Setting(bSubstrate);
	const FAssetErrors Errors(AssetPath);
	bool bEdited = !bOld;
	UMaterial* Loaded = Fixture.SaveEditAndReload<UMaterial>(*Package, TEXT("Material"), [&bEdited, bOld](const FString& Filename)
	{
		if (bOld)
		{
			bEdited = SetSavedFortniteMainVersion(Filename, FFortniteMainBranchObjectVersion::AddMaterialSubstrateSubsurfaceType - 1);
		}
	});
	REQUIRE(bEdited);
	REQUIRE(Loaded);
	return Errors.Get();
}

} // namespace

// Catches: a material with a Front Material cooking without the connected inputs and settings Engine derives from its graph.
TEST_CASE("RenderCooker::A material with a Front Material is an error without Engine", "[RenderCooker][Materials][Substrate]")
{
	const TArray<FString> Errors = LoadErrors(EGraph::FrontMaterial, true, false);
	INFO(FString::Join(Errors, TEXT(" | ")));
	REQUIRE(Errors.Num() == 1);
	CHECK(Errors[0].Contains(TEXT("Front Material")));
}

// Catches: an old slab cooking with the wrong subsurface type because Engine's conversion did not run.
TEST_CASE("RenderCooker::A material with a slab saved before the subsurface type is an error without Engine", "[RenderCooker][Materials][Substrate]")
{
	for (const EGraph Graph : { EGraph::LooseSlab, EGraph::SlabInFunction, EGraph::SlabInLayer })
	{
		const TArray<FString> Errors = LoadErrors(Graph, true, true);
		INFO(FString::Join(Errors, TEXT(" | ")));
		REQUIRE(Errors.Num() == 1);
		CHECK(Errors[0].Contains(TEXT("subsurface type")));
	}
}

// Catches: a material cooking for the shading models it had when it was saved, because a function or layer it uses got or lost one after that.
TEST_CASE("RenderCooker::A material whose graph has other shading models than it was saved with is an error without Engine", "[RenderCooker][Materials][Substrate]")
{
	for (const EGraph Graph : { EGraph::NewShadingModel, EGraph::NewShadingModelInLayer, EGraph::RemovedShadingModel })
	{
		const TArray<FString> Errors = LoadErrors(Graph, true, false);
		INFO(FString::Join(Errors, TEXT(" | ")));
		REQUIRE(Errors.Num() == 1);
		CHECK(Errors[0].Contains(TEXT("shading models")));
	}
}

// Catches: the error rejecting materials that load correctly without Engine.
TEST_CASE("RenderCooker::Materials that need no Substrate load step give no error without Engine", "[RenderCooker][Materials][Substrate]")
{
	SECTION("A material that uses the root node")
	{
		CHECK(LoadErrors(EGraph::RootNode, true, false).IsEmpty());
	}
	SECTION("A slab of the current version that no input reads")
	{
		CHECK(LoadErrors(EGraph::LooseSlab, true, false).IsEmpty());
	}
	SECTION("A material saved with all shading models of its graph")
	{
		CHECK(LoadErrors(EGraph::ShadingModel, true, false).IsEmpty());
	}
	SECTION("A material that takes its shading model from a graph without one")
	{
		CHECK(LoadErrors(EGraph::NoShadingModel, true, false).IsEmpty());
	}
	SECTION("Any material with Substrate off")
	{
		CHECK(LoadErrors(EGraph::FrontMaterial, false, false).IsEmpty());
		CHECK(LoadErrors(EGraph::LooseSlab, false, true).IsEmpty());
	}
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
