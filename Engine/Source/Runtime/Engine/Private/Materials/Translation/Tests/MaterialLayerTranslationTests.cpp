// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/Translation/MaterialLayerTranslation.h"
#include "Materials/Translation/Tests/MaterialTranslationTestHarness.h"
#include "RHIShaderPlatform.h"
#include "StaticParameterSet.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

// A layer root translated on its own with TranslateMaterialLayer: the uniform layout and the referenced textures it owns, the
// parameter overrides of a function instance root, and the inputs it requires from its palette.
namespace UE::MaterialLayerTranslationTests
{

using namespace UE::MaterialTranslationTests;

// The translation of a layer root at high quality for the running shader platform.
struct FMaterialLayerTest : public FGCObject
{
	FMaterialLayerTranslation Translation;
	TArray<FString> Errors;

	//~ Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddPropertyReferencesWithStructARO(FMaterialLayerTranslation::StaticStruct(), &Translation);
	}

	virtual FString GetReferencerName() const override
	{
		return TEXT("FMaterialLayerTest");
	}
	//~ End FGCObject interface

	bool Translate(UMaterialFunctionInterface& InLayerRoot)
	{
		const FTranslateMaterialLayerParams Params{
			.LayerRoot = &InLayerRoot,
			.ShaderPlatform = GMaxRHIShaderPlatform,
			.QualityLevel = EMaterialQualityLevel::High,
			.OutCompileErrors = &Errors,
		};
		return MaterialTranslation::TranslateMaterialLayer(Params, Translation);
	}

	bool TranslateOrError(FAutomationTestBase& Test, UMaterialFunctionInterface& InLayerRoot)
	{
		if (Translate(InLayerRoot))
		{
			return true;
		}
		Test.AddError(FString::Printf(TEXT("Layer translation failed: %s"), *FString::Join(Errors, TEXT(" | "))));
		return false;
	}

	bool HasError(const TCHAR* Text) const
	{
		return Errors.ContainsByPredicate([Text](FString const& Error)
		{
			return Error.Contains(Text, ESearchCase::CaseSensitive);
		});
	}
};

static TStrongObjectPtr<UMaterialFunction> NewLayerFunction()
{
	TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	Function->SetMaterialFunctionUsage(EMaterialFunctionUsage::MaterialLayer);
	return Function;
}

// Adds the output of the layer function, fed by the given expression.
static void AddLayerOutput(UMaterialFunction& InOutFunction, UMaterialExpression* InResult)
{
	UMaterialExpressionFunctionOutput* Output = AddExpression<UMaterialExpressionFunctionOutput>(InOutFunction);
	Output->OutputName = TEXT("Result");
	Output->A.Connect(0, InResult);
	Output->ConditionallyGenerateId(true);
}

static UMaterialExpressionTextureSampleParameter2D* AddTextureParameter(UMaterialFunction& InOutFunction, FName InName, UTexture* InTexture)
{
	UMaterialExpressionTextureSampleParameter2D* Parameter = AddExpression<UMaterialExpressionTextureSampleParameter2D>(InOutFunction);
	Parameter->ParameterName = InName;
	Parameter->Texture = InTexture;
	Parameter->AutoSetSampleType();
	return Parameter;
}

// Returns whether the set holds a numeric parameter of the given type and name.
static bool HasNumericParameter(FUniformExpressionSet const& InSet, EMaterialParameterType InType, FName InName)
{
	// The set has no numeric parameter count accessor. Adding a parameter no layer can have to a copy returns the count.
	FUniformExpressionSet CountProbe = InSet;
	const int32 NumNumericParameters = CountProbe.FindOrAddNumericParameter(EMaterialParameterType::Scalar, FMaterialParameterInfo(TEXT("__MaterialLayerTestCountProbe__")), MAX_uint32);
	for (int32 ParameterIndex = 0; ParameterIndex < NumNumericParameters; ++ParameterIndex)
	{
		FMaterialNumericParameterInfo const& Parameter = InSet.GetNumericParameter(ParameterIndex);
		if (Parameter.ParameterType == InType && Parameter.ParameterInfo.GetName() == InName)
		{
			return true;
		}
	}
	return false;
}

} // namespace UE::MaterialLayerTranslationTests

