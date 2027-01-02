// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The custom HLSL and vertex interpolator expressions, which a cooker without Engine loads and translates.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "MaterialBuildTestEngineHost.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionUserSceneTexture.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "TestHarness.h"
#include "UObject/NaniteResearchStreamObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UnrealType.h"

namespace UE::MaterialBuild::Tests::Translation
{

namespace
{
	// Adds a custom HLSL node without inputs. A new node has one unnamed input, which the translation skips.
	UMaterialExpressionCustom* AddCustom(UMaterial& Material, const TCHAR* Description, const TCHAR* Code, ECustomMaterialOutputType OutputType)
	{
		UMaterialExpressionCustom* Custom = AddExpression<UMaterialExpressionCustom>(Material);
		Custom->Description = Description;
		Custom->Code = Code;
		Custom->OutputType = OutputType;
		Custom->Inputs.Reset();
		return Custom;
	}

	int32 CountOf(const FString& Source, const TCHAR* Text)
	{
		int32 Count = 0;
		for (int32 At = Source.Find(Text, ESearchCase::CaseSensitive); At != INDEX_NONE; At = Source.Find(Text, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
		{
			++Count;
		}
		return Count;
	}
}

// Catches a class, struct or enum whose path isn't /Script/Engine, which saved materials name it by.
TEST_CASE("MaterialBuild::Custom::The types keep their Engine paths", "[MaterialBuild][Custom]")
{
	CHECK(UMaterialExpressionCustom::StaticClass()->GetPathName() == TEXT("/Script/Engine.MaterialExpressionCustom"));
	CHECK(UMaterialExpressionVertexInterpolator::StaticClass()->GetPathName() == TEXT("/Script/Engine.MaterialExpressionVertexInterpolator"));
	CHECK(FCustomInput::StaticStruct()->GetPathName() == TEXT("/Script/Engine.CustomInput"));
	CHECK(FCustomOutput::StaticStruct()->GetPathName() == TEXT("/Script/Engine.CustomOutput"));
	CHECK(FCustomDefine::StaticStruct()->GetPathName() == TEXT("/Script/Engine.CustomDefine"));
	CHECK(StaticEnum<ECustomMaterialOutputType>()->GetPathName() == TEXT("/Script/Engine.ECustomMaterialOutputType"));
	CHECK(StaticEnum<ECustomMaterialClipInstruction>()->GetPathName() == TEXT("/Script/Engine.ECustomMaterialClipInstruction"));
}

// Catches a node whose title or pins aren't the ones its properties describe.
TEST_CASE("MaterialBuild::Custom::The nodes show their description and inputs", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("Two inputs"), TEXT("return First + Second;"), CMOT_Float1);
	Custom->Inputs.SetNum(2);
	Custom->Inputs[0].InputName = TEXT("First");
	Custom->Inputs[1].InputName = TEXT("Second");

	TArray<FString> Captions;
	Custom->GetCaption(Captions);
	CHECK(Captions == TArray<FString>{ TEXT("Two inputs") });
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const TArrayView<FExpressionInput*> InputsView = Custom->GetInputsView();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	REQUIRE(InputsView.Num() == 2);
	CHECK(InputsView[0] == &Custom->Inputs[0].Input);
	CHECK(InputsView[1] == &Custom->Inputs[1].Input);
	CHECK(Custom->GetInput(1) == &Custom->Inputs[1].Input);
	CHECK(Custom->GetInput(2) == nullptr);
	CHECK(Custom->GetInputName(1) == FName(TEXT("Second")));
	CHECK(Custom->GetInputName(2).IsNone());

	UMaterialExpressionVertexInterpolator* Interpolator = AddExpression<UMaterialExpressionVertexInterpolator>(*Material);
	Captions.Reset();
	Interpolator->GetCaption(Captions);
	CHECK(Captions == TArray<FString>{ TEXT("VertexInterpolator") });
	CHECK(Interpolator->GetInput(0) == &Interpolator->Input);
	CHECK(Interpolator->GetInput(1) == nullptr);
}

// Catches a part of the node that doesn't reach the generated HLSL when no Engine is there.
TEST_CASE("MaterialBuild::Custom::The custom HLSL translates without Engine", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialEditorOnlyData& Inputs = *Material->GetEditorOnlyData();

	SECTION("The code, its input, defines, includes and preamble")
	{
		UMaterialExpressionConstant* Constant = AddExpression<UMaterialExpressionConstant>(*Material);
		Constant->R = 0.375f;
		UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("2 Tone blend"), TEXT("return Weight * CUSTOM_TEST_SCALE + PreambleHelper();"), CMOT_Float1);
		FCustomInput& Weight = Custom->Inputs.AddDefaulted_GetRef();
		Weight.InputName = TEXT("Weight");
		Weight.Input.Connect(0, Constant);
		Custom->AdditionalDefines.Add({ TEXT("CUSTOM_TEST_SCALE"), TEXT("0.625") });
		Custom->IncludeFilePaths.Add(TEXT("/Engine/Private/Random.ush"));
		Custom->Preamble = TEXT("float PreambleHelper() { return 0.0625f; }");
		Inputs.Roughness.Connect(0, Custom);

		const FTranslation Translation = Translate(*Material);
		INFO(Translation.AllErrors());
		REQUIRE(Translation.bSucceeded);
		CHECK(Translation.MaterialSource.Contains(TEXT("return Weight * CUSTOM_TEST_SCALE + PreambleHelper();"), ESearchCase::CaseSensitive));
		CHECK(Translation.MaterialSource.Contains(TEXT("#define CUSTOM_TEST_SCALE 0.625"), ESearchCase::CaseSensitive));
		CHECK(Translation.MaterialSource.Contains(TEXT("#include \"/Engine/Private/Random.ush\""), ESearchCase::CaseSensitive));
		CHECK(Translation.MaterialSource.Contains(TEXT("float PreambleHelper() { return 0.0625f; }"), ESearchCase::CaseSensitive));
		// The function is named by the description, as an identifier.
		CHECK(Translation.MaterialSource.Contains(TEXT("_2_Tone_blend"), ESearchCase::CaseSensitive));
	}

