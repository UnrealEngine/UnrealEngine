// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/CoreMiscDefines.h"

// The test material is authored from expressions, which only exist with editor-only data: Game builds compile these tests out.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "CharacterTattooBuilderTestUtils.h"
#include "Engine/TextureRenderTarget.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderMaterialBinding.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::CharacterEditTools::Tattoo::Tests::MaterialBindingTests
{
	const FName BaseColor = TEXT("Tattoos Base Color");
	const FName Regions1 = TEXT("Tattoos Regions 1");
	const FName Regions2 = TEXT("Tattoos Regions 2");
	const FName Tat1 = TEXT("Tat 1");
	const FName Tat2 = TEXT("Tat 2");

	/** The reference skin material's tattoo parameters: three textures (default InDefaultTexture) and Tat 1/Tat 2 (default 0.5). */
	TStrongObjectPtr<UMaterial> MakeMaterial(UTexture* InDefaultTexture)
	{
		TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		for (const FName Name : { BaseColor, Regions1, Regions2 })
		{
			UMaterialExpressionTextureSampleParameter2D* Expression = NewObject<UMaterialExpressionTextureSampleParameter2D>(Material.Get());
			Expression->ParameterName = Name;
			Expression->Texture = InDefaultTexture;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
		}
		for (const FName Name : { Tat1, Tat2 })
		{
			UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(Material.Get());
			Expression->ParameterName = Name;
			Expression->DefaultValue = 0.5f;
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
		}
		Material->PostEditChange();
		return Material;
	}

	UTexture* GetTexture(TNotNull<const UMaterialInstanceDynamic*> InMaterial, FName InName)
	{
		UTexture* Value = nullptr;
		InMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(InName), Value);
		return Value;
	}

	float GetScalar(TNotNull<const UMaterialInstanceDynamic*> InMaterial, FName InName)
	{
		float Value = -1.f;
		InMaterial->GetScalarParameterValue(FHashedMaterialParameterInfo(InName), Value);
		return Value;
	}

	/** The render targets a MID's texture overrides still point at (none after unbind/Shutdown). */
	TArray<FString> RenderTargetsOn(TNotNull<const UMaterialInstanceDynamic*> InMaterial)
	{
		TArray<FString> Targets;
		for (const FTextureParameterValue& Value : InMaterial->TextureParameterValues)
		{
			if (Cast<UTextureRenderTarget>(Value.ParameterValue))
			{
				Targets.Add(FString::Printf(TEXT("%s = %s"), *Value.ParameterInfo.Name.ToString(), *GetNameSafe(Value.ParameterValue)));
			}
		}
		return Targets;
	}
}