// A layer with a scalar, a vector and a texture parameter and a preshader translates to a uniform layout holding them,
// whose texture index points into referenced textures only the layer's texture is in. Translating it again gives the
// same layout.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationUniformLayoutTest, "System.Engine.Materials.LayerTranslation.UniformLayout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationUniformLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	const TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();

	UMaterialExpressionScalarParameter* Roughness = AddExpression<UMaterialExpressionScalarParameter>(*Function);
	Roughness->ParameterName = TEXT("Roughness");
	Roughness->DefaultValue = 0.25f;

	UMaterialExpressionConstant* Two = AddExpression<UMaterialExpressionConstant>(*Function);
	Two->R = 2.0f;

	// Folds into a preshader.
	UMaterialExpressionMultiply* ScaledRoughness = AddExpression<UMaterialExpressionMultiply>(*Function);
	ScaledRoughness->A.Connect(0, Roughness);
	ScaledRoughness->B.Connect(0, Two);

	UMaterialExpressionVectorParameter* Tint = AddExpression<UMaterialExpressionVectorParameter>(*Function);
	Tint->ParameterName = TEXT("Tint");
	Tint->DefaultValue = FLinearColor(1.0f, 0.5f, 0.25f, 1.0f);

	UMaterialExpressionTextureSampleParameter2D* Albedo = AddTextureParameter(*Function, TEXT("Albedo"), GEngine->DefaultTexture);

	UMaterialExpressionMultiply* TintedAlbedo = AddExpression<UMaterialExpressionMultiply>(*Function);
	TintedAlbedo->A.Connect(0, Albedo);
	TintedAlbedo->B.Connect(0, Tint);

	UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
	Make->BaseColor.Connect(0, TintedAlbedo);
	Make->Roughness.Connect(0, ScaledRoughness);
	AddLayerOutput(*Function, Make);

	FMaterialLayerTest Test;
	UTEST_TRUE(TEXT("The layer translates"), Test.TranslateOrError(*this, *Function));

	FMaterialLayerUniformLayout const& Layout = Test.Translation.UniformLayout;
	UTEST_FALSE(TEXT("The uniform layout holds uniforms"), Layout.UniformExpressionSet.IsEmpty());
	UTEST_TRUE(TEXT("The scalar parameter is the layer's"), HasNumericParameter(Layout.UniformExpressionSet, EMaterialParameterType::Scalar, TEXT("Roughness")));
	UTEST_TRUE(TEXT("The vector parameter is the layer's"), HasNumericParameter(Layout.UniformExpressionSet, EMaterialParameterType::Vector, TEXT("Tint")));
	UTEST_TRUE(TEXT("The scaled roughness is a preshader"), Layout.UniformExpressionSet.GetPreshaderData().Num() > 0);
	// The texture parameter takes no room in the uniform buffer, the scalar and vector parameters and the preshader do.
	UTEST_TRUE(TEXT("The numeric parameters and the preshader are in the uniform buffer"), Layout.UniformExpressionSet.GetUniformBufferSize() > 0u);
	UTEST_EQUAL(TEXT("One 2D texture parameter"), Layout.UniformExpressionSet.GetNumTextures(EMaterialTextureParameterType::Standard2D), 1);

	FMaterialTextureParameterInfo const& TextureParameter = Layout.UniformExpressionSet.GetTextureParameter(EMaterialTextureParameterType::Standard2D, 0);
	UTEST_EQUAL(TEXT("The texture parameter is the layer's"), TextureParameter.ParameterInfo.GetName(), FName(TEXT("Albedo")));
	UTEST_EQUAL(TEXT("The texture parameter indexes the first referenced texture"), TextureParameter.TextureIndex, 0);
	UTEST_EQUAL(TEXT("The layer references one texture"), Layout.ReferencedTextures.Textures.Num(), 1);
	UTEST_TRUE(TEXT("The referenced texture is the layer's"), Layout.ReferencedTextures.Textures[0] == GEngine->DefaultTexture);
	UTEST_EQUAL(TEXT("The implicit texture coordinate is required"), Test.Translation.RequiredInputs.TexCoordMask, 1u);

	FMaterialLayerTest SecondTest;
	UTEST_TRUE(TEXT("The layer translates again"), SecondTest.TranslateOrError(*this, *Function));
	UTEST_TRUE(TEXT("The uniform layout is the same"), SecondTest.Translation.UniformLayout.UniformExpressionSet == Layout.UniformExpressionSet);
	// operator== does not compare the uniform buffer size.
	UTEST_EQUAL(TEXT("The uniform buffer size is the same"), SecondTest.Translation.UniformLayout.UniformExpressionSet.GetUniformBufferSize(), Layout.UniformExpressionSet.GetUniformBufferSize());
	UTEST_TRUE(TEXT("The referenced textures are the same"), SecondTest.Translation.UniformLayout.ReferencedTextures.Textures == Layout.ReferencedTextures.Textures);

	return true;
}