	// Catches a pin that carries the return value, or the value of another output.
	SECTION("Each additional output has a pin of its own")
	{
		UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("ThreeValues"), TEXT("SecondValue = 0.875f; ThirdValue = 0.625f; return 0.125f;"), CMOT_Float1);
		for (const TCHAR* Name : { TEXT("SecondValue"), TEXT("ThirdValue") })
		{
			FCustomOutput& Output = Custom->AdditionalOutputs.AddDefaulted_GetRef();
			Output.OutputName = Name;
			Output.OutputType = CMOT_Float1;
		}
		Custom->RebuildOutputs();
		REQUIRE(Custom->Outputs.Num() == 3);
		CHECK(Custom->Outputs[1].OutputName == FName(TEXT("SecondValue")));
		CHECK(Custom->Outputs[2].OutputName == FName(TEXT("ThirdValue")));
		CHECK(Custom->GetOutputValueType(1) == MCT_Float);
		CHECK(Custom->GetOutputValueType(2) == MCT_Float);
		Inputs.Specular.Connect(0, Custom);
		Inputs.Roughness.Connect(1, Custom);
		Inputs.Metallic.Connect(2, Custom);

		const FTranslation Translation = Translate(*Material);
		INFO(Translation.AllErrors());
		REQUIRE(Translation.bSucceeded);
		const FString& Source = Translation.MaterialSource;
		CHECK(Source.Contains(TEXT("SecondValue = 0.875f; ThirdValue = 0.625f; return 0.125f;"), ESearchCase::CaseSensitive));

		CHECK(Source.Contains(TEXT("inout MaterialFloat SecondValue, inout MaterialFloat ThirdValue)"), ESearchCase::CaseSensitive));

