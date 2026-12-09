// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && WITH_OCIO

#include "RenderCooker/TextureBuildData.h"
#include "TextureImportData.h"
#include "Engine/VolumeTexture.h"
#include "InterchangeAssetImportData.h"
#include "InterchangeVolumeTextureNode.h"
#include "Texture/InterchangeOCIOLUTTranslator.h"
#include "InterchangeManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"

namespace UE::Interchange::Private
{
	namespace
	{
		FString MakeCube(int32 Size, float Offset = 0.0f, float Scale = 1.0f)
		{
			FString Text = FString::Printf(TEXT("TITLE \"Generated Interchange test\"\nLUT_3D_SIZE %d\n"), Size);
			for (int32 Blue = 0; Blue < Size; ++Blue)
			{
				for (int32 Green = 0; Green < Size; ++Green)
				{
					for (int32 Red = 0; Red < Size; ++Red)
					{
						Text += FString::Printf(TEXT("%.9g %.9g %.9g\n"), Offset + Scale * Red, Offset + Scale * Green, Offset + Scale * Blue);
					}
				}
			}
			return Text;
		}

		bool ReadFirstSourceTexel(UVolumeTexture* LUT, FLinearColor& OutColor)
		{
			if (!LUT || LUT->GetPartial<FTextureBuildData>().Source.GetFormat() != TSF_RGBA32F)
			{
				return false;
			}
			FTextureSource::FMipLock Mip(FTextureSource::ELockState::ReadOnly, &LUT->GetPartial<FTextureBuildData>().Source, 0);
			if (!Mip.IsValid() || Mip.Image.AsRGBA32F().IsEmpty())
			{
				return false;
			}
			OutColor = Mip.Image.AsRGBA32F()[0];
			return true;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FInterchangeOCIOLUTImportTest,
		"Interchange.Import.OCIOLUT.FrameworkRoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FInterchangeOCIOLUTImportTest::RunTest(const FString& Parameters)
	{
		const FString UniqueName = TEXT("OCIOLUT_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString TestDirectory = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("InterchangeOCIOLUTTests"));
		const FString SourceFilename = FPaths::Combine(TestDirectory, UniqueName + TEXT("_\u65e5\u672c.cube"));
		IFileManager::Get().MakeDirectory(*TestDirectory, true);

		auto Write = [this, &SourceFilename](const FString& Text)
		{
			return TestTrue(TEXT("Write generated .cube fixture"), FFileHelper::SaveStringToFile(Text, *SourceFilename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		};

		Write(MakeCube(2, -0.25f, 0.75f));
		{
			FScopedSourceData DeferredSourceData(SourceFilename);
			UInterchangeOCIOLUTTranslator* DeferredTranslator = NewObject<UInterchangeOCIOLUTTranslator>();
			DeferredTranslator->SourceData = DeferredSourceData.GetSourceData();
			DeferredTranslator->SetResultsContainer(NewObject<UInterchangeResultsContainer>());
			UInterchangeBaseNodeContainer* DeferredContainer = NewObject<UInterchangeBaseNodeContainer>();
			TestTrue(TEXT("Translator inspects a valid header"), DeferredTranslator->Translate(*DeferredContainer));
			TArray<UInterchangeVolumeTextureNode*> DeferredNodes;
			DeferredContainer->GetNodesOfType<UInterchangeVolumeTextureNode>(DeferredNodes);
			if (TestEqual(TEXT("Translation creates one LUT volume node"), DeferredNodes.Num(), 1))
			{
				int32 SourceGridSize = 0;
				bool bIsLookupTable = false;
				TestTrue(TEXT("Translated node marks lookup table data"), DeferredNodes[0]->GetIsLookupTable(bIsLookupTable) && bIsLookupTable);
				TestTrue(TEXT("Translated node exposes source grid size"), DeferredNodes[0]->GetLookupTableGridSize(SourceGridSize));
				TestEqual(TEXT("Translated source grid size"), SourceGridSize, 2);
			}
			Write(MakeCube(2, 123.0f, 1.0f));
			TOptional<FString> AlternatePath;
			TOptional<FImportSlicedImage> DeferredPayload = DeferredTranslator->GetSlicedTexturePayloadData(FString(), AlternatePath);
			TestTrue(TEXT("Payload is read after translation"), DeferredPayload.IsSet());
			if (DeferredPayload.IsSet())
			{
				const FLinearColor* DeferredColors = reinterpret_cast<const FLinearColor*>(DeferredPayload->RawData.GetData());
				TestEqual(TEXT("Payload uses samples read at payload retrieval, not translation"), DeferredColors[0].R, 123.0f);
			}
			Write(MakeCube(3));
			TestFalse(TEXT("Changed grid size requires refreshed metadata"), DeferredTranslator->GetSlicedTexturePayloadData(FString(), AlternatePath).IsSet());
		}
		Write(MakeCube(2, -0.25f, 0.75f));
		FImportAssetParameters ImportParameters;
		ImportParameters.bIsAutomated = true;
		ImportParameters.DestinationName = UniqueName;
		TArray<UObject*> ImportedObjects;
		auto HasStructuredError = [](const UE::Interchange::FAssetImportResultRef& ImportResult, FStringView ExpectedText)
		{
			for (const UInterchangeResult* Result : ImportResult->GetResults()->GetResults())
			{
				if (Result && Result->GetResultType() == EInterchangeResultType::Error && Result->GetText().ToString().Contains(ExpectedText))
				{
					return true;
				}
			}
			return false;
		};
		{
			FScopedSourceData SourceData(SourceFilename);
			TestTrue(TEXT("OCIO .cube imports through Interchange"), UInterchangeManager::GetInterchangeManager().ImportAsset(TEXT("/Game/Automation/InterchangeOCIOLUT"), SourceData.GetSourceData(), ImportParameters, ImportedObjects));
		}

		UVolumeTexture* LUT = ImportedObjects.Num() == 1 ? Cast<UVolumeTexture>(ImportedObjects[0]) : nullptr;
		TestNotNull(TEXT("Import creates the standard volume texture"), LUT);
		if (!LUT)
		{
			IFileManager::Get().Delete(*SourceFilename, false, true);
			return false;
		}
		TestTrue(TEXT("No custom asset subclass is required"), LUT->GetClass() == UVolumeTexture::StaticClass());
		TestNotNull(TEXT("Standard Interchange reimport data is stored"), Cast<UInterchangeAssetImportData>(LUT->GetPartial<FTextureImportData>().AssetImportData));
		TestEqual(TEXT("Source X dimension"), int32(LUT->GetPartial<FTextureBuildData>().Source.GetSizeX()), 2);
		TestEqual(TEXT("Source Y dimension"), int32(LUT->GetPartial<FTextureBuildData>().Source.GetSizeY()), 2);
		TestEqual(TEXT("Source Z dimension"), LUT->GetPartial<FTextureBuildData>().Source.GetNumSlices(), 2);
		TestEqual(TEXT("Full float source format"), LUT->GetPartial<FTextureBuildData>().Source.GetFormat(), TSF_RGBA32F);
		FLinearColor FirstTexel;
		TestTrue(TEXT("Source payload is readable"), ReadFirstSourceTexel(LUT, FirstTexel));
		TestEqual(TEXT("Negative source RGB is preserved"), FirstTexel.R, -0.25f);
		TestEqual(TEXT("Source alpha is one"), FirstTexel.A, 1.0f);
		TestEqual(TEXT("In-range data defaults to half runtime precision"), LUT->CompressionSettings, TC_HDR);
		TestFalse(TEXT("sRGB conversion is disabled"), LUT->SRGB);
		TestEqual(TEXT("No source color conversion"), LUT->GetPartial<FTextureBuildData>().SourceColorSettings.ColorSpace, ETextureColorSpace::TCS_None);
		TestEqual(TEXT("No generated mips"), LUT->GetPartial<FTextureBuildData>().MipGenSettings, TMGS_NoMipmaps);
		TestEqual(TEXT("Nearest source filtering"), LUT->Filter, TF_Nearest);
		TestEqual(TEXT("Clamp addressing"), LUT->AddressMode, TA_Clamp);
		TestTrue(TEXT("LUT never streams"), LUT->NeverStream);
		TestEqual(TEXT("LUT texture group"), LUT->LODGroup, TEXTUREGROUP_ColorLookupTable);
		TestEqual(TEXT("No size reduction"), LUT->GetPartial<FTextureBuildData>().MaxTextureSize, 0);

		UVolumeTexture* OriginalPointer = LUT;
		FProperty* CompressionProperty = FindFProperty<FProperty>(UVolumeTexture::StaticClass(), GET_MEMBER_NAME_CHECKED(UTexture, CompressionSettings));
		TestNotNull(TEXT("Precision property is reflected"), CompressionProperty);
		FPropertyChangedEvent CompressionChangedEvent(CompressionProperty);
		LUT->PreEditChange(CompressionProperty);
		LUT->CompressionSettings = TC_HDR_F32;
		LUT->PostEditChangeProperty(CompressionChangedEvent);
		// Reimport must restore data-preserving settings even when ordinary texture controls were edited.
		// Complete the previous build before changing properties that its completion code may inspect.
		LUT->PreEditChange(nullptr);
		LUT->SRGB = true;
		LUT->GetPartial<FTextureBuildData>().SourceColorSettings.ColorSpace = ETextureColorSpace::TCS_sRGB;
		LUT->GetPartial<FTextureBuildData>().AdjustBrightness = 0.5f;
		LUT->GetPartial<FTextureBuildData>().bFlipGreenChannel = true;
		LUT->GetPartial<FTextureBuildData>().MaxTextureSize = 2;
		LUT->Downscale = FPerPlatformFloat(2.0f);
		LUT->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_FromTextureGroup;
		LUT->AddressMode = TA_Wrap;
		LUT->NeverStream = false;
		LUT->PostEditChange();
		Write(MakeCube(3, 0.125f, 0.25f));
		TArray<UObject*> ReimportedObjects;
		TestTrue(TEXT("Changed values and dimensions reimport"), UInterchangeManager::GetInterchangeManager().ReimportAsset(LUT, ImportParameters, ReimportedObjects));
		TestTrue(TEXT("Reimport preserves object identity and references"), ReimportedObjects.Contains(OriginalPointer));
		TestEqual(TEXT("Reimport preserves artist-selected full precision"), LUT->CompressionSettings, TC_HDR_F32);
		TestFalse(TEXT("Reimport disables sRGB"), LUT->SRGB);
		TestEqual(TEXT("Reimport disables color conversion"), LUT->GetPartial<FTextureBuildData>().SourceColorSettings.ColorSpace, ETextureColorSpace::TCS_None);
		TestEqual(TEXT("Reimport resets brightness adjustment"), LUT->GetPartial<FTextureBuildData>().AdjustBrightness, 1.0f);
		TestFalse(TEXT("Reimport disables green-channel inversion"), LUT->GetPartial<FTextureBuildData>().bFlipGreenChannel);
		TestEqual(TEXT("Reimport removes size cap"), LUT->GetPartial<FTextureBuildData>().MaxTextureSize, 0);
		TestEqual(TEXT("Reimport removes downscale"), LUT->Downscale.Default, 1.0f);
		TestEqual(TEXT("Reimport disables mip generation"), LUT->GetPartial<FTextureBuildData>().MipGenSettings, TMGS_NoMipmaps);
		TestEqual(TEXT("Reimport restores clamp addressing"), LUT->AddressMode, TA_Clamp);
		TestTrue(TEXT("Reimport disables streaming"), LUT->NeverStream);
		TestEqual(TEXT("Reimport updates X dimension"), int32(LUT->GetPartial<FTextureBuildData>().Source.GetSizeX()), 3);
		TestEqual(TEXT("Reimport updates Y dimension"), int32(LUT->GetPartial<FTextureBuildData>().Source.GetSizeY()), 3);
		TestEqual(TEXT("Reimport updates Z dimension"), LUT->GetPartial<FTextureBuildData>().Source.GetNumSlices(), 3);
		ReadFirstSourceTexel(LUT, FirstTexel);
		TestEqual(TEXT("Reimport replaces source values"), FirstTexel.R, 0.125f);

		// A reimport which cannot be represented at the selected runtime precision must
		// stop before the factory replaces source data.
		LUT->PreEditChange(CompressionProperty);
		LUT->CompressionSettings = TC_HDR;
		LUT->PostEditChangeProperty(CompressionChangedEvent);
		LUT->BlockOnAnyAsyncBuild();
		TestEqual(TEXT("In-range asset can return to half precision"), LUT->CompressionSettings, TC_HDR);
		const FGuid SourceIdBeforeOverflow = LUT->GetPartial<FTextureBuildData>().Source.GetId();
		const FLinearColor TexelBeforeOverflow = FirstTexel;
		Write(MakeCube(2, 0.0f, 70000.0f));
		ImportParameters.ReimportAsset = LUT;
		FScopedSourceData OverflowSourceData(SourceFilename);
		UE::Interchange::FAssetImportResultRef OverflowResult = UInterchangeManager::GetInterchangeManager().ImportAssetWithResult(FString(), OverflowSourceData.GetSourceData(), ImportParameters);
		ReimportedObjects = OverflowResult->GetImportedObjects();
		TestTrue(TEXT("Half precision rejection reports its structured error"), HasStructuredError(OverflowResult, TEXT("exceeds the largest finite half value")));
		TestTrue(TEXT("Half precision reimport produces no imported object"), ReimportedObjects.IsEmpty());
		TestEqual(TEXT("Overflow rejection keeps source identity"), LUT->GetPartial<FTextureBuildData>().Source.GetId(), SourceIdBeforeOverflow);
		ReadFirstSourceTexel(LUT, FirstTexel);
		TestEqual(TEXT("Overflow rejection keeps source values"), FirstTexel, TexelBeforeOverflow);

		const FGuid SourceIdBeforeFailure = LUT->GetPartial<FTextureBuildData>().Source.GetId();
		const int64 SourceSizeBeforeFailure = LUT->GetPartial<FTextureBuildData>().Source.CalcMipSize(0);
		const FLinearColor TexelBeforeFailure = FirstTexel;
		Write(TEXT("LUT_3D_SIZE 3\n0 0 0\n"));
		FScopedSourceData MalformedSourceData(SourceFilename);
		UE::Interchange::FAssetImportResultRef MalformedResult = UInterchangeManager::GetInterchangeManager().ImportAssetWithResult(FString(), MalformedSourceData.GetSourceData(), ImportParameters);
		ReimportedObjects = MalformedResult->GetImportedObjects();
		TestTrue(TEXT("Malformed reimport reports its structured OCIO error"), HasStructuredError(MalformedResult, TEXT("OpenColorIO could not read")));
		TestTrue(TEXT("Malformed reimport produces no imported object"), ReimportedObjects.IsEmpty());
		TestEqual(TEXT("Failed import keeps source identity"), LUT->GetPartial<FTextureBuildData>().Source.GetId(), SourceIdBeforeFailure);
		TestEqual(TEXT("Failed import keeps source byte size"), LUT->GetPartial<FTextureBuildData>().Source.CalcMipSize(0), SourceSizeBeforeFailure);
		ReadFirstSourceTexel(LUT, FirstTexel);
		TestEqual(TEXT("Failed import keeps previous values"), FirstTexel, TexelBeforeFailure);

		const FString FullName = UniqueName + TEXT("_Full");
		const FString FullFilename = FPaths::Combine(TestDirectory, FullName + TEXT(".cube"));
		TestTrue(TEXT("Write out-of-half fixture"), FFileHelper::SaveStringToFile(MakeCube(2, 0.0f, 70000.0f), *FullFilename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		ImportedObjects.Reset();
		FImportAssetParameters FullImportParameters;
		FullImportParameters.bIsAutomated = true;
		FullImportParameters.DestinationName = FullName;
		{
			FScopedSourceData SourceData(FullFilename);
			TestTrue(TEXT("Finite values beyond half range import"), UInterchangeManager::GetInterchangeManager().ImportAsset(TEXT("/Game/Automation/InterchangeOCIOLUT"), SourceData.GetSourceData(), FullImportParameters, ImportedObjects));
		}
		UVolumeTexture* FullLUT = ImportedObjects.Num() == 1 ? Cast<UVolumeTexture>(ImportedObjects[0]) : nullptr;
		TestNotNull(TEXT("Out-of-half import creates volume texture"), FullLUT);
		if (FullLUT)
		{
			TestEqual(TEXT("Fresh out-of-half import selects full precision"), FullLUT->CompressionSettings, TC_HDR_F32);
			ReadFirstSourceTexel(FullLUT, FirstTexel);
			{
				FTextureSource::FMipLock Mip(FTextureSource::ELockState::ReadOnly, &FullLUT->GetPartial<FTextureBuildData>().Source, 0);
				TestTrue(TEXT("Out-of-half source remains finite and exact"), Mip.IsValid() && Mip.Image.AsRGBA32F()[1].R == 70000.0f);
			}
		}

		IFileManager::Get().Delete(*SourceFilename, false, true);
		IFileManager::Get().Delete(*FullFilename, false, true);
		LUT->BlockOnAnyAsyncBuild();
		LUT->ClearFlags(RF_Public | RF_Standalone);
		LUT->MarkAsGarbage();
		if (FullLUT)
		{
			FullLUT->BlockOnAnyAsyncBuild();
			FullLUT->ClearFlags(RF_Public | RF_Standalone);
			FullLUT->MarkAsGarbage();
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FInterchangeOCIOLUTCubeContractTest,
		"Interchange.Import.OCIOLUT.CubeContract",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FInterchangeOCIOLUTCubeContractTest::RunTest(const FString& Parameters)
	{
		const FString Filename = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("CubeContract_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".cube"));
		FScopedSourceData SourceData(Filename);
		UInterchangeOCIOLUTTranslator* Translator = NewObject<UInterchangeOCIOLUTTranslator>();
		Translator->SourceData = SourceData.GetSourceData();
		Translator->SetResultsContainer(NewObject<UInterchangeResultsContainer>());
		const TArray<FString> Formats = Translator->GetSupportedFormats();
		TestEqual(TEXT("Only one source format is advertised"), Formats.Num(), 1);
		TestTrue(TEXT("The source format is cube"), Formats.Num() == 1 && Formats[0].StartsWith(TEXT("cube;")));
		TestNull(TEXT("The fixed contract needs no translator settings"), Translator->GetSettings());

		const auto CheckSource = [this, &Filename, Translator](const FString& Text, bool bExpectedTranslation, bool bExpectedPayload)
		{
			if (!TestTrue(TEXT("Write cube contract fixture"), FFileHelper::SaveStringToFile(Text, *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))
			{
				return;
			}
			UInterchangeBaseNodeContainer* Container = NewObject<UInterchangeBaseNodeContainer>();
			TestEqual(TEXT("Translation inspects the header only"), Translator->Translate(*Container), bExpectedTranslation);
			TArray<UInterchangeVolumeTextureNode*> Nodes;
			Container->GetNodesOfType<UInterchangeVolumeTextureNode>(Nodes);
			TestEqual(TEXT("Accepted headers create nodes"), Nodes.Num(), bExpectedTranslation ? 1 : 0);
			TOptional<FString> AlternatePath;
			TestEqual(TEXT("Payload retrieval enforces the full cube contract"), Translator->GetSlicedTexturePayloadData(FString(), AlternatePath).IsSet(), bExpectedPayload);
		};

		CheckSource(MakeCube(2), true, true);
		CheckSource(TEXT("DOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n") + MakeCube(2), true, true);
		CheckSource(TEXT("DOMAIN_MIN 0 0 0\nDOMAIN_MAX 2 2 2\n") + MakeCube(2), true, false);
		CheckSource(TEXT("DOMAIN_MIN -1 -1 -1\nDOMAIN_MAX 1 1 1\n") + MakeCube(2), true, false);
		CheckSource(TEXT("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n"), false, false);
		// Resolve's combined 1D + 3D variant is outside the standalone 3D contract.
		CheckSource(TEXT("LUT_1D_SIZE 2\nLUT_3D_SIZE 2\n0 0 0\n1 1 1\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n"), true, false);
		CheckSource(TEXT("LUT_3D_SIZE 2\n"), true, false);
		CheckSource(TEXT("LUT_3D_SIZE 130\n"), false, false);
		CheckSource(MakeCube(3, -0.25f, 0.75f), true, true);

		IFileManager::Get().Delete(*Filename, false, true);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && WITH_OCIO

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"

namespace UE::Interchange::Private::InterchangeOCIOLUTTranslator
{
	bool HasCube3DHeader(FArchive& Reader);
	bool ReadCube3DHeader(FArchive& Reader, int32& OutGridSize);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangeCubeHeaderTest, "Interchange.Import.Texture.CubeHeader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FInterchangeCubeHeaderTest::RunTest(const FString& Parameters)
{
	auto Probe = [](const FString& Text)
	{
		const FTCHARToUTF8 Bytes(*Text);
		FMemoryReaderView Reader(FMemoryView(Bytes.Get(), Bytes.Length()));
		return UE::Interchange::Private::InterchangeOCIOLUTTranslator::HasCube3DHeader(Reader);
	};

	TestFalse(TEXT("Empty input"), Probe(TEXT("")));
	TestTrue(TEXT("Case, whitespace and CRLF"), Probe(TEXT("# Comment\r\n \tluT_3d_size 2\r\n")));
	TestTrue(TEXT("CR-only lines"), Probe(TEXT("# Comment\rTITLE \"Example\"\rLUT_3D_SIZE 2\r")));
	TestTrue(TEXT("Final line without newline"), Probe(TEXT("LUT_3D_SIZE 2")));
	TestTrue(TEXT("Optional headers"), Probe(TEXT("TITLE \"Example\"\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\nLUT_3D_INPUT_RANGE 0 1\nLUT_3D_SIZE 2\n")));
	TestTrue(TEXT("Shaper structure is left to OCIO"), Probe(TEXT("LUT_1D_SIZE 2\nLUT_1D_INPUT_RANGE 0 1\nLUT_3D_SIZE 2\n")));
	TestTrue(TEXT("Long comment"), Probe(TEXT("#") + FString::ChrN(20000, TEXT('x')) + TEXT("\nLUT_3D_SIZE 2\n")));
	TestTrue(TEXT("Long title"), Probe(TEXT("TITLE \"") + FString::ChrN(20000, TEXT('x')) + TEXT("\"\nLUT_3D_SIZE 2\n")));
	TestTrue(TEXT("Long blank prefix"), Probe(FString::ChrN(5000, TEXT('\n')) + TEXT("LUT_3D_SIZE 2")));
	TestFalse(TEXT("Tag inside comment"), Probe(TEXT("# LUT_3D_SIZE 2\n")));
	TestFalse(TEXT("Tag inside title"), Probe(TEXT("TITLE \"LUT_3D_SIZE 2\"\n")));
	TestFalse(TEXT("Only a 1D LUT"), Probe(TEXT("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n")));
	TestFalse(TEXT("Do not search past sample data"), Probe(TEXT("0 0 0\nLUT_3D_SIZE 2\n")));
	TestFalse(TEXT("Incomplete keyword at EOF"), Probe(TEXT("LUT_3D_S")));
	TestFalse(TEXT("Incomplete keyword before newline"), Probe(TEXT("LUT_3D_S\nLUT_3D_SIZE 2\n")));
	TestFalse(TEXT("Missing grid size"), Probe(TEXT("LUT_3D_SIZE\n")));
	TestFalse(TEXT("Malformed grid size"), Probe(TEXT("LUT_3D_SIZE 2x\n")));
	TestFalse(TEXT("Grid size below supported range"), Probe(TEXT("LUT_3D_SIZE 1\n")));
	TestFalse(TEXT("Grid size above supported range"), Probe(TEXT("LUT_3D_SIZE 130\n")));
	TestFalse(TEXT("Overflowing grid-size integer"), Probe(TEXT("LUT_3D_SIZE 9999999999999999999999999999\n")));
	TestTrue(TEXT("CRLF split across buffers"), Probe(TEXT("#") + FString::ChrN(4094, TEXT('x')) + TEXT("\r\nLUT_3D_SIZE 2\n")));
	TestTrue(TEXT("UTF-8 character split across buffers"), Probe(TEXT("TITLE \"") + FString::ChrN(4088, TEXT('x')) + TEXT("\u00e9\"\nLUT_3D_SIZE 2\n")));

	for (int32 Split = 1; Split < 11; ++Split)
	{
		const FString Prefix = FString::ChrN(4096 - Split, TEXT(' '));
		TestTrue(FString::Printf(TEXT("Size keyword split after byte %d"), Split), Probe(Prefix + TEXT("LUT_3D_SIZE 2\n")));
	}

	const FString SampleData = TEXT("0 0 0\n") + FString::ChrN(20000, TEXT('0'));
	const FTCHARToUTF8 SampleBytes(*SampleData);
	FMemoryReaderView SampleReader(FMemoryView(SampleBytes.Get(), SampleBytes.Length()));
	TestFalse(TEXT("Sample data ends the header"), UE::Interchange::Private::InterchangeOCIOLUTTranslator::HasCube3DHeader(SampleReader));
	TestEqual(TEXT("Do not read the rest of the payload"), SampleReader.Tell(), int64(4096));

	const FTCHARToUTF8 MetadataBytes(TEXT("TITLE \"Metadata\"\nLUT_3D_SIZE 65\n"));
	FMemoryReaderView MetadataReader(FMemoryView(MetadataBytes.Get(), MetadataBytes.Length()));
	int32 GridSize = 0;
	TestTrue(TEXT("Read grid size metadata"), UE::Interchange::Private::InterchangeOCIOLUTTranslator::ReadCube3DHeader(MetadataReader, GridSize));
	TestEqual(TEXT("Header grid size"), GridSize, 65);
	return true;
}
#endif
