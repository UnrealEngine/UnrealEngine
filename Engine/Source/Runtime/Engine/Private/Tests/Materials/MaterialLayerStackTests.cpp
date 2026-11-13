// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/ArrayView.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "MaterialShared.h"
#include "MaterialTranslator.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialLayersFunctions.h"
#include "Misc/CString.h"
#include "RHIShaderPlatform.h"
#include "StaticParameterSet.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace MaterialLayerStackTests
{
	/** Output pins of a Break Material Attributes node. */
	constexpr int32 BreakOutputMetallic = 1;
	constexpr int32 BreakOutputRoughness = 3;

	/** Attribute defaults, read back when nothing in the stack writes the attribute. */
	constexpr float DefaultMetallic = 0.0f;
	constexpr float DefaultSpecular = 0.5f;
	constexpr float DefaultAnisotropy = 0.0f;

	/**
	 * Returns true when a transient material translates with the new translator alone. From mode 2 up,
	 * r.Material.Translator.EnforceLegacySupport translates every material with the legacy translator first.
	 */
	static bool IsNewTranslatorAvailable()
	{
		const IConsoleVariable* EnforceLegacySupport = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Material.Translator.EnforceLegacySupport"));
		return !EnforceLegacySupport || EnforceLegacySupport->GetInt() < 2;
	}

	template <typename ExpressionType>
	static ExpressionType* AddFunctionExpression(UMaterialFunction& InOutFunction)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&InOutFunction);
		InOutFunction.GetExpressionCollection().AddExpression(Expression);
		Expression->Function = &InOutFunction;
		return Expression;
	}

	/** A material layer whose only written attribute is Roughness, the value that identifies the layer in the translated source. */
	static TStrongObjectPtr<UMaterialFunction> CreateLayer(float InRoughness)
	{
		TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
		Function->SetMaterialFunctionUsage(EMaterialFunctionUsage::MaterialLayer);

		UMaterialExpressionConstant* Roughness = AddFunctionExpression<UMaterialExpressionConstant>(*Function);
		Roughness->R = InRoughness;

		UMaterialExpressionMakeMaterialAttributes* Make = AddFunctionExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
		Make->Roughness.Connect(0, Roughness);

		UMaterialExpressionFunctionOutput* Output = AddFunctionExpression<UMaterialExpressionFunctionOutput>(*Function);
		Output->OutputName = TEXT("Result");
		Output->A.Connect(0, Make);
		Output->ConditionallyGenerateId(true);

		return Function;
	}

	static UMaterialExpressionBreakMaterialAttributes* AddBlendInput(UMaterialFunction& InOutFunction, FName InName, EBlendInputRelevance InRelevance, int32 InSortPriority)
	{
		UMaterialExpressionFunctionInput* Input = AddFunctionExpression<UMaterialExpressionFunctionInput>(InOutFunction);
		Input->InputName = InName;
		Input->InputType = FunctionInput_MaterialAttributes;
		Input->BlendInputRelevance = InRelevance;
		Input->SortPriority = InSortPriority;
		Input->ConditionallyGenerateId(true);

		UMaterialExpressionBreakMaterialAttributes* Break = AddFunctionExpression<UMaterialExpressionBreakMaterialAttributes>(InOutFunction);
		Break->MaterialAttributes.Connect(0, Input);
		return Break;
	}

	/**
	 * A layer blend that records what it was given, so the translated source tells how the stack was wired:
	 *   Roughness  = Top.Roughness, the layer blended on top.
	 *   Metallic   = Bottom.Roughness, the layer or blend directly below.
	 *   Anisotropy = Bottom.Metallic, what the blend below had below it.
	 *   Specular   = InBlendId, the blend itself.
	 */
	static TStrongObjectPtr<UMaterialFunction> CreateBlend(float InBlendId)
	{
		TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
		Function->SetMaterialFunctionUsage(EMaterialFunctionUsage::MaterialLayerBlend);

		UMaterialExpressionBreakMaterialAttributes* Bottom = AddBlendInput(*Function, TEXT("Bottom"), EBlendInputRelevance::Bottom, 0);
		UMaterialExpressionBreakMaterialAttributes* Top = AddBlendInput(*Function, TEXT("Top"), EBlendInputRelevance::Top, 1);

		UMaterialExpressionConstant* BlendId = AddFunctionExpression<UMaterialExpressionConstant>(*Function);
		BlendId->R = InBlendId;

		UMaterialExpressionMakeMaterialAttributes* Make = AddFunctionExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
		Make->Roughness.Connect(BreakOutputRoughness, Top);
		Make->Metallic.Connect(BreakOutputRoughness, Bottom);
		Make->Anisotropy.Connect(BreakOutputMetallic, Bottom);
		Make->Specular.Connect(0, BlendId);

		UMaterialExpressionFunctionOutput* Output = AddFunctionExpression<UMaterialExpressionFunctionOutput>(*Function);
		Output->OutputName = TEXT("Result");
		Output->A.Connect(0, Make);
		Output->ConditionallyGenerateId(true);

		return Function;
	}

	/** Builds a stack of InLayers, where InBlends[N] blends InLayers[N + 1] over what is below it. Null entries are kept. */
	static FMaterialLayersFunctions MakeStack(TConstArrayView<UMaterialFunctionInterface*> InLayers, TConstArrayView<UMaterialFunctionInterface*> InBlends)
	{
		check(InLayers.Num() > 0 && InBlends.Num() == InLayers.Num() - 1);

		FMaterialLayersFunctions Stack;
		Stack.AddDefaultBackgroundLayer();
		for (int32 LayerIndex = 1; LayerIndex < InLayers.Num(); ++LayerIndex)
		{
			Stack.AppendBlendedLayer();
		}

		for (int32 LayerIndex = 0; LayerIndex < InLayers.Num(); ++LayerIndex)
		{
			Stack.Layers[LayerIndex] = InLayers[LayerIndex];
		}
		for (int32 BlendIndex = 0; BlendIndex < InBlends.Num(); ++BlendIndex)
		{
			Stack.Blends[BlendIndex] = InBlends[BlendIndex];
		}
		return Stack;
	}

	/** Creates a transient material, forced onto the new or the legacy translator, whose attributes come from InStack. */
	static TStrongObjectPtr<UMaterial> CreateLayeredMaterial(FMaterialLayersFunctions const& InStack, bool bInUseNewTranslator)
	{
		TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		Material->bMaterialTranslatorProfileOverridden = true;
		Material->MaterialTranslatorProfile = bInUseNewTranslator ? EMaterialTranslatorProfile::Compatibility : EMaterialTranslatorProfile::Legacy;
		Material->bUseMaterialAttributes = true;

		UMaterialExpressionMaterialAttributeLayers* Layers = NewObject<UMaterialExpressionMaterialAttributeLayers>(Material.Get());
		Material->GetExpressionCollection().AddExpression(Layers);
		Layers->Material = Material.Get();
		Layers->DefaultLayers = InStack;
		Layers->RebuildLayerGraph(false);

		Material->GetEditorOnlyData()->MaterialAttributes.Connect(0, Layers);
		return Material;
	}

	/** Translates InMaterial and returns the generated Material.ush. Empty on failure, with the errors in OutErrors. */
	static FString TranslateMaterialSource(UMaterial& InMaterial, TArray<FString>& OutErrors)
	{
		InMaterial.UpdateCachedExpressionData();

		FMaterialResource Resource;
		Resource.SetMaterial(&InMaterial, nullptr, GMaxRHIShaderPlatform, EMaterialQualityLevel::High);

		FStaticParameterSet StaticParameters;
		Resource.GetStaticParameterSet(StaticParameters);

		FMaterialShaderMapId ShaderMapId;
		Resource.BuildShaderMapId(ShaderMapId, nullptr);

		FTranslateMaterialParams Params;
		Params.Material = &Resource;
		Params.FeatureLevel = GetMaxSupportedFeatureLevel(Resource.GetShaderPlatform());
		Params.QualityLevel = Resource.GetQualityLevel();
		Params.StaticParameters = &StaticParameters;
		Params.ShaderMapId = &ShaderMapId;
		Params.OutCompileErrors = &OutErrors;
		Params.bForceDisableTranslationDDC = true;

		FMaterialCompilationOutput CompilationOutput;
		TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;
		if (!TranslateMaterialToHLSL(Params, CompilationOutput, MaterialEnvironment) || !MaterialEnvironment.IsValid())
		{
			// The legacy translator reports its errors on the material resource.
			for (FString const& Error : Resource.GetCompileErrors())
			{
				OutErrors.AddUnique(Error);
			}
			return FString();
		}

		const FString* Source = MaterialEnvironment->IncludeVirtualPathToContentsMap.Find(TEXT("/Engine/Generated/Material.ush"));
		return Source ? *Source : FString();
	}

	/** Returns the first line of InSource containing InFragment, without its line terminator, or empty when there is none. */
	static FString FindLineContaining(FString const& InSource, TCHAR const* InFragment)
	{
		const int32 Position = InSource.Find(InFragment, ESearchCase::CaseSensitive);
		if (Position == INDEX_NONE)
		{
			return FString();
		}
		const int32 LineStart = InSource.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, Position) + 1;
		int32 LineEnd = InSource.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Position);
		if (LineEnd == INDEX_NONE)
		{
			LineEnd = InSource.Len();
		}
		return InSource.Mid(LineStart, LineEnd - LineStart).TrimStartAndEnd();
	}

	/** The constants a stack is expected to assign to the pixel attributes, see CreateBlend for what each one tells. */
	struct FExpectedAttributes
	{
		float Roughness = 0.0f;
		float Metallic = DefaultMetallic;
		float Specular = DefaultSpecular;
		float Anisotropy = DefaultAnisotropy;
	};

	static void TestAttribute(FAutomationTestBase& InOutTest, FString const& InSource, TCHAR const* InTranslator, TCHAR const* InAttribute, float InExpected)
	{
		const FString Line = FindLineContaining(InSource, *FString::Printf(TEXT("PixelMaterialInputs.%s ="), InAttribute));


		// The translators print constants with different digit counts and suffixes ("0.0000000f", "0.12500000f.r.r"),
		// so compare the leading number, not the text.
		FString Assigned;
		Line.Split(TEXT("="), nullptr, &Assigned);
		Assigned.TrimStartAndEndInline();
		const bool bIsConstant = !Assigned.IsEmpty() && FChar::IsDigit(Assigned[0]);

		InOutTest.TestTrue(
			FString::Printf(TEXT("%s translator: %s is %f (generated: %s)"), InTranslator, InAttribute, InExpected, *Line),
			bIsConstant && FMath::IsNearlyEqual(FCString::Atof(*Assigned), InExpected));
	}

	/** Translates InStack with both translators and checks each assigns InExpected. */
	static void TestStack(FAutomationTestBase& InOutTest, FMaterialLayersFunctions const& InStack, FExpectedAttributes const& InExpected)
	{
		for (const bool bUseNewTranslator : { false, true })
		{
			TCHAR const* Translator = bUseNewTranslator ? TEXT("New") : TEXT("Legacy");
			if (bUseNewTranslator && !IsNewTranslatorAvailable())
			{
				InOutTest.AddInfo(TEXT("New translator skipped: legacy support is enforced for every translation (r.Material.Translator.EnforceLegacySupport)."));
				continue;
			}

			TStrongObjectPtr<UMaterial> Material = CreateLayeredMaterial(InStack, bUseNewTranslator);

			TArray<FString> Errors;
			const FString Source = TranslateMaterialSource(*Material, Errors);
			for (FString const& Error : Errors)
			{
				InOutTest.AddError(FString::Printf(TEXT("%s translator: %s"), Translator, *Error));
			}
			if (Source.IsEmpty())
			{
				InOutTest.AddError(FString::Printf(TEXT("%s translator: translation failed."), Translator));
				continue;
			}

			TestAttribute(InOutTest, Source, Translator, TEXT("Roughness"), InExpected.Roughness);
			TestAttribute(InOutTest, Source, Translator, TEXT("Metallic"), InExpected.Metallic);
			TestAttribute(InOutTest, Source, Translator, TEXT("Specular"), InExpected.Specular);
			TestAttribute(InOutTest, Source, Translator, TEXT("Anisotropy"), InExpected.Anisotropy);
		}
	}

	/** The layers and blends the tests stack, each with its own id. */
	struct FStackFunctions
	{
		static constexpr float LayerIds[] = { 0.125f, 0.25f, 0.375f, 0.625f };
		static constexpr float BlendIds[] = { 0.75f, 0.875f, 0.9375f };

		FStackFunctions()
		{
			for (const float LayerId : LayerIds)
			{
				Layers.Add(CreateLayer(LayerId));
			}
			for (const float BlendId : BlendIds)
			{
				Blends.Add(CreateBlend(BlendId));
			}
		}

		UMaterialFunctionInterface* Layer(int32 InIndex) const
		{
			return Layers[InIndex].Get();
		}

		UMaterialFunctionInterface* Blend(int32 InIndex) const
		{
			return Blends[InIndex].Get();
		}

		TArray<TStrongObjectPtr<UMaterialFunction>> Layers;
		TArray<TStrongObjectPtr<UMaterialFunction>> Blends;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerStackNullMiddleLayerTest,
	"Engine.Materials.LayerStack.NullMiddleLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerStackNullMiddleLayerTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLayerStackTests;

	// A layer slot with no function is dropped together with its blend: Blend1(Layer0, Layer2).
	const FStackFunctions Functions;
	const FMaterialLayersFunctions Stack = MakeStack(
		{ Functions.Layer(0), nullptr, Functions.Layer(2) },
		{ Functions.Blend(0), Functions.Blend(1) });

	FExpectedAttributes Expected;
	Expected.Roughness = FStackFunctions::LayerIds[2];
	Expected.Metallic = FStackFunctions::LayerIds[0];
	Expected.Specular = FStackFunctions::BlendIds[1];
	TestStack(*this, Stack, Expected);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerStackDisabledMiddleLayerTest,
	"Engine.Materials.LayerStack.DisabledMiddleLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerStackDisabledMiddleLayerTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLayerStackTests;

	// A hidden layer is dropped together with its blend, and the blends above it keep their own layers:
	// Blend2(Blend1(Layer0, Layer2), Layer3).
	const FStackFunctions Functions;
	FMaterialLayersFunctions Stack = MakeStack(
		{ Functions.Layer(0), Functions.Layer(1), Functions.Layer(2), Functions.Layer(3) },
		{ Functions.Blend(0), Functions.Blend(1), Functions.Blend(2) });
	Stack.SetBlendedLayerVisibility(1, false);

	FExpectedAttributes Expected;
	Expected.Roughness = FStackFunctions::LayerIds[3];
	Expected.Metallic = FStackFunctions::LayerIds[2];
	Expected.Specular = FStackFunctions::BlendIds[2];
	Expected.Anisotropy = FStackFunctions::LayerIds[0];
	TestStack(*this, Stack, Expected);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerStackOpaqueMiddleLayerTest,
	"Engine.Materials.LayerStack.OpaqueMiddleLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerStackOpaqueMiddleLayerTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLayerStackTests;

	// A layer with no blend is opaque, the blend above it takes the layer itself as its bottom: Blend1(Layer1, Layer2).
	const FStackFunctions Functions;
	const FMaterialLayersFunctions Stack = MakeStack(
		{ Functions.Layer(0), Functions.Layer(1), Functions.Layer(2) },
		{ nullptr, Functions.Blend(1) });

	FExpectedAttributes Expected;
	Expected.Roughness = FStackFunctions::LayerIds[2];
	Expected.Metallic = FStackFunctions::LayerIds[1];
	Expected.Specular = FStackFunctions::BlendIds[1];
	TestStack(*this, Stack, Expected);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerStackOpaqueTopLayerTest,
	"Engine.Materials.LayerStack.OpaqueTopLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerStackOpaqueTopLayerTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLayerStackTests;

	// An opaque top layer hides the blended layers below it: the result is Layer2 alone, not Blend0(Layer0, Layer1).
	const FStackFunctions Functions;
	const FMaterialLayersFunctions Stack = MakeStack(
		{ Functions.Layer(0), Functions.Layer(1), Functions.Layer(2) },
		{ Functions.Blend(0), nullptr });

	FExpectedAttributes Expected;
	Expected.Roughness = FStackFunctions::LayerIds[2];
	TestStack(*this, Stack, Expected);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerStackInactiveBackgroundIsRejectedTest,
	"Engine.Materials.LayerStack.InactiveBackgroundIsRejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerStackInactiveBackgroundIsRejectedTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLayerStackTests;

	// With no background the first active layer would keep a blend with nothing below it, and every blend above would
	// be paired with the wrong layer. Both translators refuse the layout. The new one also logs the validation warning.
	if (IsNewTranslatorAvailable())
	{
		AddExpectedError(TEXT("LayerValidation:Invalid number of layers"), EAutomationExpectedErrorFlags::Contains, 0);
	}

	const FStackFunctions Functions;
	const FMaterialLayersFunctions Stack = MakeStack(
		{ nullptr, Functions.Layer(1), Functions.Layer(2) },
		{ Functions.Blend(0), Functions.Blend(1) });

	for (const bool bUseNewTranslator : { false, true })
	{
		TCHAR const* Translator = bUseNewTranslator ? TEXT("New") : TEXT("Legacy");
		if (bUseNewTranslator && !IsNewTranslatorAvailable())
		{
			AddInfo(TEXT("New translator skipped: legacy support is enforced for every translation (r.Material.Translator.EnforceLegacySupport)."));
			continue;
		}

		TStrongObjectPtr<UMaterial> Material = CreateLayeredMaterial(Stack, bUseNewTranslator);

		TArray<FString> Errors;
		const FString Source = TranslateMaterialSource(*Material, Errors);
		for (FString const& Error : Errors)
		{
			AddInfo(FString::Printf(TEXT("%s translator error: %s"), Translator, *Error));
		}
		TestTrue(FString::Printf(TEXT("%s translator: translation fails"), Translator), Source.IsEmpty());
		TestTrue(FString::Printf(TEXT("%s translator: an error is reported"), Translator), Errors.Num() > 0);
	}
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