		// The call assigns the return value to a local and writes each additional output to the local passed for it.
		const TCHAR* CallText = TEXT("_ThreeValues(Parameters, ");
		const int32 Call = Source.Find(CallText, ESearchCase::CaseSensitive);
		REQUIRE(Call != INDEX_NONE);
		const int32 Assign = Source.Find(TEXT(" = "), ESearchCase::CaseSensitive, ESearchDir::FromEnd, Call);
		const int32 Local = Source.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, Assign);
		const int32 ArgsStart = Call + FCString::Strlen(CallText);
		const int32 ArgsEnd = Source.Find(TEXT(")"), ESearchCase::CaseSensitive, ESearchDir::FromStart, ArgsStart);
		TArray<FString> Arguments;
		Source.Mid(ArgsStart, ArgsEnd - ArgsStart).ParseIntoArray(Arguments, TEXT(", "));
		REQUIRE(Arguments.Num() == 2);
		CHECK(Translation.GetPixelInput(TEXT("Specular")) == Source.Mid(Local, Assign - Local));
		// An additional output is copied to another local before its use.
		const auto IsCopyOf = [&Source](const FString& Value, const FString& Argument)
		{
			return Source.Contains(FString::Printf(TEXT("MaterialFloat %s = %s;"), *Value, *Argument), ESearchCase::CaseSensitive);
		};
		CHECK(IsCopyOf(Translation.GetPixelInput(TEXT("Roughness")), Arguments[0]));
		CHECK(IsCopyOf(Translation.GetPixelInput(TEXT("Metallic")), Arguments[1]));
	}

	SECTION("The code names a scene texture by its input")
	{
		Material->MaterialDomain = MD_PostProcess;
		UMaterialExpressionSceneTexture* SceneTexture = AddExpression<UMaterialExpressionSceneTexture>(*Material);
		SceneTexture->SceneTextureId = PPI_CustomDepth;
		UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("ReadScene"),
			TEXT("return SceneTextureLookup(GetDefaultSceneTextureUV(Parameters, Scene.ID), Scene.ID, false).rgb;"), CMOT_Float3);
		FCustomInput& Scene = Custom->Inputs.AddDefaulted_GetRef();
		Scene.InputName = TEXT("Scene");
		Scene.Input.Connect(0, SceneTexture);
		Inputs.EmissiveColor.Connect(0, Custom);

		const FTranslation Translation = Translate(*Material);
		INFO(Translation.AllErrors());
		REQUIRE(Translation.bSucceeded);
		// The replacement keeps the original in a comment.
		CHECK(Translation.MaterialSource.Contains(
			TEXT("return SceneTextureLookup(GetDefaultSceneTextureUV(Parameters, /*Scene.ID=*/ PPI_CustomDepth), /*Scene.ID=*/ PPI_CustomDepth, false).rgb;"), ESearchCase::CaseSensitive));
	}

	// Catches a shorthand that isn't replaced for a fetch or a user scene texture, or that is replaced in a comment.
	SECTION("The code fetches a user scene texture by its input")
	{
		Material->MaterialDomain = MD_PostProcess;
		UMaterialExpressionUserSceneTexture* SceneTexture = AddExpression<UMaterialExpressionUserSceneTexture>(*Material);
		SceneTexture->UserSceneTexture = TEXT("BloomInput");
		UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("FetchScene"),
			TEXT("// Bloom.Fetch(9, 9)\nreturn Bloom.Fetch(1, -1).rgb + float(Bloom.ID);"), CMOT_Float3);
		FCustomInput& Bloom = Custom->Inputs.AddDefaulted_GetRef();
		Bloom.InputName = TEXT("Bloom");
		Bloom.Input.Connect(0, SceneTexture);
		Inputs.EmissiveColor.Connect(0, Custom);

		const FTranslation Translation = Translate(*Material);
		INFO(Translation.AllErrors());
		REQUIRE(Translation.bSucceeded);
		CHECK(Translation.MaterialSource.Contains(TEXT("// Bloom.Fetch(9, 9)"), ESearchCase::CaseSensitive));
		CHECK(Translation.MaterialSource.Contains(
			TEXT("return SceneTextureFetchFunc(Parameters, /*Bloom=*/ PPIUser_BloomInput, 1, -1).rgb + float(/*Bloom.ID=*/ PPIUser_BloomInput);"), ESearchCase::CaseSensitive));
	}

	// Catches a scene texture input whose value is sampled although the code only fetches it, or dropped although the code reads it.
	SECTION("A scene texture input is sampled only when the code reads its value")
	{
		Material->MaterialDomain = MD_PostProcess;
		UMaterialExpressionSceneTexture* SceneTexture = AddExpression<UMaterialExpressionSceneTexture>(*Material);
		SceneTexture->SceneTextureId = PPI_CustomDepth;
		UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("Sampled"), TEXT("return Scene.rgb;"), CMOT_Float3);
		FCustomInput& Scene = Custom->Inputs.AddDefaulted_GetRef();
		Scene.InputName = TEXT("Scene");
		Scene.Input.Connect(0, SceneTexture);
		Inputs.EmissiveColor.Connect(0, Custom);
		const FTranslation Read = Translate(*Material);
		INFO(Read.AllErrors());
		REQUIRE(Read.bSucceeded);

		Custom->Code = TEXT("return Scene.Fetch(0, 0).rgb;");
		const FTranslation Fetched = Translate(*Material);
		INFO(Fetched.AllErrors());
		REQUIRE(Fetched.bSucceeded);
		const TCHAR* Sample = TEXT(" = SceneTextureLookup(Parameters, ");
		CHECK(CountOf(Read.MaterialSource, Sample) > 0);
		CHECK(CountOf(Fetched.MaterialSource, Sample) == 0);
	}

	SECTION("A define without a name is an error")
	{
		UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("BadDefine"), TEXT("return 1.0f;"), CMOT_Float1);
		Custom->AdditionalDefines.AddDefaulted();
		Inputs.Roughness.Connect(0, Custom);
		const FTranslation Translation = Translate(*Material);
		CHECK_FALSE(Translation.bSucceeded);
		CHECK(Translation.HasError(TEXT("Define with index '0' has no valid name.")));
	}
}

