// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureCollection.h"
#include "HAL/IConsoleManager.h"
#include "MaterialShared.h"
#include "Materials/MaterialLayerPalette.h"
#include "Materials/MaterialLayerPaletteUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionDeltaTime.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionBuildData.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialFunctionMaterialLayerBlend.h"
#include "Materials/MaterialFunctionMaterialLayerBlendInstance.h"
#include "Materials/MaterialFunctionMaterialLayerInstance.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialParameterCollection.h"
#include "RenderCooker/TextureBuildData.h"
#include "RHIShaderPlatform.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticParameterSet.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "VT/RuntimeVirtualTexture.h"

namespace UE::MaterialLayerPaletteTests
{
	static const FName SwitchName("UseRed");

	template <typename ExpressionType>
	static ExpressionType* AddPaletteFunctionExpression(UMaterialFunction& InOutFunction)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&InOutFunction);
		InOutFunction.GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection().AddExpression(Expression);
		Expression->Function = &InOutFunction;
		return Expression;
	}

	/** Gives InOutFunction a single output that picks one of two colours with the static switch UseRed. */
	static void BuildFunctionWithStaticSwitch(UMaterialFunction& InOutFunction, FGuid& OutSwitchGuid)
	{
		UMaterialExpressionConstant3Vector* Red = AddPaletteFunctionExpression<UMaterialExpressionConstant3Vector>(InOutFunction);
		Red->Constant = FLinearColor::Red;
		UMaterialExpressionConstant3Vector* Green = AddPaletteFunctionExpression<UMaterialExpressionConstant3Vector>(InOutFunction);
		Green->Constant = FLinearColor::Green;

		UMaterialExpressionStaticSwitchParameter* Switch = AddPaletteFunctionExpression<UMaterialExpressionStaticSwitchParameter>(InOutFunction);
		Switch->ParameterName = SwitchName;
		Switch->DefaultValue = false;
		Switch->UpdateParameterGuid(true, true);
		Switch->A.Connect(0, Red);
		Switch->B.Connect(0, Green);
		OutSwitchGuid = Switch->ExpressionGUID;

		UMaterialExpressionFunctionOutput* Output = AddPaletteFunctionExpression<UMaterialExpressionFunctionOutput>(InOutFunction);
		Output->OutputName = TEXT("Result");
		Output->A.Connect(0, Switch);
		Output->ConditionallyGenerateId(true);

		// Materials using the function key on its state id, two functions never share one.
		InOutFunction.StateId = FGuid::NewGuid();
	}

	template <typename FunctionType>
	static TStrongObjectPtr<FunctionType> CreateFunction(TCHAR const* InName, const EMaterialFunctionUsage InUsage, FGuid& OutSwitchGuid)
	{
		TStrongObjectPtr<FunctionType> Function(NewObject<FunctionType>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), FunctionType::StaticClass(), InName), RF_Transient));
		Function->SetMaterialFunctionUsage(InUsage);
		BuildFunctionWithStaticSwitch(*Function, OutSwitchGuid);
		return Function;
	}

	template <typename InstanceType>
	static TStrongObjectPtr<InstanceType> CreateFunctionInstance(UMaterialFunctionInterface* InParent, TCHAR const* InName, const bool bInFinal)
	{
		TStrongObjectPtr<InstanceType> Instance(NewObject<InstanceType>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), InstanceType::StaticClass(), InName), RF_Transient));
		Instance->SetParent(InParent);
		Instance->bFinal = bInFinal;
		Instance->StateId = FGuid::NewGuid();
		return Instance;
	}

	// The ids hash object paths and the palette sorts by them, so the objects of the test that pins the ids have fixed names.
	template <typename ObjectType>
	static TStrongObjectPtr<ObjectType> CreateNamed(const TCHAR* Name)
	{
		return TStrongObjectPtr<ObjectType>(NewObject<ObjectType>(GetTransientPackage(), Name, RF_Transient));
	}

	template <typename FunctionType>
	static TStrongObjectPtr<FunctionType> CreateNamedFunction(const TCHAR* Name, EMaterialFunctionUsage Usage, uint32 StateId)
	{
		TStrongObjectPtr<FunctionType> Function = CreateNamed<FunctionType>(Name);
		Function->SetMaterialFunctionUsage(Usage);
		Function->StateId = FGuid(StateId, 0, 0, 0);
		return Function;
	}

	template <typename InstanceType>
	static TStrongObjectPtr<InstanceType> CreateNamedFunctionInstance(const TCHAR* Name, UMaterialFunctionInterface& Parent)
	{
		TStrongObjectPtr<InstanceType> Instance = CreateNamed<InstanceType>(Name);
		Instance->SetParent(&Parent);
		Instance->bFinal = true;
		return Instance;
	}

	static TStrongObjectPtr<UMaterial> CreatePaletteMaterial()
	{
		return TStrongObjectPtr<UMaterial>(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	}

	static TStrongObjectPtr<UMaterialInstanceConstant> CreatePaletteInstance(UMaterial& InParent, const bool bInFinal)
	{
		TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
		Instance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(&InParent, false);
		Instance->bFinal = bInFinal;
		return Instance;
	}

	static FMaterialShaderMapId BuildShaderMapId(UMaterial& InMaterial, UMaterialInstance& InInstance)
	{
		FMaterialResource Resource;
		Resource.SetMaterial(&InMaterial, &InInstance, GMaxRHIShaderPlatform, EMaterialQualityLevel::High);
		FMaterialShaderMapId ShaderMapId;
		Resource.BuildShaderMapId(ShaderMapId, nullptr);
		return ShaderMapId;
	}

	static bool AreIdsEqual(FMaterialShaderMapId const& InA, FMaterialShaderMapId const& InB)
	{
		return InA.ReferencedFunctions == InB.ReferencedFunctions && InA.GetMaterialHash() == InB.GetMaterialHash();
	}

	/** Two final layer instances of two base layers and one final blend instance. */
	struct FPaletteAssets
	{
		FGuid LayerSwitchGuidA;
		FGuid LayerSwitchGuidB;
		FGuid BlendSwitchGuid;
		TStrongObjectPtr<UMaterialFunctionMaterialLayer> LayerA;
		TStrongObjectPtr<UMaterialFunctionMaterialLayer> LayerB;
		TStrongObjectPtr<UMaterialFunctionMaterialLayerBlend> Blend;
		TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstanceA;
		TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstanceB;
		TStrongObjectPtr<UMaterialFunctionMaterialLayerBlendInstance> BlendInstance;

		FPaletteAssets()
		{
			LayerA = CreateFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteTest_A"), EMaterialFunctionUsage::MaterialLayer, LayerSwitchGuidA);
			LayerB = CreateFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteTest_B"), EMaterialFunctionUsage::MaterialLayer, LayerSwitchGuidB);
			Blend = CreateFunction<UMaterialFunctionMaterialLayerBlend>(TEXT("MLB_PaletteTest"), EMaterialFunctionUsage::MaterialLayerBlend, BlendSwitchGuid);
			LayerInstanceA = CreateFunctionInstance<UMaterialFunctionMaterialLayerInstance>(LayerA.Get(), TEXT("MLI_PaletteTest_A"), true);
			LayerInstanceB = CreateFunctionInstance<UMaterialFunctionMaterialLayerInstance>(LayerB.Get(), TEXT("MLI_PaletteTest_B"), true);
			BlendInstance = CreateFunctionInstance<UMaterialFunctionMaterialLayerBlendInstance>(Blend.Get(), TEXT("MLBI_PaletteTest"), true);
		}

		FMaterialLayerPalette MakePalette() const
		{
			FMaterialLayerPalette Palette;
			Palette.Layers.Add(LayerInstanceA.Get());
			Palette.Layers.Add(LayerInstanceB.Get());
			Palette.Blends.Add(BlendInstance.Get());
			return Palette;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerPaletteEqualityTest,
	"System.Engine.Materials.MaterialLayers.Palette.Equality",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerPaletteEqualityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerPaletteTests;

	// Ordinal order is B, a, c. Ignoring case it is a, B, c.
	auto CreateNamedFunction = [](TCHAR const* InName)
	{
		return TStrongObjectPtr<UMaterialFunction>(NewObject<UMaterialFunction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterialFunction::StaticClass(), InName), RF_Transient));
	};
	const TStrongObjectPtr<UMaterialFunction> FunctionA = CreateNamedFunction(TEXT("MaterialLayerPaletteSort_a"));
	const TStrongObjectPtr<UMaterialFunction> FunctionB = CreateNamedFunction(TEXT("MaterialLayerPaletteSort_B"));
	const TStrongObjectPtr<UMaterialFunction> FunctionC = CreateNamedFunction(TEXT("MaterialLayerPaletteSort_c"));

	// Palette equality
	{
		FMaterialLayerPalette Palette;
		Palette.Layers = { FunctionA.Get(), FunctionB.Get() };
		Palette.Blends = { FunctionC.Get() };
		UTEST_FALSE(TEXT("A palette with entries is not empty"), Palette.IsEmpty());
		UTEST_TRUE(TEXT("A default palette is empty"), FMaterialLayerPalette().IsEmpty());

		FMaterialLayerPalette Same = Palette;
		UTEST_TRUE(TEXT("Equal palettes hash the same"), GetTypeHash(Same) == GetTypeHash(Palette));

		FMaterialLayerPalette Reordered = Palette;
		Reordered.Layers = { FunctionB.Get(), FunctionA.Get() };
		UTEST_TRUE(TEXT("The order of the entries is part of a palette"), Reordered != Palette);

		FMaterialLayerPalette Moved;
		Moved.Layers = { FunctionA.Get() };
		Moved.Blends = { FunctionB.Get(), FunctionC.Get() };
		UTEST_TRUE(TEXT("A layer is not a blend"), Moved != Palette);
	}

	// Sort order
	{
		FMaterialLayerPalette Palette;
		Palette.Layers = { nullptr, FunctionC.Get(), FunctionB.Get(), nullptr, FunctionA.Get() };
		Palette.Blends = { FunctionB.Get(), nullptr, FunctionA.Get() };
		UE::MaterialLayers::SortPaletteEntries(Palette);

		UTEST_TRUE(TEXT("Sorting keeps every layer"), Palette.Layers.Num() == 5);
		UTEST_TRUE(TEXT("Layers sort by path ignoring case"), Palette.Layers[0] == FunctionA.Get() && Palette.Layers[1] == FunctionB.Get() && Palette.Layers[2] == FunctionC.Get());
		UTEST_TRUE(TEXT("Null layers sort last"), Palette.Layers[3] == nullptr && Palette.Layers[4] == nullptr);
		UTEST_TRUE(TEXT("Sorting keeps every blend"), Palette.Blends.Num() == 3);
		UTEST_TRUE(TEXT("Blends sort by path ignoring case, null last"), Palette.Blends[0] == FunctionA.Get() && Palette.Blends[1] == FunctionB.Get() && Palette.Blends[2] == nullptr);

		FMaterialLayerPalette OtherOrder;
		OtherOrder.Layers = { FunctionA.Get(), nullptr, nullptr, FunctionB.Get(), FunctionC.Get() };
		OtherOrder.Blends = { nullptr, FunctionA.Get(), FunctionB.Get() };
		UE::MaterialLayers::SortPaletteEntries(OtherOrder);
		UTEST_TRUE(TEXT("Sorted palettes with the same entries are equal"), OtherOrder == Palette);
	}

	// Static parameter set
	{
		FStaticParameterSet Set;
		UTEST_TRUE(TEXT("A default set is empty"), Set.IsEmpty());
		UTEST_TRUE(TEXT("A default set has no palette"), Set.MaterialLayerPalette.IsEmpty());

		Set.MaterialLayerPalette.Layers = { FunctionA.Get() };
		Set.MaterialLayerPalette.Blends = { FunctionB.Get() };
		UTEST_FALSE(TEXT("A set with only a palette is not empty"), Set.IsEmpty());
		UTEST_FALSE(TEXT("The runtime data of a set with only a palette is not empty"), Set.GetRuntime().IsEmpty());

		const FStaticParameterSet Constructed(Set);
		UTEST_TRUE(TEXT("Copy construction carries the palette"), Constructed.MaterialLayerPalette == Set.MaterialLayerPalette);
		UTEST_TRUE(TEXT("A copy constructed set is equivalent to its source"), Constructed.Equivalent(Set));

		FStaticParameterSet Assigned;
		Assigned = Set;
		UTEST_TRUE(TEXT("Assignment carries the palette"), Assigned.MaterialLayerPalette == Set.MaterialLayerPalette);

		FStaticParameterSetRuntimeData Runtime;
		Runtime = Set.GetRuntime();
		UTEST_TRUE(TEXT("The runtime data carries the palette"), Runtime.MaterialLayerPalette == Set.MaterialLayerPalette);

		FStaticParameterSet OtherPalette = Set;
		OtherPalette.MaterialLayerPalette.Layers = { FunctionC.Get() };
		UTEST_TRUE(TEXT("Sets with different palettes differ"), OtherPalette != Set);
		UTEST_FALSE(TEXT("Sets with different palettes are not equivalent"), OtherPalette.Equivalent(Set));

		FStaticParameterSet NoPalette = Set;
		NoPalette.MaterialLayerPalette = FMaterialLayerPalette();
		UTEST_TRUE(TEXT("A set without a palette differs from one with a palette"), NoPalette != Set);
		UTEST_FALSE(TEXT("A set without a palette is not equivalent to one with a palette"), NoPalette.Equivalent(Set));
		UTEST_TRUE(TEXT("Sets without a palette are equal"), NoPalette == FStaticParameterSet());

		Assigned.Empty();
		UTEST_TRUE(TEXT("Emptying a set removes the palette"), Assigned.MaterialLayerPalette.IsEmpty());
		UTEST_TRUE(TEXT("An emptied set is empty"), Assigned.IsEmpty());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerPaletteValidateTest,
	"System.Engine.Materials.MaterialLayers.Palette.Validate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerPaletteValidateTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerPaletteTests;

	const FPaletteAssets Assets;
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> NonFinalLayerInstance = CreateFunctionInstance<UMaterialFunctionMaterialLayerInstance>(Assets.LayerA.Get(), TEXT("MLI_PaletteTest_NonFinal"), false);

	// The instances are only validated, so they get their parent without the static permutation of SetParentEditorOnly.
	const TStrongObjectPtr<UMaterial> Material = CreatePaletteMaterial();
	const TStrongObjectPtr<UMaterialInstanceConstant> FinalInstance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	FinalInstance->Parent = Material.Get();
	FinalInstance->bFinal = true;
	const TStrongObjectPtr<UMaterialInstanceConstant> NonFinalInstance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	NonFinalInstance->Parent = Material.Get();
	const TStrongObjectPtr<UMaterialInstanceConstant> ChildOfFinalInstance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	ChildOfFinalInstance->Parent = FinalInstance.Get();
	ChildOfFinalInstance->bFinal = true;

	{
		TArray<FText> Errors;
		UTEST_TRUE(TEXT("A final instance with final entries of the right classes is valid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Assets.MakePalette(), Errors));
		UTEST_TRUE(TEXT("A valid palette reports no error"), Errors.IsEmpty());
	}
	{
		TArray<FText> Errors;
		UTEST_TRUE(TEXT("An empty palette is valid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, FMaterialLayerPalette(), Errors));
	}
	{
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A palette on an instance that is not final is invalid"), UE::MaterialLayers::ValidatePalette(*NonFinalInstance, Assets.MakePalette(), Errors));
		UTEST_TRUE(TEXT("An instance that is not final reports one error"), Errors.Num() == 1);
	}
	{
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A palette below a final instance is invalid"), UE::MaterialLayers::ValidatePalette(*ChildOfFinalInstance, Assets.MakePalette(), Errors));
		UTEST_TRUE(TEXT("A parent that forbids static permutations reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Layers.Add(nullptr);
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A null layer is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("A null layer reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Blends.Add(nullptr);
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A null blend is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("A null blend reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Layers.Add(NonFinalLayerInstance.Get());
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("An entry that is not final is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("An entry that is not final reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Layers.Add(Assets.BlendInstance.Get());
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A blend instance in the layers is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("A blend instance in the layers reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Blends.Add(Assets.LayerInstanceA.Get());
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A layer instance in the blends is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("A layer instance in the blends reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Layers.Add(Assets.LayerA.Get());
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("A layer function that is not an instance is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("A layer function that is not an instance reports one error"), Errors.Num() == 1);
	}
	{
		FMaterialLayerPalette Palette = Assets.MakePalette();
		Palette.Layers.Add(Assets.LayerInstanceA.Get());
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("An entry listed twice is invalid"), UE::MaterialLayers::ValidatePalette(*FinalInstance, Palette, Errors));
		UTEST_TRUE(TEXT("An entry listed twice reports one error"), Errors.Num() == 1);
	}
	{
		TArray<FText> Errors;
		UTEST_FALSE(TEXT("An invalid palette is not declared"), UE::MaterialLayers::SetMaterialLayerPalette(*NonFinalInstance, Assets.MakePalette(), Errors));
		UTEST_TRUE(TEXT("A palette that is not declared reports why"), Errors.Num() == 1);
		UTEST_TRUE(TEXT("A palette that is not declared leaves the instance without one"), NonFinalInstance->GetOwnMaterialLayerPalette() == nullptr);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerPaletteShaderMapIdTest,
	"System.Engine.Materials.MaterialLayers.Palette.ShaderMapId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerPaletteShaderMapIdTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerPaletteTests;

	// Only the shader map ids are compared. Setting the palette recaches the instance, whose empty base material has no
	// Dynamic Layers expression, so its translation fails and logs it. That failure is not what this test checks.
	AddExpectedMessagePlain(TEXT("it must have exactly one Dynamic Layers expression"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	const FPaletteAssets Assets;
	const TStrongObjectPtr<UMaterial> Material = CreatePaletteMaterial();
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreatePaletteInstance(*Material, true);

	// The base properties the instance inherits are refreshed whenever its static permutation is updated, so they are
	// refreshed here for the ids from before and after to compare.
	Instance->UpdateOverridableBaseProperties();
	const FMaterialShaderMapId IdWithoutPalette = BuildShaderMapId(*Material, *Instance);
	UTEST_TRUE(TEXT("An instance starts without a palette"), Instance->GetOwnMaterialLayerPalette() == nullptr);

	FMaterialLayerPalette SortedPalette = Assets.MakePalette();
	UE::MaterialLayers::SortPaletteEntries(SortedPalette);

	// The palette round trips through the static parameters of the instance
	TArray<FText> PaletteErrors;
	UTEST_TRUE(TEXT("A valid palette is declared"), UE::MaterialLayers::SetMaterialLayerPalette(*Instance, Assets.MakePalette(), PaletteErrors));
	{
		const FStaticParameterSet OwnParameters = Instance->GetStaticParameters();
		UTEST_TRUE(TEXT("The instance stores the palette"), !OwnParameters.MaterialLayerPalette.IsEmpty());
		UTEST_TRUE(TEXT("The instance stores the palette sorted"), OwnParameters.MaterialLayerPalette == SortedPalette);
		UTEST_TRUE(TEXT("The instance reports having static parameters"), Instance->HasStaticParameters());
		UTEST_TRUE(TEXT("A palette alone gives the instance a static permutation"), static_cast<bool>(Instance->bHasStaticPermutationResource));

		FMaterialLayerPalette const* OwnPalette = Instance->GetOwnMaterialLayerPalette();
		UTEST_TRUE(TEXT("The instance returns its own palette"), OwnPalette != nullptr && *OwnPalette == SortedPalette);

		FStaticParameterSet ParameterValues;
		Instance->GetStaticParameterValues(ParameterValues);
		UTEST_TRUE(TEXT("The static parameter values hold the palette"), ParameterValues.MaterialLayerPalette == SortedPalette);

		FStaticParameterSet MaterialParameterValues;
		MaterialParameterValues.MaterialLayerPalette = SortedPalette;
		Material->GetStaticParameterValues(MaterialParameterValues);
		UTEST_TRUE(TEXT("The static parameter values of a material hold no palette"), MaterialParameterValues.MaterialLayerPalette.IsEmpty());
	}

	// A child does not get the palette of its parent
	{
		const TStrongObjectPtr<UMaterialInstanceConstant> Child(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
		Child->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Instance.Get(), false);
		FStaticParameterSet ChildParameterValues;
		Child->GetStaticParameterValues(ChildParameterValues);
		UTEST_TRUE(TEXT("The static parameter values of a child hold no palette"), ChildParameterValues.MaterialLayerPalette.IsEmpty());
	}

	// (a) The palette is part of the id
	const FMaterialShaderMapId IdWithPalette = BuildShaderMapId(*Material, *Instance);
	UTEST_FALSE(TEXT("A palette changes the shader map id"), AreIdsEqual(IdWithPalette, IdWithoutPalette));
	UTEST_TRUE(TEXT("The id is the same when built again"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithPalette));
	UTEST_TRUE(TEXT("The id holds the state id of the base function of a layer"), IdWithPalette.ReferencedFunctions.Contains(Assets.LayerA->StateId) && IdWithPalette.ReferencedFunctions.Contains(Assets.LayerB->StateId));
	UTEST_TRUE(TEXT("The id holds the state id of the base function of a blend"), IdWithPalette.ReferencedFunctions.Contains(Assets.Blend->StateId));
	UTEST_FALSE(TEXT("The id does not hold the state id of an entry"), IdWithPalette.ReferencedFunctions.Contains(Assets.LayerInstanceA->StateId));

	// (b) The order entries are given in does not matter
	{
		FMaterialLayerPalette Reordered;
		Reordered.Layers.Add(Assets.LayerInstanceB.Get());
		Reordered.Layers.Add(Assets.LayerInstanceA.Get());
		Reordered.Blends.Add(Assets.BlendInstance.Get());
		UTEST_TRUE(TEXT("A reordered palette is declared"), UE::MaterialLayers::SetMaterialLayerPalette(*Instance, Reordered, PaletteErrors));
		UTEST_TRUE(TEXT("The order entries are given in does not change the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithPalette));
	}

	// (d) A value edit of an entry, with the new state id the instance editor gives it
	{
		Assets.LayerInstanceA->ScalarParameterValues.Add(FScalarParameterValue(FMaterialParameterInfo(TEXT("Roughness")), 0.5f));
		Assets.LayerInstanceA->StateId = FGuid::NewGuid();
		UTEST_TRUE(TEXT("A scalar override on an entry does not change the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithPalette));
	}

	// (c) A static switch override on an entry
	{
		Assets.LayerInstanceA->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(SwitchName), true, true, Assets.LayerSwitchGuidA);
		const FMaterialShaderMapId IdWithSwitch = BuildShaderMapId(*Material, *Instance);
		UTEST_FALSE(TEXT("A static switch override on an entry changes the id"), AreIdsEqual(IdWithSwitch, IdWithPalette));

		Assets.LayerInstanceA->StaticSwitchParameterValues[0].Value = false;
		const FMaterialShaderMapId IdWithOtherValue = BuildShaderMapId(*Material, *Instance);
		UTEST_FALSE(TEXT("The value of a static switch override on an entry changes the id"), AreIdsEqual(IdWithOtherValue, IdWithSwitch));

		Assets.LayerInstanceA->StaticSwitchParameterValues.Reset();
		UTEST_TRUE(TEXT("Removing the static switch override restores the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithPalette));
	}

	// An edit of the base function of an entry
	{
		Assets.LayerB->StateId = FGuid::NewGuid();
		UTEST_FALSE(TEXT("A new state id of the base function of an entry changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithPalette));
	}

	// (f) A parameter collection only an entry reads, the base material does not
	{
		const TStrongObjectPtr<UMaterialParameterCollection> Collection(NewObject<UMaterialParameterCollection>(GetTransientPackage(), NAME_None, RF_Transient));
		Collection->StateId = FGuid::NewGuid();
		UMaterialExpressionCollectionParameter* CollectionRead = AddPaletteFunctionExpression<UMaterialExpressionCollectionParameter>(*Assets.LayerA);
		CollectionRead->Collection = Collection.Get();

		const FMaterialShaderMapId IdWithCollection = BuildShaderMapId(*Material, *Instance);
		UTEST_TRUE(TEXT("The id holds the state id of a collection an entry reads"), IdWithCollection.ReferencedParameterCollections.Contains(Collection->StateId));

		Collection->StateId = FGuid::NewGuid();
		UTEST_FALSE(TEXT("A new state id of a collection an entry reads changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithCollection));
	}

	// (g) A parameter collection a nested function instance overrides to, the entry has no override for it
	{
		const TStrongObjectPtr<UMaterialParameterCollection> Collection(NewObject<UMaterialParameterCollection>(GetTransientPackage(), NAME_None, RF_Transient));
		Collection->StateId = FGuid::NewGuid();

		const TStrongObjectPtr<UMaterialFunction> Nested(NewObject<UMaterialFunction>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterialFunction::StaticClass(), TEXT("MF_PaletteTest_Nested")), RF_Transient));
		Nested->StateId = FGuid::NewGuid();
		const TStrongObjectPtr<UMaterialFunctionInstance> NestedInstance = CreateFunctionInstance<UMaterialFunctionInstance>(Nested.Get(), TEXT("MFI_PaletteTest_Nested"), false);
		NestedInstance->ParameterCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("Collection")), Collection.Get());

		UMaterialExpressionMaterialFunctionCall* Call = AddPaletteFunctionExpression<UMaterialExpressionMaterialFunctionCall>(*Assets.LayerA);
		Call->MaterialFunction = NestedInstance.Get();
		Assets.LayerA->GetPartial<FMaterialFunctionBuildData>().UpdateDependentFunctionCandidates();

		const FMaterialShaderMapId IdWithOverride = BuildShaderMapId(*Material, *Instance);
		UTEST_TRUE(TEXT("The id holds the state id of a collection a nested function instance overrides to"), IdWithOverride.ReferencedParameterCollections.Contains(Collection->StateId));

		Collection->StateId = FGuid::NewGuid();
		UTEST_FALSE(TEXT("A new state id of a collection a nested function instance overrides to changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithOverride));
	}

	// (h) The collections an override of an entry binds, which change the code without changing a state id
	{
		const TStrongObjectPtr<UMaterialParameterCollection> CollectionA(NewObject<UMaterialParameterCollection>(GetTransientPackage(), NAME_None, RF_Transient));
		const TStrongObjectPtr<UMaterialParameterCollection> CollectionB(NewObject<UMaterialParameterCollection>(GetTransientPackage(), NAME_None, RF_Transient));
		const FMaterialShaderMapId IdBefore = BuildShaderMapId(*Material, *Instance);

		Assets.LayerInstanceA->ParameterCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("Collection")), CollectionA.Get());
		const FMaterialShaderMapId IdWithCollectionA = BuildShaderMapId(*Material, *Instance);
		UTEST_FALSE(TEXT("A parameter collection override on an entry changes the id"), AreIdsEqual(IdWithCollectionA, IdBefore));

		Assets.LayerInstanceA->ParameterCollectionParameterValues[0].ParameterValue = CollectionB.Get();
		UTEST_FALSE(TEXT("The collection a parameter collection override binds changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithCollectionA));
		Assets.LayerInstanceA->ParameterCollectionParameterValues.Reset();

		const TStrongObjectPtr<UTextureCollection> TextureCollectionA(NewObject<UTextureCollection>(GetTransientPackage(), NAME_None, RF_Transient));
		const TStrongObjectPtr<UTextureCollection> TextureCollectionB(NewObject<UTextureCollection>(GetTransientPackage(), NAME_None, RF_Transient));
		FTextureCollectionParameterValue TextureCollectionOverride;
		TextureCollectionOverride.ParameterInfo = FMaterialParameterInfo(TEXT("TextureCollection"));
		TextureCollectionOverride.ParameterValue = TextureCollectionA.Get();
		Assets.LayerInstanceA->TextureCollectionParameterValues.Add(TextureCollectionOverride);
		const FMaterialShaderMapId IdWithTextureCollectionA = BuildShaderMapId(*Material, *Instance);
		UTEST_FALSE(TEXT("A texture collection override on an entry changes the id"), AreIdsEqual(IdWithTextureCollectionA, IdBefore));

		Assets.LayerInstanceA->TextureCollectionParameterValues[0].ParameterValue = TextureCollectionB.Get();
		UTEST_FALSE(TEXT("The collection a texture collection override binds changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithTextureCollectionA));
		Assets.LayerInstanceA->TextureCollectionParameterValues.Reset();

		UTEST_TRUE(TEXT("Removing the collection overrides restores the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdBefore));
	}

	// (i) The properties of the texture an override of an entry binds that translation reads, not the texture itself
	{
		const TStrongObjectPtr<UTexture2D> TextureA(NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient));
		const TStrongObjectPtr<UTexture2D> TextureB(NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient));
		const FMaterialShaderMapId IdBefore = BuildShaderMapId(*Material, *Instance);

		FTextureParameterValue TextureOverride;
		TextureOverride.ParameterInfo = FMaterialParameterInfo(TEXT("Texture"));
		TextureOverride.ParameterValue = TextureA.Get();
		Assets.LayerInstanceA->TextureParameterValues.Add(TextureOverride);
		const FMaterialShaderMapId IdWithTextureA = BuildShaderMapId(*Material, *Instance);
		UTEST_FALSE(TEXT("A texture override on an entry changes the id"), AreIdsEqual(IdWithTextureA, IdBefore));

		Assets.LayerInstanceA->TextureParameterValues[0].ParameterValue = TextureB.Get();
		UTEST_TRUE(TEXT("Binding a texture with the same properties keeps the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithTextureA));

		TextureB->AddressX = TA_Clamp;
		UTEST_FALSE(TEXT("The address mode of the texture an override binds changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithTextureA));
		TextureB->AddressX = TextureA->AddressX;

		TextureB->VirtualTextureStreaming = !TextureA->VirtualTextureStreaming;
		UTEST_FALSE(TEXT("Whether the texture an override binds is virtual textured changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithTextureA));
		TextureB->VirtualTextureStreaming = TextureA->VirtualTextureStreaming;

		TextureB->CompressionSettings = TC_HDR;
		UTEST_FALSE(TEXT("Whether the texture an override binds is HDR changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithTextureA));
		TextureB->CompressionSettings = TextureA->CompressionSettings;

		const TStrongObjectPtr<UTextureCube> CubeTexture(NewObject<UTextureCube>(GetTransientPackage(), NAME_None, RF_Transient));
		Assets.LayerInstanceA->TextureParameterValues[0].ParameterValue = CubeTexture.Get();
		UTEST_FALSE(TEXT("The material type of the texture an override binds changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithTextureA));

		Assets.LayerInstanceA->TextureParameterValues.Reset();
		UTEST_TRUE(TEXT("Removing the texture override restores the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdBefore));

		const TStrongObjectPtr<UStaticSparseVolumeTexture> SparseVolumeTexture(NewObject<UStaticSparseVolumeTexture>(GetTransientPackage(), NAME_None, RF_Transient));
		FSparseVolumeTextureParameterValue SparseVolumeTextureOverride;
		SparseVolumeTextureOverride.ParameterInfo = FMaterialParameterInfo(TEXT("SparseVolumeTexture"));
		SparseVolumeTextureOverride.ParameterValue = SparseVolumeTexture.Get();
		Assets.LayerInstanceA->SparseVolumeTextureParameterValues.Add(SparseVolumeTextureOverride);
		const FMaterialShaderMapId IdWithSparseVolumeTexture = BuildShaderMapId(*Material, *Instance);
		UTEST_FALSE(TEXT("A sparse volume texture override on an entry changes the id"), AreIdsEqual(IdWithSparseVolumeTexture, IdBefore));
		SparseVolumeTexture->AddressX = SparseVolumeTexture->AddressX == TA_Clamp ? TA_Wrap : TA_Clamp;
		UTEST_FALSE(TEXT("The address mode of the sparse volume texture an override binds changes the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithSparseVolumeTexture));
		Assets.LayerInstanceA->SparseVolumeTextureParameterValues.Reset();
		UTEST_TRUE(TEXT("Removing the sparse volume texture override restores the id"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdBefore));
	}

	// (e) An empty palette removes it
	UTEST_TRUE(TEXT("An empty palette is declared"), UE::MaterialLayers::SetMaterialLayerPalette(*Instance, FMaterialLayerPalette(), PaletteErrors));
	{
		const FStaticParameterSet OwnParameters = Instance->GetStaticParameters();
		UTEST_TRUE(TEXT("An empty palette removes the palette"), OwnParameters.MaterialLayerPalette.IsEmpty());
		UTEST_TRUE(TEXT("The instance returns no palette"), Instance->GetOwnMaterialLayerPalette() == nullptr);
		UTEST_FALSE(TEXT("Without a palette the instance has no static parameters"), Instance->HasStaticParameters());

		FStaticParameterSet ParameterValues;
		Instance->GetStaticParameterValues(ParameterValues);
		UTEST_TRUE(TEXT("The static parameter values hold no palette"), ParameterValues.MaterialLayerPalette.IsEmpty());
		UTEST_TRUE(TEXT("Without a palette the id is the one of the instance before it had one"), AreIdsEqual(BuildShaderMapId(*Material, *Instance), IdWithoutPalette));
	}

	return true;
}

// The ids a palette adds to a shader map id, compared to fixed values. A change of these values gives every instance with a palette a
// new shader map key, so all of their shaders compile again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerPaletteKeyPinnedTest,
	"System.Engine.Materials.MaterialLayers.Palette.PinnedShaderMapId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialLayerPaletteKeyPinnedTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerPaletteTests;

	// Setting the palette recaches the instance, whose empty base material has no Dynamic Layers expression, so its translation
	// fails and logs it. Only the ids are checked here.
	AddExpectedMessagePlain(TEXT("it must have exactly one Dynamic Layers expression"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	// A layer that calls a function, a layer without one and a blend. The second layer instance has a parent instance.
	const TStrongObjectPtr<UMaterialFunction> Called = CreateNamedFunction<UMaterialFunction>(TEXT("MF_PaletteKeyTest"), EMaterialFunctionUsage::Default, 1);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> LayerA = CreateNamedFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteKeyTest_A"), EMaterialFunctionUsage::MaterialLayer, 2);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> LayerB = CreateNamedFunction<UMaterialFunctionMaterialLayer>(TEXT("ML_PaletteKeyTest_B"), EMaterialFunctionUsage::MaterialLayer, 3);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerBlend> Blend = CreateNamedFunction<UMaterialFunctionMaterialLayerBlend>(TEXT("MLB_PaletteKeyTest"), EMaterialFunctionUsage::MaterialLayerBlend, 4);
	UMaterialExpressionMaterialFunctionCall* Call = NewObject<UMaterialExpressionMaterialFunctionCall>(LayerA.Get());
	LayerA->GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection().AddExpression(Call);
	Call->Function = LayerA.Get();
	Call->MaterialFunction = Called.Get();
	LayerA->GetPartial<FMaterialFunctionBuildData>().UpdateDependentFunctionCandidates();

	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstanceA = CreateNamedFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyTest_A"), *LayerA);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> ParentInstanceB = CreateNamedFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyTest_ParentB"), *LayerB);
	// A final parent does not allow the static overrides of its child.
	ParentInstanceB->bFinal = false;
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> LayerInstanceB = CreateNamedFunctionInstance<UMaterialFunctionMaterialLayerInstance>(TEXT("MLI_PaletteKeyTest_B"), *ParentInstanceB);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayerBlendInstance> BlendInstance = CreateNamedFunctionInstance<UMaterialFunctionMaterialLayerBlendInstance>(TEXT("MLBI_PaletteKeyTest"), *Blend);

	// One override of each kind the ids hash.
	const TStrongObjectPtr<UMaterialParameterCollection> Collection = CreateNamed<UMaterialParameterCollection>(TEXT("MPC_PaletteKeyTest"));
	Collection->StateId = FGuid(5, 0, 0, 0);
	const TStrongObjectPtr<UTextureCollection> TextureCollection = CreateNamed<UTextureCollection>(TEXT("TC_PaletteKeyTest"));
	const TStrongObjectPtr<UTexture2D> Texture = CreateNamed<UTexture2D>(TEXT("T_PaletteKeyTest"));
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Mirror;
	FTextureSource& TextureSource = Texture->GetPartial<FTextureBuildData>().Source;
	TextureSource.Init(8, 2, 1, 1, TSF_BGRA8);
	const TStrongObjectPtr<UStaticSparseVolumeTexture> SparseVolumeTexture = CreateNamed<UStaticSparseVolumeTexture>(TEXT("SVT_PaletteKeyTest"));
	SparseVolumeTexture->AddressX = TA_Clamp;
	const TStrongObjectPtr<URuntimeVirtualTexture> RuntimeVirtualTexture = CreateNamed<URuntimeVirtualTexture>(TEXT("RVT_PaletteKeyTest"));
	const FBoolProperty* AdaptiveProperty = FindFProperty<FBoolProperty>(URuntimeVirtualTexture::StaticClass(), TEXT("bAdaptive"));
	if (!TestNotNull(TEXT("The adaptive property of a runtime virtual texture"), AdaptiveProperty))
	{
		return false;
	}
	AdaptiveProperty->SetPropertyValue_InContainer(RuntimeVirtualTexture.Get(), true);

	LayerInstanceB->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("Switch")), true, true, FGuid());
	ParentInstanceB->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("NotOverridden")), true, false, FGuid());
	ParentInstanceB->StaticComponentMaskParameterValues.Emplace(FMaterialParameterInfo(TEXT("Mask")), true, false, true, false, true, FGuid());
	LayerInstanceB->ParameterCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("Collection")), Collection.Get());
	LayerInstanceB->TextureCollectionParameterValues.Emplace(FMaterialParameterInfo(TEXT("TextureCollection")), TextureCollection.Get());
	LayerInstanceB->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("Texture")), Texture.Get());
	LayerInstanceB->SparseVolumeTextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("SparseVolumeTexture")), SparseVolumeTexture.Get());
	LayerInstanceB->RuntimeVirtualTextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("RuntimeVirtualTexture")), RuntimeVirtualTexture.Get());

	const TStrongObjectPtr<UMaterial> Material = CreatePaletteMaterial();
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreatePaletteInstance(*Material, true);
	FMaterialLayerPalette Palette;
	Palette.Layers.Add(LayerInstanceA.Get());
	Palette.Layers.Add(LayerInstanceB.Get());
	Palette.Blends.Add(BlendInstance.Get());
	TArray<FText> Errors;
	if (!UE::MaterialLayers::SetMaterialLayerPalette(*Instance, Palette, Errors))
	{
		AddError(FString::Printf(TEXT("The palette is not valid: %s"), Errors.IsEmpty() ? TEXT("no error given") : *Errors[0].ToString()));
		return false;
	}

	const FMaterialShaderMapId Id = BuildShaderMapId(*Material, *Instance);
	const FGuid ExpectedIds[] =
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
	TestEqual(TEXT("Number of ids of the palette"), Id.ReferencedFunctions.Num(), static_cast<int32>(UE_ARRAY_COUNT(ExpectedIds)));
	for (int32 Index = 0; Index < Id.ReferencedFunctions.Num(); ++Index)
	{
		TestEqual(FString::Printf(TEXT("Id %d of the palette, %s"), Index, *Id.ReferencedFunctions[Index].ToString()), Id.ReferencedFunctions[Index], Index < UE_ARRAY_COUNT(ExpectedIds) ? ExpectedIds[Index] : FGuid());
	}
	TestTrue(TEXT("The id holds only the collection an override binds"), Id.ReferencedParameterCollections == TArray<FGuid>({ Collection->StateId }));

	// A virtual texture sample reads the aspect ratio of its texture's source, not its size.
	TextureSource.Init(16, 4, 1, 1, TSF_BGRA8);
	TestTrue(TEXT("A source of another size with the same aspect ratio keeps the ids"), BuildShaderMapId(*Material, *Instance).ReferencedFunctions == Id.ReferencedFunctions);
	TextureSource.Init(8, 4, 1, 1, TSF_BGRA8);
	TestFalse(TEXT("A source of another aspect ratio changes the ids"), BuildShaderMapId(*Material, *Instance).ReferencedFunctions == Id.ReferencedFunctions);

	// The base material does not list what the expressions of an entry reference, so the palette adds it.
	AddPaletteFunctionExpression<UMaterialExpressionDeltaTime>(*LayerB);
	const FMaterialShaderMapId IdWithExternalCode = BuildShaderMapId(*Material, *Instance);
	TestNotEqual(TEXT("The external code an expression of a layer uses changes the id"), IdWithExternalCode.ExternalCodeReferencesHash, Id.ExternalCodeReferencesHash);
	UMaterialExpressionTextureSample* TextureSample = AddPaletteFunctionExpression<UMaterialExpressionTextureSample>(*LayerB);
	TextureSample->Texture = Texture.Get();
	const uint64 TextureStateHash = TextureSample->GetTexturesForceMaterialRecompileHash();
	TestNotEqual(TEXT("The texture has state that a shader depends on"), TextureStateHash, uint64(0));
	// The layer and both of its instances add it, unless the project turns the texture state off.
	const IConsoleVariable* TextureStateInId = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Material.TextureStateInShaderMapHash"));
	const uint64 ExpectedTextureStateHash = !TextureStateInId || TextureStateInId->GetBool() ? 3 * TextureStateHash : 0;
	TestEqual(TEXT("The id holds the state of the texture an expression of a layer samples"), BuildShaderMapId(*Material, *Instance).TextureReferencesHash, IdWithExternalCode.TextureReferencesHash + ExpectedTextureStateHash);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
