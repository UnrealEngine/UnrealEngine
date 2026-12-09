// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Texture/InterchangeOCIOLUTTranslator.h"

#include "Containers/StaticArray.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "InterchangeVolumeTextureNode.h"
#include "Math/Float16.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "Texture/TextureTranslatorUtilities.h"

#if WITH_EDITOR
#include "OpenColorIOWrapper.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeOCIOLUTTranslator)

#define LOCTEXT_NAMESPACE "InterchangeOCIOLUTTranslator"

namespace UE::Interchange::Private::InterchangeOCIOLUTTranslator
{
	constexpr int32 MinLUTGridSize = 2;
	// OCIO's Lut3DTransform limits the grid size to 129 samples per axis.
	constexpr int32 MaxLUTGridSize = 129;

	bool ReadCube3DHeader(FArchive& Reader, int32& OutGridSize)
	{
		OutGridSize = 0;
		// Read only as far as the header needs. A line may span multiple buffers.
		TStaticArray<UTF8CHAR, 4096> Buffer;
		int32 BufferPosition = 0;
		int32 BufferSize = 0;
		int64 RemainingSize = Reader.TotalSize();
		TArray<UTF8CHAR> LineBytes;
		auto ReadLine = [&](FString& OutLine)
		{
			if (BufferPosition == BufferSize && RemainingSize <= 0)
			{
				return false;
			}

			LineBytes.Reset();
			while (BufferPosition < BufferSize || RemainingSize > 0)
			{
				if (BufferPosition == BufferSize)
				{
					BufferSize = int32(FMath::Min<int64>(RemainingSize, Buffer.Num()));
					Reader.Serialize(Buffer.GetData(), BufferSize);
					if (Reader.IsError())
					{
						return false;
					}
					RemainingSize -= BufferSize;
					BufferPosition = 0;
				}

				const UTF8CHAR Char = Buffer[BufferPosition++];
				if (Char == '\r' || Char == '\n')
				{
					break;
				}
				LineBytes.Add(Char);
			}
			OutLine = FString(FUTF8ToTCHAR(LineBytes.GetData(), LineBytes.Num()));
			return true;
		};

		constexpr FStringView GridSizeKeyword = TEXTVIEW("LUT_3D_SIZE");
		FString LineString;
		while (ReadLine(LineString))
		{
			const FStringView Line = FStringView(LineString).TrimStart();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
			{
				continue;
			}
			if (Line.StartsWith(GridSizeKeyword, ESearchCase::IgnoreCase))
			{
				if (Line.Len() <= GridSizeKeyword.Len() || !FChar::IsWhitespace(Line[GridSizeKeyword.Len()]))
				{
					return false; // The keyword and its value must be separate tokens.
				}
				const FString GridSizeText(Line.RightChop(GridSizeKeyword.Len()).TrimStartAndEnd());
				TCHAR* End = nullptr;
				const int64 GridSize = FCString::Strtoi64(*GridSizeText, &End, 10);
				if (End == *GridSizeText || *End != '\0' || GridSize < MinLUTGridSize || GridSize > MaxLUTGridSize)
				{
					return false;
				}
				OutGridSize = int32(GridSize);
				return true; // OCIO validates the full transform and samples during payload retrieval.
			}
			if (!Line.StartsWith(TEXT("TITLE"), ESearchCase::IgnoreCase)
				&& !Line.StartsWith(TEXT("DOMAIN_MIN"), ESearchCase::IgnoreCase)
				&& !Line.StartsWith(TEXT("DOMAIN_MAX"), ESearchCase::IgnoreCase)
				&& !Line.StartsWith(TEXT("LUT_1D_SIZE"), ESearchCase::IgnoreCase)
				&& !Line.StartsWith(TEXT("LUT_1D_INPUT_RANGE"), ESearchCase::IgnoreCase)
				&& !Line.StartsWith(TEXT("LUT_3D_INPUT_RANGE"), ESearchCase::IgnoreCase))
			{
				return false; // Sample data or an unrecognized header line.
			}
		}
		return false;
	}

	bool HasCube3DHeader(FArchive& Reader)
	{
		int32 GridSize = 0;
		return ReadCube3DHeader(Reader, GridSize);
	}
}

TArray<FString> UInterchangeOCIOLUTTranslator::GetSupportedFormats() const
{
#if WITH_EDITOR && WITH_OCIO
	return TArray<FString>{ TEXT("cube;ACEScct/AP1 3D LUT") };
#else
	return TArray<FString>{};
#endif
}

bool UInterchangeOCIOLUTTranslator::CanImportSourceData(const UInterchangeSourceData* InSourceData) const
{
	if (!UInterchangeTranslatorBase::CanImportSourceData(InSourceData))
	{
		return false;
	}

	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*InSourceData->GetFilename()));
	if (!Reader)
	{
		return false;
	}

	return UE::Interchange::Private::InterchangeOCIOLUTTranslator::HasCube3DHeader(*Reader);
}