// The parameter overrides of a function instance used as the layer root apply to the graph: a static switch it
// overrides selects another branch, so another texture is referenced.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationInstanceOverrideTest, "System.Engine.Materials.LayerTranslation.InstanceOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationInstanceOverrideTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	UTexture* const DefaultBranchTexture = GEngine->DefaultTexture;
	UTexture* const OverrideBranchTexture = GEngine->DefaultDiffuseTexture;
	UTEST_TRUE(TEXT("Two distinct test textures"), DefaultBranchTexture && OverrideBranchTexture && DefaultBranchTexture != OverrideBranchTexture);

	const TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();

	UMaterialExpressionStaticSwitchParameter* Switch = AddExpression<UMaterialExpressionStaticSwitchParameter>(*Function);
	Switch->ParameterName = TEXT("UseOverrideBranch");
	Switch->DefaultValue = false;
	Switch->A.Connect(0, AddTextureParameter(*Function, TEXT("OverrideBranch"), OverrideBranchTexture));
	Switch->B.Connect(0, AddTextureParameter(*Function, TEXT("DefaultBranch"), DefaultBranchTexture));

	UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
	Make->BaseColor.Connect(0, Switch);
	AddLayerOutput(*Function, Make);

	FMaterialLayerTest BaseTest;
	UTEST_TRUE(TEXT("The base function translates"), BaseTest.TranslateOrError(*this, *Function));
	UTEST_EQUAL(TEXT("The base function references one texture"), BaseTest.Translation.UniformLayout.ReferencedTextures.Textures.Num(), 1);
	UTEST_TRUE(TEXT("The base function references the default branch texture"), BaseTest.Translation.UniformLayout.ReferencedTextures.Textures[0] == DefaultBranchTexture);

	const TStrongObjectPtr<UMaterialFunctionInstance> Instance(NewObject<UMaterialFunctionInstance>(GetTransientPackage(), NAME_None, RF_Transient));
	Instance->SetParent(Function.Get());
	FStaticSwitchParameter SwitchOverride;
	SwitchOverride.ParameterInfo.Name = TEXT("UseOverrideBranch");
	SwitchOverride.Value = true;
	SwitchOverride.bOverride = true;
	Instance->StaticSwitchParameterValues.Add(SwitchOverride);

	FMaterialLayerTest InstanceTest;
	UTEST_TRUE(TEXT("The function instance translates"), InstanceTest.TranslateOrError(*this, *Instance));
	UTEST_EQUAL(TEXT("The function instance references one texture"), InstanceTest.Translation.UniformLayout.ReferencedTextures.Textures.Num(), 1);
	UTEST_TRUE(TEXT("The function instance references the override branch texture"), InstanceTest.Translation.UniformLayout.ReferencedTextures.Textures[0] == OverrideBranchTexture);

	return true;
}

// The texture coordinates a layer reads are reported as required inputs, whether read by a texture coordinate
// expression or by the unconnected coordinates pin of a texture sample.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationRequiredInputsTest, "System.Engine.Materials.LayerTranslation.RequiredInputs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationRequiredInputsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	const TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();

	UMaterialExpressionTextureCoordinate* TexCoord1 = AddExpression<UMaterialExpressionTextureCoordinate>(*Function);
	TexCoord1->CoordinateIndex = 1;

	UMaterialExpressionTextureSample* ImplicitUVSample = AddExpression<UMaterialExpressionTextureSample>(*Function);
	ImplicitUVSample->Texture = GEngine->DefaultTexture;
	ImplicitUVSample->AutoSetSampleType();

	UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
	Make->BaseColor.Connect(0, ImplicitUVSample);
	Make->EmissiveColor.Connect(0, TexCoord1);
	AddLayerOutput(*Function, Make);

	FMaterialLayerTest Test;
	UTEST_TRUE(TEXT("The layer translates"), Test.TranslateOrError(*this, *Function));
	UTEST_EQUAL(TEXT("Texture coordinates 0 and 1 are required"), Test.Translation.RequiredInputs.TexCoordMask, 0x3u);
	UTEST_EQUAL(TEXT("No virtual texture feedback is stored"), Test.Translation.RequiredInputs.NumVirtualTextureFeedbackRequests, 0);

	return true;
}