/**
 * UnbindSurface gives every texture the binding wrote (outputs, clear texture, constant textures) the
 * parent's value back, falls back to ClearTexture when the parent has none (a null write is ignored by the MID, which would
 * keep the render target), applies the inactive scalars and restores scalars only the active binding writes.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderMaterialUnbindTest, "CharacterCreationTools.TattooBuilder.Material.Unbind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderMaterialUnbindTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::MaterialBindingTests;

	UTexture2D* DefaultTexture = MakeSolidTexture(FColor::White);
	UTexture2D* ClearTexture = MakeSolidTexture(FColor::Black);
	UTexture2D* ConstantTexture = MakeSolidTexture(FColor(1, 2, 3));
	const TStrongObjectPtr<UMaterial> Material = MakeMaterial(DefaultTexture);
	const TStrongObjectPtr<UMaterial> NoDefaults = MakeMaterial(nullptr);

	FCharacterTattooBuilderMaterialBinding Binding = MakeTestBinding();
	Binding.ClearTexture = ClearTexture;
	Binding.ConstantTextures.Add(Regions2, ConstantTexture);
	Binding.ScalarsWhenActive.Add(Tat1, 1.f);
	Binding.ScalarsWhenActive.Add(Tat2, 1.f);
	Binding.ScalarsWhenInactive.Add(Tat1, 0.f);

	FCharacterTattooBuilderSurfaceOutput Output;
	Output.Surface = FaceSurface;
	TStrongObjectPtr<UTextureRenderTarget2D> Color(NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient));
	TStrongObjectPtr<UTextureRenderTarget2D> Alpha(NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient));
	Color->InitAutoFormat(4, 4);
	Alpha->InitAutoFormat(4, 4);
	Output.Color = Color.Get();
	Output.Alpha = Alpha.Get();
	Output.bHasContent = true;

	const TStrongObjectPtr<UMaterialInstanceDynamic> MID(UMaterialInstanceDynamic::Create(Material.Get(), GetTransientPackage()));
	const TStrongObjectPtr<UMaterialInstanceDynamic> NoDefaultsMID(UMaterialInstanceDynamic::Create(NoDefaults.Get(), GetTransientPackage()));
	TSet<FString> Logged;
	UE::CharacterEditTools::Tattoo::BindSurface({ MID.Get(), NoDefaultsMID.Get() }, Output, Binding, Logged);

	TestTrue(TEXT("Bound: colour is the output"), GetTexture(MID.Get(), BaseColor) == Color.Get());
	TestTrue(TEXT("Bound: alpha is the output"), GetTexture(MID.Get(), Regions1) == Alpha.Get());
	TestTrue(TEXT("Bound: the constant texture"), GetTexture(MID.Get(), Regions2) == ConstantTexture);
	TestEqual(TEXT("Bound: Tat 1 active"), GetScalar(MID.Get(), Tat1), 1.f);
	TestEqual(TEXT("Bound: Tat 2 active"), GetScalar(MID.Get(), Tat2), 1.f);
	const bool bNoDefaultsBound = GetTexture(NoDefaultsMID.Get(), BaseColor) == Color.Get();
	TestFalse(TEXT("Bound: the MIDs reference the outputs"), RenderTargetsOn(MID.Get()).IsEmpty());

	// A missing clear texture must not leave a prior coverage target or active-only scalar behind.
	Binding.ClearTexture.Reset();
	Output.bHasContent = false;
	UE::CharacterEditTools::Tattoo::BindSurface({ MID.Get(), NoDefaultsMID.Get() }, Output, Binding, Logged);
	UTexture* BlackTexture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
	TestTrue(TEXT("Inactive without ClearTexture uses black for coverage"), GetTexture(MID.Get(), Regions1) == BlackTexture);
	TestEqual(TEXT("Inactive: Tat 1 gets the inactive value"), GetScalar(MID.Get(), Tat1), 0.f);
	TestEqual(TEXT("Inactive: active-only Tat 2 returns to the parent"), GetScalar(MID.Get(), Tat2), 0.5f);

	Binding.ClearTexture = ClearTexture;
	UE::CharacterEditTools::Tattoo::UnbindSurface({ MID.Get(), NoDefaultsMID.Get() }, Binding);

	TestTrue(TEXT("Unbound: colour is the parent's"), GetTexture(MID.Get(), BaseColor) == DefaultTexture);
	TestTrue(TEXT("Unbound: alpha is the parent's"), GetTexture(MID.Get(), Regions1) == DefaultTexture);
	TestTrue(TEXT("Unbound: the constant texture is the parent's"), GetTexture(MID.Get(), Regions2) == DefaultTexture);
	TestEqual(TEXT("Unbound: Tat 1 gets the inactive value"), GetScalar(MID.Get(), Tat1), 0.f);
	TestEqual(TEXT("Unbound: Tat 2 (active binding only) is the parent's"), GetScalar(MID.Get(), Tat2), 0.5f);
	const TArray<FString> Left = RenderTargetsOn(MID.Get());
	TestTrue(FString::Printf(TEXT("Unbound: the MID references no render target (%s)"), *FString::Join(Left, TEXT(", "))), Left.IsEmpty());

	// A parent without values: the MID can't take a null override, so it gets the clear texture instead of keeping the output.
	if (bNoDefaultsBound)
	{
		const TArray<FString> NoDefaultsLeft = RenderTargetsOn(NoDefaultsMID.Get());
		TestTrue(FString::Printf(TEXT("Unbound, no parent value: the MID references no render target (%s)"), *FString::Join(NoDefaultsLeft, TEXT(", "))), NoDefaultsLeft.IsEmpty());
		TestTrue(TEXT("Unbound, no parent value: colour is the clear texture"), GetTexture(NoDefaultsMID.Get(), BaseColor) == ClearTexture);
	}
	else
	{
		AddInfo(TEXT("A material whose texture parameters have no default does not expose them; the no-parent-value case is not reachable here."));
	}
	return true;
}

/** After Shutdown no MID the tool bound references one of its render targets. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderMaterialShutdownReleasesTest, "CharacterCreationTools.TattooBuilder.Material.ShutdownReleases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderMaterialShutdownReleasesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::MaterialBindingTests;

	UTexture2D* DefaultTexture = MakeSolidTexture(FColor::White);
	const TStrongObjectPtr<UMaterial> Material = MakeMaterial(DefaultTexture);
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
	for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
	{
		ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
	}
	FCharacterTattooBuilderMaterialBinding Binding = MakeTestBinding();
	Binding.ClearTexture = MakeSolidTexture(FColor::Black);
	Binding.ConstantTextures.Add(Regions2, MakeSolidTexture(FColor(1, 2, 3)));

	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.ToolName = TEXT("TattooBuilderBindingTest");
	Tool->Initialize(Params);

	const TStrongObjectPtr<UMaterialInstanceDynamic> FaceMID(UMaterialInstanceDynamic::Create(Material.Get(), GetTransientPackage()));
	const TStrongObjectPtr<UMaterialInstanceDynamic> BodyMID(UMaterialInstanceDynamic::Create(Material.Get(), GetTransientPackage()));
	Tool->SetSurfaceMaterials(FaceSurface, { FaceMID.Get() }, Binding);
	Tool->SetSurfaceMaterials(BodySurface, { BodyMID.Get() }, Binding);
	TestFalse(TEXT("While open the face MID references the tool's outputs"), RenderTargetsOn(FaceMID.Get()).IsEmpty());

	Tool->Shutdown();
	for (const TPair<const TCHAR*, const UMaterialInstanceDynamic*>& Entry : { TPair<const TCHAR*, const UMaterialInstanceDynamic*>(TEXT("Face"), FaceMID.Get()),
		TPair<const TCHAR*, const UMaterialInstanceDynamic*>(TEXT("Body"), BodyMID.Get()) })
	{
		const TArray<FString> Left = RenderTargetsOn(Entry.Value);
		TestTrue(FString::Printf(TEXT("After Shutdown the %s MID references no render target (%s)"), Entry.Key, *FString::Join(Left, TEXT(", "))), Left.IsEmpty());
		TestTrue(FString::Printf(TEXT("After Shutdown the %s MID shows the parent's textures"), Entry.Key),
			GetTexture(Entry.Value, BaseColor) == DefaultTexture && GetTexture(Entry.Value, Regions1) == DefaultTexture && GetTexture(Entry.Value, Regions2) == DefaultTexture);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