// Catches a scene texture that code reads without an input and that the material isn't checked or set up for. An opaque
// surface material may not read a scene texture, so the error shows that the translation found which one the code reads.
TEST_CASE("MaterialBuild::Custom::A scene texture read without an input is found in the code", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("Inline"), TEXT(""), CMOT_Float1);
	Material->GetEditorOnlyData()->Roughness.Connect(0, Custom);
	const auto TranslateCode = [&Material, Custom](const TCHAR* Code)
	{
		Custom->Code = Code;
		return Translate(*Material);
	};
	const TCHAR* OpaqueError = TEXT("SceneTexture expressions cannot be used in opaque materials");

	// An index that is a local constant.
	const FTranslation Constant = TranslateCode(TEXT("const int Index = PPI_CustomDepth; return SceneTextureLookup(float2(0, 0), Index, false).r;"));
	INFO(Constant.AllErrors());
	CHECK(Constant.HasError(OpaqueError));

	const FTranslation User = TranslateCode(TEXT("return SceneTextureFetch(PPIUser_Bloom, float2(0, 0)).r;"));
	INFO(User.AllErrors());
	CHECK(User.HasError(OpaqueError));

	// An index only known on the GPU turns the scene textures on, without naming one to check.
	const FTranslation Dynamic = TranslateCode(TEXT("int Index = int(Parameters.TwoSidedSign); return SceneTextureLookup(float2(0, 0), Index, false).r;"));
	INFO(Dynamic.AllErrors());
	REQUIRE(Dynamic.bSucceeded);
	CHECK(Dynamic.MaterialSource.Contains(TEXT("__MIR_SceneTextureRef_0"), ESearchCase::CaseSensitive));

	const FTranslation Commented = TranslateCode(TEXT("/* SceneTextureLookup(float2(0, 0), PPI_CustomDepth, false) */ return 1.0f;"));
	INFO(Commented.AllErrors());
	REQUIRE(Commented.bSucceeded);
	CHECK_FALSE(Commented.MaterialSource.Contains(TEXT("__MIR_SceneTextureRef"), ESearchCase::CaseSensitive));
}

