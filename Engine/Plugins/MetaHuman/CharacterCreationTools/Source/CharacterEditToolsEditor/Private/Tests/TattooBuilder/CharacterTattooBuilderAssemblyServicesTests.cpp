// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "TattooBuilder/CharacterTattooBuilderEditorServices.h"
#include "TattooBuilder/CharacterTattooBuilderOutputPasses.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/Float16Color.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "RHI.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

/**
 * The editor output services Assembly uses (ICharacterTattooBuilderEditorServices).
 * - Assembly.SaveOutputTexture: render target -> UTexture2D (sRGB BGRA8 colour / linear G8 alpha), settings, naming, round trip;
 * - Assembly.ApplyToMaterial: the MIC binding of a reference skin face instance matches the live MID binding parameter by parameter;
 * - Output.CompactBinding: with Compact8 maps the live MID binds the same two maps to the same parameters;
 * - Assembly.GpuSave: SaveOutputTextures (GPU dilation + encode, one readback) against the float path's bytes, the mip fringe, timings.
 */
namespace UE::CharacterEditToolsEditor::Tattoo::Tests::AssemblyServicesTests
{
	const FName ColorParameter = TEXT("Tattoos Base Color");
	const FName AlphaParameter = TEXT("Tattoos Regions 1");
	const FName Regions2Parameter = TEXT("Tattoos Regions 2");
	const FName MissingParameter = TEXT("Tattoo Parameter That Does Not Exist");
	const TCHAR* const FortFaceSkinPath = TEXT("/MetaHumanFortClass/MaterialEditToolPack/Skin/Materials/MI_FortSkin_Face_UI.MI_FortSkin_Face_UI");
	const FName FaceSurface = TEXT("Face");

	using FOutputTextureSaveRequest = FCharacterTattooBuilderEditorServices::FOutputTextureSaveRequest;
	using FOutputSaveRequest = ICharacterTattooBuilderEditorServices::FOutputSaveRequest;
	using FSavedOutputTextures = ICharacterTattooBuilderEditorServices::FSavedOutputTextures;
	using FMaterialOutputs = ICharacterTattooBuilderEditorServices::FMaterialOutputs;

	/** A single-map save of an sRGB colour map (BC3). */
	FOutputTextureSaveRequest MakeColorSaveRequest(UTextureRenderTarget2D* InSource, UObject* InOuter, FName InName)
	{
		FOutputTextureSaveRequest Request;
		Request.Source = InSource;
		Request.Outer = InOuter;
		Request.Name = InName;
		Request.bSRGB = true;
		return Request;
	}

	/** A single-map save of a linear alpha map. */
	FOutputTextureSaveRequest MakeAlphaSaveRequest(UTextureRenderTarget2D* InSource, UObject* InOuter, FName InName)
	{
		FOutputTextureSaveRequest Request = MakeColorSaveRequest(InSource, InOuter, InName);
		Request.bSRGB = false;
		return Request;
	}

	/** The Assembly save of InColor (BC3, no dilation). */
	FOutputSaveRequest MakePairSaveRequest(UTextureRenderTarget2D* InColor, UObject* InOuter, FName InColorName, FName InAlphaName)
	{
		FOutputSaveRequest Request;
		Request.Color = InColor;
		Request.Outer = InOuter;
		Request.ColorName = InColorName;
		Request.AlphaName = InAlphaName;
		return Request;
	}

	/** A surface with tattoos: its two maps. */
	FMaterialOutputs MakeActiveOutputs(UTexture* InColor, UTexture* InAlpha)
	{
		FMaterialOutputs Outputs;
		Outputs.Color = InColor;
		Outputs.Alpha = InAlpha;
		Outputs.bHasContent = true;
		return Outputs;
	}

	float EncodeSRGB(float InLinear)
	{
		const float L = FMath::Clamp(InLinear, 0.f, 1.f);
		return L <= 0.0031308f ? L * 12.92f : 1.055f * FMath::Pow(L, 1.f / 2.4f) - 0.055f;
	}