bool UInterchangeOCIOLUTTranslator::Translate(UInterchangeBaseNodeContainer& BaseNodeContainer) const
{
	using namespace UE::Interchange;
	using namespace UE::Interchange::Private;

	TranslatedGridSize = 0;

#if WITH_EDITOR && WITH_OCIO
	if (!FTextureTranslatorUtilities::IsTranslatorValid(*this, TEXT("LUT")))
	{
		return false;
	}

	const FString Filename = GetSourceData()->GetFilename();
	if (!FPaths::GetExtension(Filename).Equals(TEXT("cube"), ESearchCase::IgnoreCase))
	{
		FTextureTranslatorUtilities::LogError(*this, LOCTEXT("UnsupportedFormat", "Only .cube LUT files are supported."));
		return false;
	}

	int32 Size = 0;
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Filename));
	if (!Reader || !InterchangeOCIOLUTTranslator::ReadCube3DHeader(*Reader, Size))
	{
		FTextureTranslatorUtilities::LogError(*this, LOCTEXT("InvalidHeader", "Expected a .cube header with LUT_3D_SIZE between 2 and 129."));
		return false;
	}

	if (!FTextureTranslatorUtilities::GenericVolumeTextureTranslate(GetSourceData(), BaseNodeContainer))
	{
		return false;
	}
	TArray<UInterchangeVolumeTextureNode*> VolumeNodes;
	BaseNodeContainer.GetNodesOfType<UInterchangeVolumeTextureNode>(VolumeNodes);
	if (VolumeNodes.Num() != 1 || !VolumeNodes[0])
	{
		FTextureTranslatorUtilities::LogError(*this, FText::Format(LOCTEXT("InvalidVolumeNodes", "Could not translate LUT '{0}': expected exactly one valid volume texture node, but found {1} nodes. The translated node container is invalid."), FText::FromString(Filename), VolumeNodes.Num()));
		return false;
	}
	VolumeNodes[0]->SetIsLookupTable(true);
	VolumeNodes[0]->SetLookupTableGridSize(Size);
	VolumeNodes[0]->SetCustomSRGB(false);
	VolumeNodes[0]->SetCustomColorSpace(EInterchangeTextureColorSpace::TCS_None);
	VolumeNodes[0]->SetCustomFilter(EInterchangeTextureFilterMode::Nearest);
	TranslatedGridSize = Size;
	return true;
#else
	return false;
#endif
}

TOptional<UE::Interchange::FImportSlicedImage> UInterchangeOCIOLUTTranslator::GetSlicedTexturePayloadData(const FString& /*PayloadKey*/, TOptional<FString>& /*AlternateTexturePath*/) const
{
#if WITH_EDITOR && WITH_OCIO
	using namespace UE::Interchange;
	using namespace UE::Interchange::Private::InterchangeOCIOLUTTranslator;
	if (TranslatedGridSize == 0 || !FTextureTranslatorUtilities::IsTranslatorValid(*this, TEXT("LUT")))
	{
		return {};
	}

	const FString Filename = GetSourceData()->GetFilename();
	// For PPV use, the source must already use ACEScct/AP1 at input and output. The format does not identify its color space.
	FOpenColorIOWrapperProcessor Processor = FOpenColorIOWrapperProcessor::CreateFromLUTFile(Filename);
	if (!Processor.IsValid())
	{
		FTextureTranslatorUtilities::LogError(*this, FText::Format(LOCTEXT("InvalidFile", "OpenColorIO could not read '{0}'. Check the transform syntax and format version."), FText::FromString(Filename)));
		return {};
	}

	const int32 Size = Processor.GetStandaloneLUT3DGridSize();
	if (Size < MinLUTGridSize || Size > MaxLUTGridSize)
	{
		FTextureTranslatorUtilities::LogError(*this, LOCTEXT("UnsupportedLUT", "Expected a single forward 3D LUT with a [0,1] input domain and 2 to 129 samples per axis. 1D LUTs, shapers and custom input domains are not supported."));
		return {};
	}
	if (Size != TranslatedGridSize)
	{
		FTextureTranslatorUtilities::LogError(*this, LOCTEXT("GridSizeChanged", "The LUT grid size changed after translation. Restart the import to refresh its metadata."));
		return {};
	}

	FImportSlicedImage Payload;
	Payload.InitVolume(Size, Size, Size, 1, TSF_RGBA32F, false);
	TArrayView<FLinearColor> Values(reinterpret_cast<FLinearColor*>(Payload.RawData.GetData()), Size * Size * Size);
	const double Step = 1.0 / double(Size - 1);
	for (int32 Z = 0; Z < Size; ++Z)
	{
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				Values[X + Y * Size + Z * Size * Size] = FLinearColor(float(X * Step), float(Y * Step), float(Z * Step), 1.0f);
			}
		}
	}

	FImageView View(Values.GetData(), Size, Size * Size, 1, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	if (!Processor.TransformImage(View))
	{
		FTextureTranslatorUtilities::LogError(*this, LOCTEXT("EvaluationFailed", "OpenColorIO failed to evaluate the LUT transform."));
		return {};
	}

	float MaxAbsValue = 0.0f;
	for (FLinearColor& Value : Values)
	{
		Value.A = 1.0f;
		if (!FMath::IsFinite(Value.R) || !FMath::IsFinite(Value.G) || !FMath::IsFinite(Value.B))
		{
			FTextureTranslatorUtilities::LogError(*this, LOCTEXT("NonFiniteOutput", "The baked LUT contains non-finite RGB values."));
			return {};
		}
		MaxAbsValue = FMath::Max(MaxAbsValue, FMath::Max3(FMath::Abs(Value.R), FMath::Abs(Value.G), FMath::Abs(Value.B)));
	}

	Payload.MipGenSettings = TMGS_NoMipmaps;
	Payload.CompressionSettings = MaxAbsValue > FFloat16::MaxF16Float ? TC_HDR_F32 : TC_HDR;
	return Payload;
#else
	return {};
#endif
}

#undef LOCTEXT_NAMESPACE