// Catches a discard in the code that the shader compile isn't told about, or an override of the search that is ignored.
TEST_CASE("MaterialBuild::Custom::A discard in the code is found unless the node says otherwise", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("Discards"), TEXT("clip(-1); return 1.0f;"), CMOT_Float1);
	Material->GetEditorOnlyData()->Roughness.Connect(0, Custom);
	CHECK(Custom->HasPixelDiscard());
	const FTranslation Discarding = Translate(*Material);
	INFO(Discarding.AllErrors());
	REQUIRE(Discarding.bSucceeded);
	CHECK(Discarding.bUsesCustomHLSLPixelDiscard);

	Custom->ContainsClipInstruction = CMCI_No;
	CHECK_FALSE(Custom->HasPixelDiscard());
	const FTranslation Kept = Translate(*Material);
	INFO(Kept.AllErrors());
	REQUIRE(Kept.bSucceeded);
	CHECK_FALSE(Kept.bUsesCustomHLSLPixelDiscard);
	Custom->Code = TEXT("return 1.0f;");
	Custom->ContainsClipInstruction = CMCI_Search;
	CHECK_FALSE(Custom->HasPixelDiscard());
	Custom->ContainsClipInstruction = CMCI_Yes;
	CHECK(Custom->HasPixelDiscard());
	// The search finds the HLSL keyword too.
	Custom->Code = TEXT("if (View.GameTime < 0) discard; return 1.0f;");
	Custom->ContainsClipInstruction = CMCI_Search;
	CHECK(Custom->HasPixelDiscard());
}

// Catches an attribute that a cook leaves out because the material doesn't seem to write it: the code can write any of them.
TEST_CASE("MaterialBuild::Custom::A node that outputs material attributes counts as writing every property", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	Material->bUseMaterialAttributes = true;
	UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("Attributes"), TEXT("return 1.0f;"), CMOT_Float1);
	Material->UpdateCachedExpressionData();
	CHECK_FALSE(Material->GetCachedExpressionData().IsPropertyConnected(MP_WorldPositionOffset));

	Custom->OutputType = CMOT_MaterialAttributes;
	Material->UpdateCachedExpressionData();
	CHECK(Material->GetCachedExpressionData().IsPropertyConnected(MP_WorldPositionOffset));
	CHECK(Custom->IsResultMaterialAttributes(0, {}));

	// An additional output can carry the attributes too.
	Custom->OutputType = CMOT_Float1;
	Custom->AdditionalOutputs.AddDefaulted_GetRef().OutputType = CMOT_MaterialAttributes;
	Material->UpdateCachedExpressionData();
	CHECK(Material->GetCachedExpressionData().IsPropertyConnected(MP_WorldPositionOffset));
}

// Catches an edit of the pins that leaves the graph node as it was, or an input name that isn't an HLSL identifier.
TEST_CASE("MaterialBuild::Custom::An edit of the pins rebuilds the graph node", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	// An edit to an expression of a preview material doesn't go on to the material's PostEditChangeProperty.
	Material->bIsPreviewMaterial = true;
	UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("Edited"), TEXT("return 1.0f;"), CMOT_Float1);
	Custom->Inputs.AddDefaulted_GetRef().InputName = TEXT("Base Color Tint");

	FRecordingHost Host;
	SetEngineHost(&Host);
	ON_SCOPE_EXIT { SetEngineHost(nullptr); };

	FProperty* InputsProperty = Custom->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMaterialExpressionCustom, Inputs));
	FProperty* NameProperty = FCustomInput::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FCustomInput, InputName));
	REQUIRE(InputsProperty);
	REQUIRE(NameProperty);
	FPropertyChangedEvent NameEvent(NameProperty, EPropertyChangeType::ValueSet);
	NameEvent.SetActiveMemberProperty(InputsProperty);
	Custom->PostEditChangeProperty(NameEvent);
	CHECK(Custom->Inputs[0].InputName == FName(TEXT("BaseColorTint")));
	CHECK(Host.NumReconstructedNodes == 1);

	// The code has no pins.
	FProperty* CodeProperty = Custom->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMaterialExpressionCustom, Code));
	REQUIRE(CodeProperty);
	FPropertyChangedEvent CodeEvent(CodeProperty, EPropertyChangeType::ValueSet);
	Custom->PostEditChangeProperty(CodeEvent);
	CHECK(Host.NumReconstructedNodes == 1);
}