	UTexture* GetTexture(TNotNull<const UMaterialInstance*> InMaterial, FName InName)
	{
		UTexture* Value = nullptr;
		InMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(InName), Value);
		return Value;
	}

	float GetScalar(TNotNull<const UMaterialInstance*> InMaterial, FName InName)
	{
		float Value = -1.f;
		InMaterial->GetScalarParameterValue(FHashedMaterialParameterInfo(InName), Value);
		return Value;
	}

	UTexture2D* MakeSolidTexture(const FColor& InColor)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
		TArray<FColor> Pixels;
		Pixels.Init(InColor, 16);
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		Texture->GetPartial<FTextureBuildData>().Source.Init(4, 4, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->UpdateResource();
		return Texture;
	}

	/** A single Native Face surface, CPU-composited at 256. */
	UCharacterTattooBuilderConfig* MakeFortBindingConfig()
	{
		UCharacterTattooBuilderConfig* Config = NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient);
		FCharacterTattooBuilderSurfaceConfig& Face = Config->Surfaces.AddDefaulted_GetRef();
		Face.Name = FaceSurface;
		Face.DisplayName = FText::FromString(TEXT("Face"));
		Face.MeshName = TEXT("Face");
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
		}
		Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
		return Config;
	}

	/** The material binding uses host parameter names and includes a scalar absent from the material. */
	FCharacterTattooBuilderMaterialBinding MakeFortBinding(UTexture* InClear, UTexture* InConstant)
	{
		FCharacterTattooBuilderMaterialBinding Binding;
		Binding.ColorTextureParameter = ColorParameter;
		Binding.AlphaTextureParameter = AlphaParameter;
		Binding.ClearTexture = InClear;
		Binding.ConstantTextures.Add(Regions2Parameter, InConstant);
		Binding.ScalarsWhenActive.Add(TEXT("Tat 1"), 1.f);
		Binding.ScalarsWhenInactive.Add(TEXT("Tat 1"), 0.f);
		for (const TCHAR* Name : { TEXT("Tat 2"), TEXT("Tat 3"), TEXT("Tat 4"), TEXT("Tat 5") })
		{
			Binding.ScalarsWhenActive.Add(Name, 0.f);
			Binding.ScalarsWhenInactive.Add(Name, 0.f);
		}
		Binding.ScalarsWhenActive.Add(MissingParameter, 1.f);
		Binding.ScalarsWhenInactive.Add(MissingParameter, 0.f);
		return Binding;
	}

	/**
	 * Real tattoo maps to save: the Face output of GenerateOutputsForState (CPU compositor) for a rotated, semi-transparent UV layer,
	 * read back as the expected texels.
	 */
	UTextureRenderTarget2D* MakeTattooTarget(UCharacterTattooBuilderConfig* InConfig, UTexture2D* InArt, int32 InSize, bool bInColor, TArray<FFloat16Color>& OutPixels, FText& OutError)
	{
		FCharacterTattooBuilderLayer Layer;
		Layer.Id = FGuid::NewGuid();
		Layer.Name = TEXT("Round trip");
		Layer.Kind = ECharacterTattooBuilderLayerKind::UV;
		Layer.Artwork = InArt;
		Layer.Opacity = 0.7f;
		Layer.UV.Surface = FaceSurface;
		Layer.UV.Center = FVector2D(0.5, 0.5);
		Layer.UV.Size = FVector2D(0.6, 0.4);
		Layer.UV.RotationDegrees = 30.f;
		FCharacterTattooBuilderOfflineRequest Request;
		Request.Config = InConfig;
		Request.State.Layers.Add(MoveTemp(Layer));
		Request.Resolution = InSize;
		Request.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		if (!UCharacterEditTattooBuilderTool::GenerateOutputsForState(Request, Outputs, OutError) || Outputs.IsEmpty())
		{
			return nullptr;
		}
		UTextureRenderTarget2D* Target = bInColor ? Outputs[0].Color : Outputs[0].Alpha;
		FTextureRenderTargetResource* Resource = Target ? Target->GameThread_GetRenderTargetResource() : nullptr;
		OutPixels.Reset();
		if (!Resource || !UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputFloat16(Resource, OutPixels) || OutPixels.Num() != InSize * InSize)
		{
			OutError = FText::FromString(TEXT("read back failed"));
			return nullptr;
		}
		return Target;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderAssemblySaveOutputTextureTest, "CharacterCreationTools.TattooBuilder.Assembly.SaveOutputTexture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderAssemblySaveOutputTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::AssemblyServicesTests;

	const ICharacterTattooBuilderEditorServices* Services = ICharacterTattooBuilderEditorServices::Get();
	if (!TestNotNull(TEXT("The editor services are registered"), Services))
	{
		return false;
	}

	// Refusals need no renderer.
	FText Error;
	TestNull(TEXT("No source"), FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeColorSaveRequest(nullptr, nullptr, TEXT("T_X")), Error));
	TestEqual(TEXT("No source text"), Error.ToString(), FString(TEXT("There is no tattoo render target to save.")));

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No renderer (-nullrhi): render targets can't be read back; the round trip needs a GPU RHI."));
		return true;
	}

	constexpr int32 Size = 64;
	const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor(230, 120, 40, 180)));
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeFortBindingConfig());
	TArray<FFloat16Color> Expected;
	TArray<FFloat16Color> ExpectedAlpha;
	const TStrongObjectPtr<UTextureRenderTarget2D> Target(MakeTattooTarget(Config.Get(), Art.Get(), Size, true, Expected, Error));
	const TStrongObjectPtr<UTextureRenderTarget2D> AlphaTarget(MakeTattooTarget(Config.Get(), Art.Get(), Size, false, ExpectedAlpha, Error));
	if (!TestTrue(FString::Printf(TEXT("Tattoo maps to save (%s)"), *Error.ToString()), Target.IsValid() && AlphaTarget.IsValid()))
	{
		return false;
	}
	TestNull(TEXT("No name"), FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeColorSaveRequest(Target.Get(), nullptr, NAME_None), Error));
	TestEqual(TEXT("No name text"), Error.ToString(), FString(TEXT("The tattoo texture has no name.")));

	const TStrongObjectPtr<UPackage> Outer(NewObject<UPackage>(nullptr, *FString::Printf(TEXT("/Temp/TattooAssemblySave_%s"), *FGuid::NewGuid().ToString()), RF_Transient));
	const TStrongObjectPtr<UTexture2D> Color(FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeColorSaveRequest(Target.Get(), Outer.Get(), TEXT("T_Test_Tattoo_Face_Color")), Error));
	const TStrongObjectPtr<UTexture2D> Alpha(FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeAlphaSaveRequest(AlphaTarget.Get(), Outer.Get(), TEXT("T_Test_Tattoo_Face_Alpha")), Error));
	if (!TestTrue(FString::Printf(TEXT("Saved (%s)"), *Error.ToString()), Color.IsValid() && Alpha.IsValid()))
	{
		return false;
	}

	// Settings.
	TestEqual(TEXT("Colour name"), Color->GetName(), FString(TEXT("T_Test_Tattoo_Face_Color")));
	TestTrue(TEXT("Outered to InOuter, RF_Public"), Color->GetOuter() == Outer.Get() && Alpha->GetOuter() == Outer.Get() && Color->HasAnyFlags(RF_Public) && Alpha->HasAnyFlags(RF_Public));
	TestTrue(TEXT("Colour: BGRA8 source, sRGB, TC_Default"), Color->GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_BGRA8 && Color->SRGB && Color->CompressionSettings == TC_Default && !Color->GetPartial<FTextureBuildData>().CompressionNoAlpha);
	TestTrue(TEXT("Alpha: G8 source, linear, TC_Grayscale"), Alpha->GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_G8 && !Alpha->SRGB && Alpha->CompressionSettings == TC_Grayscale);
	for (const UTexture2D* Texture : { Color.Get(), Alpha.Get() })
	{
		TestTrue(TEXT("Character LOD group, mips from the group, clamp"), Texture->LODGroup == TEXTUREGROUP_Character && Texture->GetPartial<FTextureBuildData>().MipGenSettings == TMGS_FromTextureGroup
			&& Texture->AddressX == TA_Clamp && Texture->AddressY == TA_Clamp);
		TestTrue(TEXT("Source size"), Texture->GetPartial<FTextureBuildData>().Source.GetSizeX() == Size && Texture->GetPartial<FTextureBuildData>().Source.GetSizeY() == Size && Texture->GetPartial<FTextureBuildData>().Source.GetNumMips() == 1);
	}

	// Round trip: colour within 1/255 per channel in its sRGB encoding (8-bit quantization), alpha within 1/255.
	TArray64<uint8> ColorBytes;
	TArray64<uint8> AlphaBytes;
	if (TestTrue(TEXT("Source data"), Color->GetPartial<FTextureBuildData>().Source.GetMipData(ColorBytes, 0) && Alpha->GetPartial<FTextureBuildData>().Source.GetMipData(AlphaBytes, 0)
		&& ColorBytes.Num() == int64(Size) * Size * 4 && AlphaBytes.Num() == int64(Size) * Size))
	{
		const FColor* Stored = reinterpret_cast<const FColor*>(ColorBytes.GetData());
		float MaxColor = 0.f;
		float MaxAlpha = 0.f;
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			const FLinearColor Linear = Expected[Index].GetFloats();
			MaxColor = FMath::Max(MaxColor, FMath::Abs(Stored[Index].R / 255.f - EncodeSRGB(Linear.R)));
			MaxColor = FMath::Max(MaxColor, FMath::Abs(Stored[Index].G / 255.f - EncodeSRGB(Linear.G)));
			MaxColor = FMath::Max(MaxColor, FMath::Abs(Stored[Index].B / 255.f - EncodeSRGB(Linear.B)));
			MaxColor = FMath::Max(MaxColor, FMath::Abs(Stored[Index].A / 255.f - FMath::Clamp(Linear.A, 0.f, 1.f)));
			MaxAlpha = FMath::Max(MaxAlpha, FMath::Abs(AlphaBytes[Index] / 255.f - FMath::Clamp(ExpectedAlpha[Index].R.GetFloat(), 0.f, 1.f)));
		}
		AddInfo(FString::Printf(TEXT("Round trip: colour max %.3f / 255 (sRGB), alpha max %.3f / 255"), MaxColor * 255.f, MaxAlpha * 255.f));
		TestTrue(TEXT("Colour within 1/255 per channel"), MaxColor <= 1.f / 255.f + 1e-4f);
		TestTrue(TEXT("Alpha within 1/255"), MaxAlpha <= 1.f / 255.f + 1e-4f);
		int64 Covered = 0;
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			Covered += Stored[Index].A > 0 ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("The saved colour has tattoo texels (%lld)"), Covered), Covered > 0 && Covered < Expected.Num());
	}

	// A second save under the same name never replaces the first; the plain name is kept for the unpacked asset.
	const TStrongObjectPtr<UTexture2D> Again(FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeColorSaveRequest(Target.Get(), Outer.Get(), TEXT("T_Test_Tattoo_Face_Color")), Error));
	TestTrue(TEXT("Second save: a new object"), Again.IsValid() && Again.Get() != Color.Get() && IsValid(Color.Get()));
	TestTrue(TEXT("Second save: same plain name"), Again.IsValid() && Again->GetFName().GetPlainNameString() == TEXT("T_Test_Tattoo_Face_Color"));

	// Quality.bHighQualityAssemblyCompression reaches the service, which picks BC7 for the colour map before its only
	// compile; the alpha map stays TC_Grayscale either way.
	{
		FOutputTextureSaveRequest HighColorRequest = MakeColorSaveRequest(Target.Get(), Outer.Get(), TEXT("T_Test_Tattoo_Face_Color_BC7"));
		HighColorRequest.bHighQualityCompression = true;
		FOutputTextureSaveRequest HighAlphaRequest = MakeAlphaSaveRequest(AlphaTarget.Get(), Outer.Get(), TEXT("T_Test_Tattoo_Face_Alpha_BC7"));
		HighAlphaRequest.bHighQualityCompression = true;
		const TStrongObjectPtr<UTexture2D> HighColor(FCharacterTattooBuilderEditorServices::SaveOutputTexture(HighColorRequest, Error));
		const TStrongObjectPtr<UTexture2D> HighAlpha(FCharacterTattooBuilderEditorServices::SaveOutputTexture(HighAlphaRequest, Error));
		const TStrongObjectPtr<UTexture2D> DefaultColor(FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeColorSaveRequest(Target.Get(), Outer.Get(), TEXT("T_Test_Tattoo_Face_Color_BC3")), Error));
		TestTrue(FString::Printf(TEXT("High quality colour: TC_BC7, sRGB (%s)"), *Error.ToString()), HighColor.IsValid() && HighColor->CompressionSettings == TC_BC7 && HighColor->SRGB);
		TestTrue(TEXT("High quality flag leaves the alpha map TC_Grayscale"), HighAlpha.IsValid() && HighAlpha->CompressionSettings == TC_Grayscale);
		TestTrue(TEXT("Default colour: TC_Default (BC3 with alpha)"), DefaultColor.IsValid() && DefaultColor->CompressionSettings == TC_Default);
	}

	// Null outer: the transient package.
	const TStrongObjectPtr<UTexture2D> Transient(FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeAlphaSaveRequest(Target.Get(), nullptr, TEXT("T_TattooAssemblyTest_Transient")), Error));
	TestTrue(TEXT("Null outer: transient package"), Transient.IsValid() && Transient->GetOuter() == GetTransientPackage());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderAssemblyApplyToMaterialTest, "CharacterCreationTools.TattooBuilder.Assembly.ApplyToMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderAssemblyApplyToMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::AssemblyServicesTests;

	const ICharacterTattooBuilderEditorServices* Services = ICharacterTattooBuilderEditorServices::Get();
	if (!TestNotNull(TEXT("The editor services are registered"), Services))
	{
		return false;
	}
	UMaterialInterface* FortFace = LoadObject<UMaterialInterface>(nullptr, FortFaceSkinPath);
	if (!TestNotNull(FString::Printf(TEXT("Fort skin face instance %s"), FortFaceSkinPath), FortFace))
	{
		return false;
	}

	const TStrongObjectPtr<UTexture2D> Clear(MakeSolidTexture(FColor::Black));
	const TStrongObjectPtr<UTexture2D> Constant(MakeSolidTexture(FColor(1, 2, 3)));
	const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor::Red));
	const TStrongObjectPtr<UTexture2D> ColorMap(MakeSolidTexture(FColor(200, 10, 10)));
	const TStrongObjectPtr<UTexture2D> AlphaMap(MakeSolidTexture(FColor::White));
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeFortBindingConfig());
	const FCharacterTattooBuilderMaterialBinding Binding = MakeFortBinding(Clear.Get(), Constant.Get());

	auto MakeMIC = [](UMaterialInterface* InParent)
	{
		UMaterialInstanceConstant* MIC = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
		MIC->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(InParent, false);
		MIC->PostEditChange();
		return TStrongObjectPtr<UMaterialInstanceConstant>(MIC);
	};

	// Refusals.
	FText Error;
	TestFalse(TEXT("No material"), Services->ApplyOutputsToMaterial(nullptr, Binding, MakeActiveOutputs(ColorMap.Get(), AlphaMap.Get()), Error));
	TestEqual(TEXT("No material text"), Error.ToString(), FString(TEXT("There is no material instance to bind the tattoos to.")));
	const TStrongObjectPtr<UMaterialInstanceConstant> Refused = MakeMIC(FortFace);
	TestFalse(TEXT("Content without maps"), Services->ApplyOutputsToMaterial(Refused.Get(), Binding, MakeActiveOutputs(nullptr, AlphaMap.Get()), Error));

	// The live MID binding of a tool with the same config, for the parameter-by-parameter comparison (Material.Binding rules).
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.ToolName = TEXT("TattooBuilderAssemblyBinding");
	Tool->Initialize(Params);
	const TStrongObjectPtr<UMaterialInstanceDynamic> MID(UMaterialInstanceDynamic::Create(FortFace, GetTransientPackage()));
	Tool->SetSurfaceMaterials(FaceSurface, { MID.Get() }, Binding);
	TestTrue(TEXT("WaitForIdle (empty)"), Tool->WaitForIdle(10.f));

	auto CompareScalars = [this, &MID](TNotNull<const UMaterialInstanceConstant*> InMIC, const TMap<FName, float>& InScalars, const TCHAR* InWhat)
	{
		for (const TPair<FName, float>& Scalar : InScalars)
		{
			if (Scalar.Key == MissingParameter)
			{
				continue;
			}
			TestEqual(FString::Printf(TEXT("%s: '%s' = the binding value"), InWhat, *Scalar.Key.ToString()), GetScalar(InMIC, Scalar.Key), Scalar.Value);
			TestEqual(FString::Printf(TEXT("%s: '%s' = the live MID's"), InWhat, *Scalar.Key.ToString()), GetScalar(InMIC, Scalar.Key), GetScalar(MID.Get(), Scalar.Key));
		}
		float Unused = 0.f;
		TestFalse(FString::Printf(TEXT("%s: the missing parameter is skipped"), InWhat), InMIC->GetScalarParameterValue(FHashedMaterialParameterInfo(MissingParameter), Unused));
	};

	// Inactive (no content): clear texture on the alpha, no colour override, inactive scalars, constants.
	{
		const TStrongObjectPtr<UMaterialInstanceConstant> MIC = MakeMIC(FortFace);
		const UTexture* ParentColor = GetTexture(MIC.Get(), ColorParameter);
		TestTrue(FString::Printf(TEXT("Inactive applied (%s)"), *Error.ToString()), Services->ApplyOutputsToMaterial(MIC.Get(), Binding, FMaterialOutputs(), Error));
		TestTrue(TEXT("Inactive: alpha is the clear texture (as the MID)"), GetTexture(MIC.Get(), AlphaParameter) == Clear.Get() && GetTexture(MID.Get(), AlphaParameter) == Clear.Get());
		TestTrue(TEXT("Inactive: no colour override"), GetTexture(MIC.Get(), ColorParameter) == ParentColor
			&& !MIC->TextureParameterValues.ContainsByPredicate([](const FTextureParameterValue& Value)
			{
				return Value.ParameterInfo.Name == ColorParameter;
			}));
		TestTrue(TEXT("Inactive: constant texture (as the MID)"), GetTexture(MIC.Get(), Regions2Parameter) == Constant.Get() && GetTexture(MID.Get(), Regions2Parameter) == Constant.Get());
		CompareScalars(MIC.Get(), Binding.ScalarsWhenInactive, TEXT("Inactive"));
	}

	// Active (content): the maps, constants and active scalars; the live tool gets a layer so its MID is active too.
	{
		FCharacterTattooBuilderUVPlacement Placement;
		Placement.Surface = FaceSurface;
		Placement.Center = FVector2D(0.5, 0.5);
		Placement.Size = FVector2D(0.2, 0.2);
		const FGuid Layer = Tool->AddUVLayer(Art.Get(), Placement, false, Error);
		TestTrue(FString::Printf(TEXT("Live layer (%s)"), *Error.ToString()), Layer.IsValid());
		TestTrue(TEXT("WaitForIdle (layer)"), Tool->WaitForIdle(10.f));

		const TStrongObjectPtr<UMaterialInstanceConstant> MIC = MakeMIC(FortFace);
		TestTrue(FString::Printf(TEXT("Active applied (%s)"), *Error.ToString()), Services->ApplyOutputsToMaterial(MIC.Get(), Binding, MakeActiveOutputs(ColorMap.Get(), AlphaMap.Get()), Error));
		TestTrue(TEXT("Active: colour is the map"), GetTexture(MIC.Get(), ColorParameter) == ColorMap.Get());
		TestTrue(TEXT("Active: alpha is the map"), GetTexture(MIC.Get(), AlphaParameter) == AlphaMap.Get());
		const TArray<FCharacterTattooBuilderSurfaceOutput> Outputs = Tool->GetOutputs();
		TestTrue(TEXT("The live MID shows the tool's maps on the same parameters"), !Outputs.IsEmpty() && Outputs[0].bHasContent
			&& GetTexture(MID.Get(), ColorParameter) == Outputs[0].Color && GetTexture(MID.Get(), AlphaParameter) == Outputs[0].Alpha);
		TestTrue(TEXT("Active: constant texture (as the MID)"), GetTexture(MIC.Get(), Regions2Parameter) == Constant.Get() && GetTexture(MID.Get(), Regions2Parameter) == Constant.Get());
		CompareScalars(MIC.Get(), Binding.ScalarsWhenActive, TEXT("Active"));

		// Applying the inactive binding afterwards switches it off (a second run after removing every layer).
		TestTrue(TEXT("Re-applied inactive"), Services->ApplyOutputsToMaterial(MIC.Get(), Binding, FMaterialOutputs(), Error));
		TestEqual(TEXT("Re-applied inactive: Tat 1 = 0"), GetScalar(MIC.Get(), TEXT("Tat 1")), 0.f);
		TestTrue(TEXT("Re-applied inactive: alpha is the clear texture"), GetTexture(MIC.Get(), AlphaParameter) == Clear.Get());
	}

	// A material without the tattoo branch. Tattoos never vanish silently: with tattoos to show, the call is refused
	// naming the material and the missing map parameters, before anything is written. Without tattoos it succeeds and writes nothing.
	{
		const TStrongObjectPtr<UMaterialInstanceConstant> MIC = MakeMIC(UMaterial::GetDefaultMaterial(MD_Surface));
		TestFalse(TEXT("No tattoo parameters, with tattoos: refused"), Services->ApplyOutputsToMaterial(MIC.Get(), Binding, MakeActiveOutputs(ColorMap.Get(), AlphaMap.Get()), Error));
		TestTrue(FString::Printf(TEXT("The refusal names the colour parameter (%s)"), *Error.ToString()), Error.ToString().Contains(Binding.ColorTextureParameter.ToString()));
		TestTrue(TEXT("Refused: nothing written"), MIC->TextureParameterValues.IsEmpty() && MIC->ScalarParameterValues.IsEmpty());
		TestTrue(FString::Printf(TEXT("No tattoo parameters, no tattoos: succeeds (%s)"), *Error.ToString()), Services->ApplyOutputsToMaterial(MIC.Get(), Binding, FMaterialOutputs(), Error));
		TestTrue(TEXT("No tattoo parameters: nothing written"), MIC->TextureParameterValues.IsEmpty() && MIC->ScalarParameterValues.IsEmpty());
	}

	Tool->Shutdown();
	return true;
}