// A layer using a vertex interpolator is rejected, a layer is only evaluated in the pixel and the compute stage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationVertexInterpolatorTest, "System.Engine.Materials.LayerTranslation.VertexInterpolator", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationVertexInterpolatorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	const TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();
	UMaterialExpressionVertexInterpolator* Interpolator = AddExpression<UMaterialExpressionVertexInterpolator>(*Function);
	Interpolator->Input.Connect(0, AddExpression<UMaterialExpressionTextureCoordinate>(*Function));
	UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
	Make->EmissiveColor.Connect(0, Interpolator);
	AddLayerOutput(*Function, Make);

	FMaterialLayerTest Test;
	UTEST_FALSE(TEXT("A layer using a vertex interpolator fails to translate"), Test.Translate(*Function));
	AddInfo(FString::Printf(TEXT("Vertex interpolator errors: %s"), *FString::Join(Test.Errors, TEXT(" | "))));
	UTEST_TRUE(TEXT("The vertex interpolator is reported"), Test.HasError(TEXT("A layer cannot use vertex interpolators")));

	return true;
}

// A layer reading a material parameter collection carries the collection in its uniform layout, which the buffer fill
// binds the collection's uniform buffer from.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationParameterCollectionTest, "System.Engine.Materials.LayerTranslation.ParameterCollection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationParameterCollectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	const TStrongObjectPtr<UMaterialParameterCollection> Collection(NewObject<UMaterialParameterCollection>(GetTransientPackage(), NAME_None, RF_Transient));
	FCollectionScalarParameter& Wetness = Collection->ScalarParameters.AddDefaulted_GetRef();
	Wetness.ParameterName = TEXT("Wetness");
	Wetness.DefaultValue = 0.5f;

	const TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();
	UMaterialExpressionCollectionParameter* CollectionParameter = AddExpression<UMaterialExpressionCollectionParameter>(*Function);
	CollectionParameter->Collection = Collection.Get();
	CollectionParameter->ParameterName = Wetness.ParameterName;
	CollectionParameter->ParameterId = Wetness.Id;

	UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
	Make->Roughness.Connect(0, CollectionParameter);
	AddLayerOutput(*Function, Make);

	FMaterialLayerTest Test;
	UTEST_TRUE(TEXT("The layer translates"), Test.TranslateOrError(*this, *Function));

	// FUniformExpressionSet has no accessor for its collections, so compare against the layout with them cleared.
	FUniformExpressionSet WithoutCollections = Test.Translation.UniformLayout.UniformExpressionSet;
	WithoutCollections.SetParameterCollections({});
	UTEST_FALSE(TEXT("The uniform layout holds the parameter collection"), WithoutCollections == Test.Translation.UniformLayout.UniformExpressionSet);

	return true;
}

// A layer root whose output is not a MaterialAttributes value is rejected.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationInvalidRootTest, "System.Engine.Materials.LayerTranslation.InvalidRoot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationInvalidRootTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	const TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();

	UMaterialExpressionConstant* Constant = AddExpression<UMaterialExpressionConstant>(*Function);
	Constant->R = 1.0f;
	AddLayerOutput(*Function, Constant);

	FMaterialLayerTest Test;
	UTEST_FALSE(TEXT("The translation fails"), Test.Translate(*Function));
	UTEST_TRUE(TEXT("The output type is reported"), Test.HasError(TEXT("is not a MaterialAttributes value")));

	return true;
}

// A translation reported through the reflection of FMaterialLayerTranslation keeps the textures of the layer alive once
// the layer root is gone, and stops doing so once it is released.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLayerTranslationReferencedTexturesGCTest, "System.Engine.Materials.LayerTranslation.ReferencedTexturesGC", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialLayerTranslationReferencedTexturesGCTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialLayerTranslationTests;

	TStrongObjectPtr<UMaterialFunction> Function = NewLayerFunction();

	// Only the layer function references the texture.
	TWeakObjectPtr<UTexture2D> Texture = UTexture2D::CreateTransient(4, 4);
	UTEST_TRUE(TEXT("The transient texture is created"), Texture.IsValid());

	UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Function);
	Make->BaseColor.Connect(0, AddTextureParameter(*Function, TEXT("Albedo"), Texture.Get()));
	AddLayerOutput(*Function, Make);

	TUniquePtr<FMaterialLayerTest> Test = MakeUnique<FMaterialLayerTest>();
	UTEST_TRUE(TEXT("The layer translates"), Test->TranslateOrError(*this, *Function));
	UTEST_EQUAL(TEXT("The layer references one texture"), Test->Translation.UniformLayout.ReferencedTextures.Textures.Num(), 1);

	Function.Reset();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	UTEST_TRUE(TEXT("The reported translation keeps the texture alive"), Texture.IsValid());

	Test.Reset();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	UTEST_FALSE(TEXT("The texture is collected once the translation is released"), Texture.IsValid());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