// Catches a load without Engine that keeps code of an old material as it was, which no longer compiles.
TEST_CASE("MaterialBuild::Custom::The code of an old material is updated when it loads", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	const TCHAR* OldCode = TEXT("return ResolvedView.WorldCameraOrigin + View.PreViewTranslation;");
	UMaterialExpressionCustom* Saved = AddCustom(*Material, TEXT("Old"), OldCode, CMOT_Float3);
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
		FObjectAndNameAsStringProxyArchive Archive(Writer, /*bInLoadIfFindFails*/ false);
		Saved->Serialize(Archive);
	}

	const auto Load = [&Material, &Bytes](bool bOld)
	{
		UMaterialExpressionCustom* Loaded = AddExpression<UMaterialExpressionCustom>(*Material);
		FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
		if (bOld)
		{
			Reader.SetCustomVersion(FNaniteResearchStreamObjectVersion::GUID, FNaniteResearchStreamObjectVersion::LWCTypesInShaders - 1, TEXT("Old"));
		}
		FObjectAndNameAsStringProxyArchive Archive(Reader, /*bInLoadIfFindFails*/ false);
		Loaded->Serialize(Archive);
		return Loaded;
	};

	CHECK(Load(false)->Code == OldCode);
	const UMaterialExpressionCustom* Updated = Load(true);
	CHECK(Updated->Code == TEXT("return DFDemote(ResolvedView.WorldCameraOrigin) + DFDemote(ResolvedView.PreViewTranslation);"));
	// The node keeps the original in its comment.
	CHECK(Updated->Desc.Contains(OldCode));

	// Older materials read the size of the render target, which the view no longer has.
	Saved->Code = TEXT("return View.RenderTargetSize;");
	Bytes.Reset();
	{
		FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
		FObjectAndNameAsStringProxyArchive Archive(Writer, /*bInLoadIfFindFails*/ false);
		Saved->Serialize(Archive);
	}
	UMaterialExpressionCustom* Oldest = AddExpression<UMaterialExpressionCustom>(*Material);
	FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
	Reader.SetCustomVersion(FRenderingObjectVersion::GUID, FRenderingObjectVersion::RemovedRenderTargetSize - 1, TEXT("Old"));
	FObjectAndNameAsStringProxyArchive Archive(Reader, /*bInLoadIfFindFails*/ false);
	Oldest->Serialize(Archive);
	CHECK(Oldest->Code == TEXT("return View.BufferSizeAndInvSize.xy;"));
}

// Catches a vertex interpolator that is lost without Engine, or that runs its input in the pixel shader.
TEST_CASE("MaterialBuild::Custom::A vertex interpolator runs its input in the vertex shader", "[MaterialBuild][Custom]")
{
	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionCustom* Custom = AddCustom(*Material, TEXT("VertexWork"), TEXT("return 0.375f;"), CMOT_Float1);
	UMaterialExpressionVertexInterpolator* Interpolator = AddExpression<UMaterialExpressionVertexInterpolator>(*Material);
	Interpolator->Input.Connect(0, Custom);
	UMaterialEditorOnlyData& Inputs = *Material->GetEditorOnlyData();

	// The body of the function that fills the interpolators, which only the vertex shader calls.
	const auto GetInterpolatorsBody = [](const FString& Source)
	{
		const int32 Start = Source.Find(TEXT("void GetCustomInterpolators("), ESearchCase::CaseSensitive);
		REQUIRE(Start != INDEX_NONE);
		return Source.Mid(Start, Source.Find(TEXT("\n}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start) - Start);
	};

	Inputs.Roughness.Connect(0, Custom);
	const FTranslation Direct = Translate(*Material);
	INFO(Direct.AllErrors());
	REQUIRE(Direct.bSucceeded);
	CHECK_FALSE(GetInterpolatorsBody(Direct.MaterialSource).Contains(TEXT("VertexWork"), ESearchCase::CaseSensitive));

	Inputs.Roughness.Connect(0, Interpolator);
	const FTranslation Interpolated = Translate(*Material);
	INFO(Interpolated.AllErrors());
	REQUIRE(Interpolated.bSucceeded);
	CHECK(GetInterpolatorsBody(Interpolated.MaterialSource).Contains(TEXT("VertexWork"), ESearchCase::CaseSensitive));
	CHECK(Material->GetCachedExpressionData().bHasVertexInterpolator);

	Interpolator->Input.Expression = nullptr;
	CHECK_FALSE(Translate(*Material).bSucceeded);
}

} // namespace UE::MaterialBuild::Tests::Translation

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