namespace UE::CharacterEditToolsEditor::Tattoo::Tests::AssemblyServicesTests
{
	/** -TSBaselineDir=... of tb-build-test.sh (artifacts), or Saved/TattooBuilder. */
	FString GetArtifactDir()
	{
		FString Dir;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir) || Dir.IsEmpty())
		{
			Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"));
		}
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		return Dir;
	}

	/**
	 * Dark-fringe metric of a BGRA8 sRGB colour source (A = coverage) at mip InMip (box filter in linear, as the texture build): over the
	 * mip texels with mean coverage in [0.1, 0.9], the luminance the material should see (coverage-weighted colour) minus the luminance
	 * of the plain mip colour, in 8-bit sRGB steps. > 0 = darker than it should be (black pulled in from uncovered texels).
	 */
	void MeasureFringe(const uint8* InBGRA, int32 InWidth, int32 InHeight, int32 InMip, double& OutMean, double& OutP95, int64& OutTexels)
	{
		const int32 Block = 1 << InMip;
		const int32 MipW = InWidth / Block;
		const int32 MipH = InHeight / Block;
		TArray<float> Darkening;
		FCriticalSection Lock;
		ParallelFor(MipH, [&](int32 InY)
		{
			TArray<float> Local;
			for (int32 X = 0; X < MipW; ++X)
			{
				double SumA = 0.0;
				FVector3d SumRGB(0.0);
				FVector3d SumRGBA(0.0);
				for (int32 BY = 0; BY < Block; ++BY)
				{
					for (int32 BX = 0; BX < Block; ++BX)
					{
						const uint8* P = InBGRA + ((int64(InY) * Block + BY) * InWidth + (X * Block + BX)) * 4;
						const FLinearColor L(FColor(P[2], P[1], P[0], P[3]));
						const double A = P[3] / 255.0;
						SumA += A;
						SumRGB += FVector3d(L.R, L.G, L.B);
						SumRGBA += FVector3d(L.R, L.G, L.B) * A;
					}
				}
				const double N = double(Block) * Block;
				const double MeanA = SumA / N;
				if (MeanA < 0.1 || MeanA > 0.9)
				{
					continue;
				}
				const FVector3d Naive = SumRGB / N;
				const FVector3d Expected = SumRGBA / FMath::Max(SumA, 1e-9);
				auto Luma = [](const FVector3d& InColor)
				{
					const FColor S = FLinearColor(float(InColor.X), float(InColor.Y), float(InColor.Z), 1.f).ToFColorSRGB();
					return 0.2126 * S.R + 0.7152 * S.G + 0.0722 * S.B;
				};
				Local.Add(float(Luma(Expected) - Luma(Naive)));
			}
			FScopeLock ScopeLock(&Lock);
			Darkening.Append(Local);
		});
		OutTexels = Darkening.Num();
		OutMean = 0.0;
		OutP95 = 0.0;
		if (!Darkening.IsEmpty())
		{
			for (const float D : Darkening)
			{
				OutMean += D;
			}
			OutMean /= Darkening.Num();
			Darkening.Sort();
			OutP95 = Darkening[FMath::Clamp(FMath::CeilToInt32(0.95 * Darkening.Num()) - 1, 0, Darkening.Num() - 1)];
		}
	}

	double Median(TArray<double> InValues)
	{
		if (InValues.IsEmpty())
		{
			return -1.0;
		}
		Algo::Sort(InValues);
		return (InValues.Num() % 2 == 1) ? InValues[InValues.Num() / 2] : 0.5 * (InValues[InValues.Num() / 2 - 1] + InValues[InValues.Num() / 2]);
	}

	/** Offline outputs of a white (bright) rotated layer over a half-transparent one on Face, at InSize, in InFormat, on the GPU. */
	bool GenerateBrightOutputs(UCharacterTattooBuilderConfig* InConfig, UTexture2D* InArt, int32 InSize, ECharacterTattooBuilderOutputFormat InFormat,
		FCharacterTattooBuilderSurfaceOutput& OutOutput, FText& OutError)
	{
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : InConfig->Surfaces)
		{
			ConfigSurface.OutputFormat = InFormat;
		}
		InConfig->Quality.CompositorBackend = ECharacterTattooBuilderBackend::GPU;
		FCharacterTattooBuilderOfflineRequest Request;
		Request.Config = InConfig;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FCharacterTattooBuilderLayer& Layer = Request.State.Layers.AddDefaulted_GetRef();
			Layer.Id = FGuid::NewGuid();
			Layer.Name = Index == 0 ? TEXT("Under") : TEXT("Bright");
			Layer.Kind = ECharacterTattooBuilderLayerKind::UV;
			Layer.Artwork = InArt;
			Layer.Opacity = Index == 0 ? 0.6f : 1.f;
			Layer.UV.Surface = FaceSurface;
			Layer.UV.Center = Index == 0 ? FVector2D(0.35, 0.4) : FVector2D(0.55, 0.55);
			Layer.UV.Size = Index == 0 ? FVector2D(0.3, 0.2) : FVector2D(0.4, 0.3);
			Layer.UV.RotationDegrees = Index == 0 ? -10.f : 30.f;
		}
		Request.Resolution = InSize;
		Request.CompositorBackend = ECharacterTattooBuilderBackend::GPU;
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		if (!UCharacterEditTattooBuilderTool::GenerateOutputsForState(Request, Outputs, OutError) || Outputs.IsEmpty() || !Outputs[0].Color || !Outputs[0].Alpha)
		{
			return false;
		}
		OutOutput = Outputs[0];
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderOutputCompactBindingTest, "CharacterCreationTools.TattooBuilder.Output.CompactBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderOutputCompactBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::AssemblyServicesTests;

	UMaterialInterface* FortFace = LoadObject<UMaterialInterface>(nullptr, FortFaceSkinPath);
	if (!TestNotNull(FString::Printf(TEXT("Fort skin face instance %s"), FortFaceSkinPath), FortFace))
	{
		return false;
	}
	const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor::Red));
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeFortBindingConfig());
	const FCharacterTattooBuilderMaterialBinding Binding = MakeFortBinding(nullptr, nullptr);
	for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
	{
		ConfigSurface.OutputFormat = ECharacterTattooBuilderOutputFormat::Compact8;
	}
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.ToolName = TEXT("TattooBuilderCompactBinding");
	Tool->Initialize(Params);
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	const TStrongObjectPtr<UMaterialInstanceDynamic> MID(UMaterialInstanceDynamic::Create(FortFace, GetTransientPackage()));
	Tool->SetSurfaceMaterials(FaceSurface, { MID.Get() }, Binding);
	FCharacterTattooBuilderUVPlacement Placement;
	Placement.Surface = FaceSurface;
	Placement.Center = FVector2D(0.5, 0.5);
	Placement.Size = FVector2D(0.2, 0.2);
	FText Error;
	TestTrue(FString::Printf(TEXT("Layer (%s)"), *Error.ToString()), Tool->AddUVLayer(Art.Get(), Placement, false, Error).IsValid());
	TestTrue(TEXT("WaitForIdle"), Tool->WaitForIdle(10.f));

	const TArray<FCharacterTattooBuilderSurfaceOutput> Outputs = Tool->GetOutputs();
	if (!TestTrue(TEXT("A Face output with content"), !Outputs.IsEmpty() && Outputs[0].bHasContent && Outputs[0].Color && Outputs[0].Alpha))
	{
		return false;
	}
	const bool bFallback = FApp::CanEverRender() && !(RHIIsTypedUAVStoreSupported(PF_G8) && RHIIsTypedUAVStoreSupported(PF_R8G8B8A8));
	if (!bFallback)
	{
		TestTrue(TEXT("The colour map is the Compact8 colour RT (R8G8B8A8 sRGB, no UAV)"), Outputs[0].Color->OverrideFormat == PF_R8G8B8A8 && Outputs[0].Color->IsSRGB()
			&& !Outputs[0].Color->bCanCreateUAV);
		TestTrue(TEXT("The coverage map is the Compact8 R8 RT (UAV)"), Outputs[0].Alpha->RenderTargetFormat == RTF_R8 && Outputs[0].Alpha->bCanCreateUAV);
	}
	TestTrue(FString::Printf(TEXT("'%s' (sRGB colour sampler) is the colour RT"), *ColorParameter.ToString()), GetTexture(MID.Get(), ColorParameter) == Outputs[0].Color);
	TestTrue(FString::Printf(TEXT("'%s' (Masks sampler, Tat 1 = R) is the coverage RT"), *AlphaParameter.ToString()), GetTexture(MID.Get(), AlphaParameter) == Outputs[0].Alpha);
	TestEqual(TEXT("Tat 1 active"), GetScalar(MID.Get(), TEXT("Tat 1")), 1.f);
	for (const TCHAR* Name : { TEXT("Tat 2"), TEXT("Tat 3") })
	{
		// The R8 coverage map carries coverage in R only: Regions 1's G/B (Tat 2/3) must stay off.
		TestEqual(FString::Printf(TEXT("%s off (R8 coverage has no G/B)"), Name), GetScalar(MID.Get(), Name), 0.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderAssemblyGpuSaveTest, "CharacterCreationTools.TattooBuilder.Assembly.GpuSave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderAssemblyGpuSaveTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::AssemblyServicesTests;

	const ICharacterTattooBuilderEditorServices* Services = ICharacterTattooBuilderEditorServices::Get();
	if (!TestNotNull(TEXT("The editor services are registered"), Services))
	{
		return false;
	}
	FText Error;
	FSavedOutputTextures NoTextures;
	TestFalse(TEXT("No source"), Services->SaveOutputTextures(MakePairSaveRequest(nullptr, nullptr, TEXT("T_C"), TEXT("T_A")), NoTextures, Error));
	TestEqual(TEXT("No source text"), Error.ToString(), FString(TEXT("There is no tattoo render target to save.")));
	if (!FApp::CanEverRender() || !UE::CharacterEditTools::Shaders::IsTattooOutputShadersAvailable())
	{
		AddInfo(TEXT("GPU rendering or the tattoo output shaders are unavailable; skipping the GPU-save assertions."));
		return true;
	}

	constexpr int32 Size = 4096;
	constexpr int32 Rings = 16;
	constexpr int32 Runs = 3;
	const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor::White));
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> CompactConfig(MakeFortBindingConfig());
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> FloatConfig(MakeFortBindingConfig());
	FCharacterTattooBuilderSurfaceOutput Compact;
	FCharacterTattooBuilderSurfaceOutput Float;
	if (!TestTrue(FString::Printf(TEXT("4K Compact8 and Float16 outputs (%s)"), *Error.ToString()),
		GenerateBrightOutputs(CompactConfig.Get(), Art.Get(), Size, ECharacterTattooBuilderOutputFormat::Compact8, Compact, Error)
		&& GenerateBrightOutputs(FloatConfig.Get(), Art.Get(), Size, ECharacterTattooBuilderOutputFormat::Float16, Float, Error)))
	{
		return false;
	}
	const TStrongObjectPtr<UTextureRenderTarget2D> RootCompactColor(Compact.Color.Get());
	const TStrongObjectPtr<UTextureRenderTarget2D> RootCompactAlpha(Compact.Alpha.Get());
	const TStrongObjectPtr<UTextureRenderTarget2D> RootFloatColor(Float.Color.Get());
	const TStrongObjectPtr<UTextureRenderTarget2D> RootFloatAlpha(Float.Alpha.Get());
	TestTrue(TEXT("The Compact8 bake colour map is R8G8B8A8 sRGB"), Compact.Color->OverrideFormat == PF_R8G8B8A8 && Compact.Color->IsSRGB());

	const TStrongObjectPtr<UPackage> Outer(NewObject<UPackage>(nullptr, *FString::Printf(TEXT("/Temp/TattooAssemblyGpuSave_%s"), *FGuid::NewGuid().ToString()), RF_Transient));
	// The Assembly save (Compact8 colour map, one GPU dilate + encode, one 4 B/texel readback) and the float path (2 readbacks + CPU convert).
	TArray<double> GpuMs;
	TArray<double> FloatMs;
	TStrongObjectPtr<UTexture2D> Color;
	TStrongObjectPtr<UTexture2D> Alpha;
	TStrongObjectPtr<UTexture2D> FloatColor;
	TStrongObjectPtr<UTexture2D> FloatAlpha;
	for (int32 Run = 0; Run < Runs; ++Run)
	{
		FOutputSaveRequest SaveRequest = MakePairSaveRequest(Compact.Color, Outer.Get(), TEXT("T_Test_Tattoo_Face_Color"), TEXT("T_Test_Tattoo_Face_Alpha"));
		SaveRequest.DilateRings = Rings;
		FSavedOutputTextures Saved;
		double Start = FPlatformTime::Seconds();
		const bool bSaved = Services->SaveOutputTextures(SaveRequest, Saved, Error);
		GpuMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
		UTexture2D* RunColor = Saved.Color;
		UTexture2D* RunAlpha = Saved.Alpha;
		if (!TestTrue(FString::Printf(TEXT("GPU save %d (%s)"), Run, *Error.ToString()), bSaved && RunColor && RunAlpha))
		{
			return false;
		}
		Start = FPlatformTime::Seconds();
		UTexture2D* RunFloatColor = FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeColorSaveRequest(Float.Color, Outer.Get(), TEXT("T_Test_Tattoo_Face_Color_Float")), Error);
		if (!TestNotNull(FString::Printf(TEXT("Float colour save %d (%s)"), Run, *Error.ToString()), RunFloatColor))
		{
			return false;
		}
		UTexture2D* RunFloatAlpha = FCharacterTattooBuilderEditorServices::SaveOutputTexture(MakeAlphaSaveRequest(Float.Alpha, Outer.Get(), TEXT("T_Test_Tattoo_Face_Alpha_Float")), Error);
		if (!TestNotNull(FString::Printf(TEXT("Float alpha save %d (%s)"), Run, *Error.ToString()), RunFloatAlpha))
		{
			return false;
		}
		FloatMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
		if (Run == 0)
		{
			Color.Reset(RunColor);
			Alpha.Reset(RunAlpha);
			FloatColor.Reset(RunFloatColor);
			FloatAlpha.Reset(RunFloatAlpha);
		}
	}
	if (!TestTrue(TEXT("Float path saved"), FloatColor.IsValid() && FloatAlpha.IsValid()))
	{
		return false;
	}
	// The dilation's share: the same save without it.
	TArray<double> NoDilationMs;
	for (int32 Run = 0; Run < Runs; ++Run)
	{
		FSavedOutputTextures Saved;
		const double Start = FPlatformTime::Seconds();
		const bool bSaved = Services->SaveOutputTextures(MakePairSaveRequest(Compact.Color, Outer.Get(), TEXT("T_Test_Tattoo_Face_Color_NoDilation"), TEXT("T_Test_Tattoo_Face_Alpha_NoDilation")),
			Saved, Error);
		if (!TestTrue(FString::Printf(TEXT("No-dilation save %d (%s)"), Run, *Error.ToString()), bSaved && Saved.Color && Saved.Alpha))
		{
			return false;
		}
		NoDilationMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
	}
	AddInfo(FString::Printf(TEXT("Save per %d surface without dilation: %.1f ms (median of %d)"), Size, Median(NoDilationMs), Runs));
	const double GpuMedian = Median(GpuMs);
	const double FloatMedian = Median(FloatMs);
	AddInfo(FString::Printf(TEXT("Save per %d surface: GPU path %.1f ms (median of %d: %.1f %.1f %.1f), float path %.1f ms (%.1f %.1f %.1f); CPU readback 4 vs 16 B/texel"),
		Size, GpuMedian, Runs, GpuMs[0], GpuMs[1], GpuMs[2], FloatMedian, FloatMs[0], FloatMs[1], FloatMs[2]));
	if (GpuMedian > 50.0)
	{
		AddWarning(FString::Printf(TEXT("GPU save %.1f ms per 4K surface is above the 50 ms target"), GpuMedian));
	}

	// Settings: as SaveOutputTexture.
	TestEqual(TEXT("Colour name"), Color->GetName(), FString(TEXT("T_Test_Tattoo_Face_Color")));
	TestTrue(TEXT("Colour: TSF_BGRA8 source, sRGB, TC_Default"), Color->GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_BGRA8 && Color->SRGB && Color->CompressionSettings == TC_Default && !Color->GetPartial<FTextureBuildData>().CompressionNoAlpha);
	TestTrue(TEXT("Alpha: TSF_G8 source, linear, TC_Grayscale"), Alpha->GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_G8 && !Alpha->SRGB && Alpha->CompressionSettings == TC_Grayscale);
	for (const UTexture2D* Texture : { Color.Get(), Alpha.Get() })
	{
		TestTrue(TEXT("Character LOD group, mips from the group, clamp, outer, public"), Texture->LODGroup == TEXTUREGROUP_Character && Texture->GetPartial<FTextureBuildData>().MipGenSettings == TMGS_FromTextureGroup
			&& Texture->AddressX == TA_Clamp && Texture->AddressY == TA_Clamp && Texture->GetOuter() == Outer.Get() && Texture->HasAnyFlags(RF_Public));
		TestTrue(TEXT("Source size, one mip"), Texture->GetPartial<FTextureBuildData>().Source.GetSizeX() == Size && Texture->GetPartial<FTextureBuildData>().Source.GetSizeY() == Size && Texture->GetPartial<FTextureBuildData>().Source.GetNumMips() == 1);
	}

	TArray64<uint8> Bytes;
	TArray64<uint8> AlphaBytes;
	TArray64<uint8> FloatBytes;
	TArray64<uint8> FloatAlphaBytes;
	if (!TestTrue(TEXT("Source data"), Color->GetPartial<FTextureBuildData>().Source.GetMipData(Bytes, 0) && Alpha->GetPartial<FTextureBuildData>().Source.GetMipData(AlphaBytes, 0) && FloatColor->GetPartial<FTextureBuildData>().Source.GetMipData(FloatBytes, 0)
		&& FloatAlpha->GetPartial<FTextureBuildData>().Source.GetMipData(FloatAlphaBytes, 0) && Bytes.Num() == int64(Size) * Size * 4 && FloatBytes.Num() == Bytes.Num()
		&& AlphaBytes.Num() == int64(Size) * Size && FloatAlphaBytes.Num() == AlphaBytes.Num()))
	{
		return false;
	}
	int32 MaxCovered[4] = { 0, 0, 0, 0 };
	int32 MaxAlphaToA = 0;
	int32 MaxAlphaToFloat = 0;
	int64 Covered = 0;
	int64 Dilated = 0;
	for (int64 Index = 0; Index < int64(Size) * Size; ++Index)
	{
		MaxAlphaToA = FMath::Max(MaxAlphaToA, FMath::Abs(int32(AlphaBytes[Index]) - int32(Bytes[Index * 4 + 3])));
		MaxAlphaToFloat = FMath::Max(MaxAlphaToFloat, FMath::Abs(int32(AlphaBytes[Index]) - int32(FloatAlphaBytes[Index])));
		if (FloatBytes[Index * 4 + 3] > 0)
		{
			++Covered;
			for (int32 Channel = 0; Channel < 4; ++Channel)
			{
				MaxCovered[Channel] = FMath::Max(MaxCovered[Channel], FMath::Abs(int32(Bytes[Index * 4 + Channel]) - int32(FloatBytes[Index * 4 + Channel])));
			}
		}
		else if (Bytes[Index * 4 + 3] == 0 && (Bytes[Index * 4] | Bytes[Index * 4 + 1] | Bytes[Index * 4 + 2]) != 0)
		{
			++Dilated;
		}
	}
	AddInfo(FString::Printf(TEXT("GPU vs float path: covered texels %lld, max diff B %d G %d R %d A %d; alpha G8 vs colour A max %d, vs float alpha max %d; %lld uncovered texels got dilated colour"),
		Covered, MaxCovered[0], MaxCovered[1], MaxCovered[2], MaxCovered[3], MaxAlphaToA, MaxAlphaToFloat, Dilated));
	TestTrue(TEXT("The bake has covered and uncovered texels"), Covered > 0 && Covered < int64(Size) * Size);
	TestEqual(TEXT("Alpha G8 bytes == the colour source's A bytes"), MaxAlphaToA, 0);
	TestTrue(FString::Printf(TEXT("Alpha G8 within 1 of the float path (%d)"), MaxAlphaToFloat), MaxAlphaToFloat <= 1);
	for (int32 Channel = 0; Channel < 4; ++Channel)
	{
		TestTrue(FString::Printf(TEXT("Covered texels: channel %d within 1 LSB of the float path (%d)"), Channel, MaxCovered[Channel]), MaxCovered[Channel] <= 1);
	}
	TestTrue(TEXT("The dilation filled uncovered texels near the artwork"), Dilated > 0);

	// Mip fringe on the bright artwork: the float path's black under zero coverage darkens the edges; the dilated source does not.
	FString Fringe;
	double GpuMip4Mean = 0.0;
	for (const int32 Mip : { 1, 2, 3, 4 })
	{
		double FloatMean = 0.0, FloatP95 = 0.0, GpuMean = 0.0, GpuP95 = 0.0;
		int64 FloatTexels = 0, GpuTexels = 0;
		MeasureFringe(FloatBytes.GetData(), Size, Size, Mip, FloatMean, FloatP95, FloatTexels);
		MeasureFringe(Bytes.GetData(), Size, Size, Mip, GpuMean, GpuP95, GpuTexels);
		Fringe += FString::Printf(TEXT(" mip%d: float path mean %.2f p95 %.2f / GPU path mean %.2f p95 %.2f (%lld texels);"), Mip, FloatMean, FloatP95, GpuMean, GpuP95, GpuTexels);
		if (Mip == 4)
		{
			GpuMip4Mean = GpuMean;
			TestTrue(TEXT("Mip 4 has edge texels to measure"), GpuTexels > 0);
		}
	}
	AddInfo(FString::Printf(TEXT("Dark fringe (sRGB steps):%s"), *Fringe));
	TestTrue(FString::Printf(TEXT("Mip 4 dark fringe <= 0.5 sRGB steps mean (%.2f)"), GpuMip4Mean), GpuMip4Mean <= 0.5);

	FString Csv = TEXT("path,size,run,save_ms,cpu_readback_bytes_per_texel,readbacks\n");
	for (int32 Run = 0; Run < Runs; ++Run)
	{
		Csv += FString::Printf(TEXT("gpu_compact8,%d,%d,%.2f,4,1\n"), Size, Run, GpuMs[Run]);
		Csv += FString::Printf(TEXT("float16_cpu,%d,%d,%.2f,16,2\n"), Size, Run, FloatMs[Run]);
		Csv += FString::Printf(TEXT("gpu_compact8_no_dilation,%d,%d,%.2f,4,1\n"), Size, Run, NoDilationMs[Run]);
	}
	Csv += FString::Printf(TEXT("fringe,%d,,%s\n"), Size, *Fringe.Replace(TEXT(","), TEXT(" ")));
	TestTrue(TEXT("The assembly benchmark CSV is written"), FFileHelper::SaveStringToFile(Csv, *(GetArtifactDir() / TEXT("assembly_save.csv"))));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
