// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatFactory.h"
#include "NiagaraGaussianSplatImportOptions.h"
#include "GaussianSplat.h"
#include "GaussianSplatBuilder.h"

#include "Async/ParallelFor.h"
#include "EditorFramework/AssetImportData.h"
#include "Math/NumericLimits.h"
#include "Misc/FeedbackContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Input/SButton.h"
#include "Editor.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraGaussianSplatFactory)

namespace NiagaraGaussianSplatDataFactoryPrivate
{
	constexpr EParallelForFlags ParallelForFlags = EParallelForFlags::None;
	//constexpr EParallelForFlags ParallelForFlags = EParallelForFlags::ForceSingleThread;

	float Sigmoid(float x)
	{
		return 1.0f / (1.0f + exp(-x));
	}

	float InverseSigmoid(float x)
	{
		return logf(x / (1.0f - x));
	}

	FVector3f LogToLinear(const FVector3f& Value)
	{
		return FVector3f(FMath::Exp(Value.X), FMath::Exp(Value.Y), FMath::Exp(Value.Z));
	}

	TArray<uint8> Decompress(TConstArrayView<uint8> CompressedData)
	{
		const int32 WindowSize = 16 + MAX_WBITS;

		z_stream Stream = {};
		Stream.next_in = const_cast<Bytef*>(CompressedData.GetData());
		Stream.avail_in = CompressedData.Num();

		if (inflateInit2(&Stream, WindowSize) != Z_OK)
		{
			return {};
		}

		TArray<uint8> UncompressedData;
		UncompressedData.Reserve(CompressedData.Num());

		const int32 ChunkSize = 8*1024;
		while (true)
		{
			const int32 OutLocation = UncompressedData.AddUninitialized(ChunkSize);

			Stream.next_out = UncompressedData.GetData() + OutLocation;
			Stream.avail_out = ChunkSize;

			const int32 InflateResult = inflate(&Stream, Z_NO_FLUSH);
			if (InflateResult != Z_OK && InflateResult != Z_STREAM_END)
			{
				UncompressedData.Empty();
				break;
			}

			UncompressedData.SetNum(OutLocation + ChunkSize - Stream.avail_out);

			if (InflateResult == Z_STREAM_END)
			{
				break;
			}
		}
		inflateEnd(&Stream);
		return UncompressedData;
	}

	// Resolve which coordinate space we are going to import into
	EGaussianSplatCoordinateSpace ToConcreteCoordinateSpace(ENiagaraGaussianSplatImportCoordinateSpace S)
	{
		switch (S)
		{
			case ENiagaraGaussianSplatImportCoordinateSpace::None:   return EGaussianSplatCoordinateSpace::LH_FRU;
			case ENiagaraGaussianSplatImportCoordinateSpace::RH_RUB: return EGaussianSplatCoordinateSpace::RH_RUB;
			case ENiagaraGaussianSplatImportCoordinateSpace::RH_RDF: return EGaussianSplatCoordinateSpace::RH_RDF;
			case ENiagaraGaussianSplatImportCoordinateSpace::Automatic:
			default:
				checkNoEntry();
				return EGaussianSplatCoordinateSpace::LH_FRU;
		}
	}

	void ApplyImportOptions(const UNiagaraGaussianSplatImportOptions* ImportOptions, FGaussianSplatBuilder& SplatBuilder, ENiagaraGaussianSplatImportCoordinateSpace FileCoordinateSpace)
	{
		// Resolve which coordinate space we are going to import into
		const ENiagaraGaussianSplatImportCoordinateSpace ImportCoordinateSpace = ImportOptions->CoordinateSpace == ENiagaraGaussianSplatImportCoordinateSpace::Automatic ? FileCoordinateSpace : ImportOptions->CoordinateSpace;
		const float ImportScale = ImportOptions->ImportScale;

		const int32 NumSplats = SplatBuilder.GetNumSplats();

		SplatBuilder.CoordinateSpace = ToConcreteCoordinateSpace(ImportCoordinateSpace);
		switch (SplatBuilder.CoordinateSpace)
		{
			case EGaussianSplatCoordinateSpace::RH_RUB:
			{
				ParallelFor(
					NumSplats,
					[&](int32 iSplat)
					{
						FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];
						Splat.Position	= FVector3f(-Splat.Position.Z, Splat.Position.X, Splat.Position.Y) * ImportScale;
						Splat.Scale		= FVector3f(FMath::Exp(Splat.Scale.Z), FMath::Exp(Splat.Scale.X), FMath::Exp(Splat.Scale.Y)) * ImportScale;
						Splat.Rotation	= FQuat4f(-Splat.Rotation.Z, Splat.Rotation.X, Splat.Rotation.Y, -Splat.Rotation.W).GetNormalized();
						Splat.Opacity	= FMath::Clamp(Sigmoid(Splat.Opacity), 0.0f, 1.0f);
					}
				);
				break;
			}

			case EGaussianSplatCoordinateSpace::RH_RDF:
			{
				ParallelFor(
					NumSplats,
					[&](int32 iSplat)
					{
						FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];
						Splat.Position	= FVector3f(Splat.Position.Z, Splat.Position.X, -Splat.Position.Y) * ImportScale;
						Splat.Scale		= FVector3f(FMath::Exp(Splat.Scale.Z), FMath::Exp(Splat.Scale.X), FMath::Exp(Splat.Scale.Y)) * ImportScale;
						Splat.Rotation	= FQuat4f(Splat.Rotation.Z, Splat.Rotation.X, -Splat.Rotation.Y, -Splat.Rotation.W).GetNormalized();
						Splat.Opacity	= FMath::Clamp(Sigmoid(Splat.Opacity), 0.0f, 1.0f);
					}
				);
				break;
			}

			case EGaussianSplatCoordinateSpace::LH_FRU:
			{
				ParallelFor(
					NumSplats,
					[&](int32 iSplat)
					{
						FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];
						Splat.Position	= Splat.Position * ImportScale;
						Splat.Scale		= FVector3f(FMath::Exp(Splat.Scale.X), FMath::Exp(Splat.Scale.Y), FMath::Exp(Splat.Scale.Z)) * ImportScale;
						Splat.Rotation	= Splat.Rotation.GetNormalized();
						Splat.Opacity	= FMath::Clamp(Sigmoid(Splat.Opacity), 0.0f, 1.0f);
					}
				);
				break;
			}
		}

		// Set the SH degree we should use
		if (ImportOptions->SHMaxDegree.IsSet())
		{
			SplatBuilder.SetSHDegree(ImportOptions->SHMaxDegree.GetValue());
		}
	}

	bool ReadSPZFile(const UNiagaraGaussianSplatImportOptions* ImportOptions, FGaussianSplatBuilder& SplatBuilder, TConstArrayView64<uint8> InCompressedData, FFeedbackContext* FeedbackContext)
	{
		struct FPackedGaussiansHeader
		{
			uint32	Magic;
			uint32	Version;
			uint32	NumSplats;
			uint8	SHDegree;
			uint8	FractionalBits;
			uint8	Flags;
			uint8	Reserved;
		};

		const TArray<uint8> InData = Decompress(InCompressedData);
		if (InData.Num() < sizeof(FPackedGaussiansHeader))
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Invalid SPZ file, file too small."));
			return false;
		}

		FPackedGaussiansHeader Header;
		FMemory::Memcpy(&Header, InData.GetData(), sizeof(Header));
		if (Header.Magic != 0x5053474e)
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Invalid SPZ file, header magic invalid."));
			return false;
		}

		if (Header.Version < 2 || Header.Version > 3)
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("SPZ Version (%d) is not supported"), Header.Version);
			return false;
		}

		// Fill in basic data and reserve space in arrays
		SplatBuilder.SHDegree = Header.SHDegree;
		const uint32 SHDimension = SplatBuilder.GetSHDimension();
		if (SHDimension == 0)
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("SPZ Dimension (%d) is not supported"), SHDimension);
			return false;
		}

		SplatBuilder.BaseData.AddDefaulted(Header.NumSplats);
		SplatBuilder.SHData.AddZeroed(Header.NumSplats * SHDimension);

		// File order is Positions -> Alphas -> Colors -> Scales -> Rotations -> SH
		// Read Positions
		uint64 CurrentOffset = sizeof(FPackedGaussiansHeader);
		{
			const float PositionScale = 1.0f / (1 << Header.FractionalBits);
			for (uint32 iSplat=0; iSplat < Header.NumSplats; ++iSplat)
			{
				FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];
				for (int32 iComponent = 0; iComponent < 3; ++iComponent)
				{
					int32 Value;
					Value  = (InData[CurrentOffset++] << 0);
					Value |= (InData[CurrentOffset++] << 8);
					Value |= (InData[CurrentOffset++] << 16);
					Value |= (Value & 0x800000) ? 0xff000000 : 0;
					Splat.Position[iComponent] = float(Value) * PositionScale;
				}
			}
		}

		// Read Opacity
		{
			for (uint32 iSplat = 0; iSplat < Header.NumSplats; ++iSplat)
			{
				FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];

				const int32 Value = InData[CurrentOffset++];
				Splat.Opacity = InverseSigmoid(float(Value) / 255.0f);
			}
		}

		// Read Colors
		{
			constexpr float ColorScale = 0.15f;

			for (uint32 iSplat = 0; iSplat < Header.NumSplats; ++iSplat)
			{
				FVector3f& SHZeroOrder = SplatBuilder.SHData[iSplat * SHDimension];

				SHZeroOrder.X = ((float(InData[CurrentOffset++]) / 255.0f) - 0.5f) / ColorScale;
				SHZeroOrder.Y = ((float(InData[CurrentOffset++]) / 255.0f) - 0.5f) / ColorScale;
				SHZeroOrder.Z = ((float(InData[CurrentOffset++]) / 255.0f) - 0.5f) / ColorScale;
			}
		}

		// Read Scales
		{
			for (uint32 iSplat = 0; iSplat < Header.NumSplats; ++iSplat)
			{
				FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];
				for (int32 iComponent = 0; iComponent < 3; ++iComponent)
				{
					const int32 Value = InData[CurrentOffset++];
					Splat.Scale[iComponent] = float(Value) / 16.0f - 10.0f;
				}
			}
		}

		// Read Rotations
		if (Header.Version == 2)
		{
			for (uint32 iSplat = 0; iSplat < Header.NumSplats; ++iSplat)
			{
				FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];

				Splat.Rotation.X = float(InData[CurrentOffset++]) * (1.0f / 127.5f) - 1.0f;
				Splat.Rotation.Y = float(InData[CurrentOffset++]) * (1.0f / 127.5f) - 1.0f;
				Splat.Rotation.Z = float(InData[CurrentOffset++]) * (1.0f / 127.5f) - 1.0f;

				const float LenXYZ = (Splat.Rotation.X * Splat.Rotation.X) + (Splat.Rotation.Y * Splat.Rotation.Y) + (Splat.Rotation.Z * Splat.Rotation.Z);
				Splat.Rotation.W = FMath::Sqrt(FMath::Max(0.0f, 1.0f - LenXYZ));
			}
		}
		else
		{
			const auto UnpackQuat =
				[](uint32 Packed) -> FQuat4f
				{
					constexpr uint32 CMask = (1u << 9u) - 1u;
					constexpr float RcpSqrt2 = (float)0.707106781186547524401; // 1/sqrt(2)
					const uint32 iLargestComponent = Packed >> 30u;

					FQuat4f Quat;
					float* QuatComponents[] = { &Quat.X, &Quat.Y, &Quat.Z, &Quat.W };

					float SumSquares = 0.0f;
					for (int32 iComponent=3; iComponent >= 0; --iComponent)
					{
						if (iComponent != iLargestComponent)
						{
							const uint32 Mag = Packed & CMask;
							const uint32 Neg = (Packed >> 9u) & 1u;
							Packed = Packed >> 10u;
							float Value = RcpSqrt2 * (float(Mag) / float(CMask));
							Value = Neg ? -Value : Value;
							SumSquares += Value * Value;

							*QuatComponents[iComponent] = Value;
						}
					}
					*QuatComponents[iLargestComponent] = FMath::Sqrt(1.0f - SumSquares);
					return Quat;
				};

			for (uint32 iSplat = 0; iSplat < Header.NumSplats; ++iSplat)
			{
				FGaussianSplatFormatFloat::FBaseData& Splat = SplatBuilder.BaseData[iSplat];

				uint32 PackedQuat;
				PackedQuat  = (InData[CurrentOffset++] << 0);
				PackedQuat |= (InData[CurrentOffset++] << 8);
				PackedQuat |= (InData[CurrentOffset++] << 16);
				PackedQuat |= (InData[CurrentOffset++] << 24);
				Splat.Rotation = UnpackQuat(PackedQuat);
			}
		}

		// Read SH
		if ( SHDimension > 1 )
		{
			const auto UnquantizeSH = [](uint8 x) { return (static_cast<float>(x) - 128.0f) / 128.0f; };

			for (uint32 iSplat = 0; iSplat < Header.NumSplats; ++iSplat)
			{
				uint32 SHWriteOffset = (SHDimension * iSplat) + 1;		// Note +1 because the zero order is already loaded
				for (uint32 iDimension = 1; iDimension < SHDimension; ++iDimension)
				{
					SplatBuilder.SHData[SHWriteOffset].X = UnquantizeSH(InData[CurrentOffset++]);
					SplatBuilder.SHData[SHWriteOffset].Y = UnquantizeSH(InData[CurrentOffset++]);
					SplatBuilder.SHData[SHWriteOffset].Z = UnquantizeSH(InData[CurrentOffset++]);
					++SHWriteOffset;
				}
			}
		}

		return true;
	}

	bool ReadPLYFile(const UNiagaraGaussianSplatImportOptions* ImportOptions, FGaussianSplatBuilder& SplatBuilder, TConstArrayView64<uint8> InData, FFeedbackContext* FeedbackContext)
	{
		int32 CurrentOffset = 0;
		const auto GetNextLine =
			[&CurrentOffset, &InData]() -> FAnsiStringView
			{
				const int32 StartOffset = CurrentOffset;
				while (CurrentOffset < InData.Num())
				{
					if (InData[CurrentOffset] == '\n')
					{
						FAnsiStringView Ret(reinterpret_cast<const char*>(InData.GetData()) + StartOffset, CurrentOffset - StartOffset);
						++CurrentOffset;
						return Ret;
					}
					++CurrentOffset;
				}
				return {};
			};

		// PLY magic must be the first line
		if (GetNextLine() != "ply")
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Not a valid PLY file"));
			return false;
		}

		// Parse remaining header
		bool bFoundFormat = false;
		bool bFoundVertexElement = false;
		bool bFoundEndHeader = false;
		int32 NumSplats = 0;
		TMap<FAnsiString, uint64> PropertyDataOffsets;
		uint64 PropertyDataStride = 0;
		while (CurrentOffset < InData.Num())
		{
			FAnsiString Line(GetNextLine());
			if (Line == "end_header")
			{
				bFoundEndHeader = true;
				break;
			}
			else if (Line == "format binary_little_endian 1.0")
			{
				bFoundFormat = true;
			}
			else if (Line.RemoveFromStart("element vertex "))
			{
				NumSplats = FCStringAnsi::Atoi(*Line);
				bFoundVertexElement = true;
			}
			else if (Line.RemoveFromStart("property float "))
			{
				PropertyDataOffsets.Emplace(Line, PropertyDataStride);
				PropertyDataStride += sizeof(float);
			}
			else if (Line.StartsWith("comment"))
			{
				// Ignore comment lines
			}
			else
			{
				FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Unknown header line (%S)"), *Line);
				return false;
			}
		}

		if (!bFoundEndHeader)
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Unexpected end of file, missing 'end_header'."));
			return false;
		}
		if (!bFoundFormat)
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Only binary little endian 1.0 format is currently supported"));
			return false;
		}
		if (!bFoundVertexElement || NumSplats < 0)
		{
			FeedbackContext->Logf(ELogVerbosity::Error, TEXT("Expected valid 'element vertex' in header but not found."));
			return false;
		}

		const auto ReadFloats =
			[&](FAnsiString PropertyName, uint64 WriteOffset)
			{
				if (PropertyDataOffsets.Contains(PropertyName))
				{
					const uint64 PropertyDataOffset = CurrentOffset + PropertyDataOffsets[PropertyName];
					ParallelFor(
						NumSplats,
						[&](int32 iSplat)
						{
							const uint64 ReadOffset = PropertyDataOffset + (iSplat * PropertyDataStride);
							uint8* Dst = reinterpret_cast<uint8*>(&SplatBuilder.BaseData[iSplat]) + WriteOffset;
							FMemory::Memcpy(Dst, InData.GetData() + ReadOffset, sizeof(float));
						},
						NiagaraGaussianSplatDataFactoryPrivate::ParallelForFlags
					);
				}
			};

		// Import base data
		SplatBuilder.BaseData.AddDefaulted(NumSplats);
		ReadFloats("x", offsetof(FGaussianSplatFormatFloat::FBaseData, Position.X));
		ReadFloats("y", offsetof(FGaussianSplatFormatFloat::FBaseData, Position.Y));
		ReadFloats("z", offsetof(FGaussianSplatFormatFloat::FBaseData, Position.Z));
		ReadFloats("opacity", offsetof(FGaussianSplatFormatFloat::FBaseData, Opacity));
		ReadFloats("scale_0", offsetof(FGaussianSplatFormatFloat::FBaseData, Scale.X));
		ReadFloats("scale_1", offsetof(FGaussianSplatFormatFloat::FBaseData, Scale.Y));
		ReadFloats("scale_2", offsetof(FGaussianSplatFormatFloat::FBaseData, Scale.Z));
		ReadFloats("rot_0", offsetof(FGaussianSplatFormatFloat::FBaseData, Rotation.W));
		ReadFloats("rot_1", offsetof(FGaussianSplatFormatFloat::FBaseData, Rotation.X));
		ReadFloats("rot_2", offsetof(FGaussianSplatFormatFloat::FBaseData, Rotation.Y));
		ReadFloats("rot_3", offsetof(FGaussianSplatFormatFloat::FBaseData, Rotation.Z));

		// Import SH data (if present)
		SplatBuilder.SHDegree = 0;
		{
			// Find Available Coefs (we assume dc is valid)
			TArray<uint64> SHCoefOffsets;
			SHCoefOffsets.Emplace(PropertyDataOffsets.FindOrAdd("f_dc_0", -1));
			SHCoefOffsets.Emplace(PropertyDataOffsets.FindOrAdd("f_dc_1", -1));
			SHCoefOffsets.Emplace(PropertyDataOffsets.FindOrAdd("f_dc_2", -1));

			while (SHCoefOffsets.Num() < 16 * 3)
			{
				const FAnsiString CoefName = FAnsiString::Printf("f_rest_%d", SHCoefOffsets.Num() - 3);
				const uint64* CoefOffset = PropertyDataOffsets.Find(CoefName);
				if (CoefOffset == nullptr)
				{
					break;
				}
				SHCoefOffsets.Add(*CoefOffset);
			}

			// Determine SH degree
			if (SHCoefOffsets.Num() >= 4 * 3)
			{
				SplatBuilder.SHDegree = 1;
				if (SHCoefOffsets.Num() >= 9 * 3)
				{
					SplatBuilder.SHDegree = 2;
					if (SHCoefOffsets.Num() >= 16 * 3)
					{
						SplatBuilder.SHDegree = 3;
					}
				}
			}

			// Read coefs
			const int32 SHDimension = SplatBuilder.GetSHDimension();

			const auto ReadCoefValue =
				[&](int32 iSplat, int32 iCoef) -> float
				{
					float Value = 0.0f;
					if (SHCoefOffsets[iCoef] != -1)
					{
						const uint64 ReadOffset = CurrentOffset + SHCoefOffsets[iCoef] + (iSplat * PropertyDataStride);
						FMemory::Memcpy(&Value, InData.GetData() + ReadOffset, sizeof(float));
					}
					return Value;
				};

			SplatBuilder.SHData.SetNum(SHDimension * NumSplats);

			ParallelFor(
				NumSplats,
				[&](int32 iSplat)
				{
					// DC component (always interleaved)
					SplatBuilder.SHData[iSplat * SHDimension + 0].X = ReadCoefValue(iSplat, 0);
					SplatBuilder.SHData[iSplat * SHDimension + 0].Y = ReadCoefValue(iSplat, 1);
					SplatBuilder.SHData[iSplat * SHDimension + 0].Z = ReadCoefValue(iSplat, 2);

					// Higher order SH coefficients (non-interleaved: all R, then all G, then all B)
					if (SHDimension > 1)
					{
						const int32 NumRestCoefs = SHDimension - 1;
						const int32 ROffset = 3;
						const int32 GOffset = ROffset + NumRestCoefs;
						const int32 BOffset = GOffset + NumRestCoefs;

						for (int32 iCoef = 1; iCoef < SHDimension; ++iCoef)
						{
							SplatBuilder.SHData[iSplat * SHDimension + iCoef].X = ReadCoefValue(iSplat, ROffset + (iCoef - 1));
							SplatBuilder.SHData[iSplat * SHDimension + iCoef].Y = ReadCoefValue(iSplat, GOffset + (iCoef - 1));
							SplatBuilder.SHData[iSplat * SHDimension + iCoef].Z = ReadCoefValue(iSplat, BOffset + (iCoef - 1));
						}
					}
				},
				NiagaraGaussianSplatDataFactoryPrivate::ParallelForFlags
			);
		}

		return true;
	}
}

UNiagaraGaussianSplatFactory::UNiagaraGaussianSplatFactory(const FObjectInitializer& ObjectInitializer)
{
	bCreateNew = false;
	bEditorImport = true;  // Allows drag-and-drop
	bText = false;         // Set to true if reading as a string instead of binary buffer

	SupportedClass = UGaussianSplat::StaticClass();

	Formats.Add(TEXT("ply;Gaussian PLY Format"));
	Formats.Add(TEXT("spz;Compressed Gaussian Format"));

	ImportPriority = DefaultImportPriority + 1;
}

UObject* UNiagaraGaussianSplatFactory::FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn)
{
	const double StartSeconds = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		const double DurationSections = FPlatformTime::Seconds() - StartSeconds;
		UE_LOGF(LogTemp, Log, "Splat import took %f seconds", DurationSections);
	};

	UGaussianSplat* SplatData = NewObject<UGaussianSplat>(InParent, InClass, InName, Flags);

	SplatData->GetAssetImportData()->Update(GetCurrentFilename());

	const UNiagaraGaussianSplatImportOptions* Options = ImportOptions ? ImportOptions.Get() : GetDefault<UNiagaraGaussianSplatImportOptions>();

	// SPZ format
	FGaussianSplatBuilder SplatBuilder;
	ENiagaraGaussianSplatImportCoordinateSpace FormatCoordinateSpace = ENiagaraGaussianSplatImportCoordinateSpace::None;

	if (Type == FString(TEXT("spz")))
	{
		if (NiagaraGaussianSplatDataFactoryPrivate::ReadSPZFile(Options, SplatBuilder, MakeArrayView64(Buffer, BufferEnd - Buffer), Warn) == false)
		{
			Warn->Logf(ELogVerbosity::Warning, TEXT("Failed to import SPZ file"));
			return nullptr;
		}
		FormatCoordinateSpace = ENiagaraGaussianSplatImportCoordinateSpace::RH_RUB;
	}
	// PLY format
	else if (Type == FString(TEXT("ply")))
	{
		if (NiagaraGaussianSplatDataFactoryPrivate::ReadPLYFile(Options, SplatBuilder, MakeArrayView64(Buffer, BufferEnd - Buffer), Warn) == false)
		{
			return nullptr;
		}
		FormatCoordinateSpace = ENiagaraGaussianSplatImportCoordinateSpace::RH_RDF;
	}

	// Calculate the bounds and set the data if it's valid a failure here is unlikely
	NiagaraGaussianSplatDataFactoryPrivate::ApplyImportOptions(Options, SplatBuilder, FormatCoordinateSpace);
	SplatBuilder.CalculateBounds();
	if (SplatBuilder.IsValid())
	{
		SplatData->SetData(SplatBuilder);
		return SplatData;
	}

	return nullptr;
}

bool UNiagaraGaussianSplatFactory::CanReimport(UObject* InObject, TArray<FString>& OutFilenames)
{
	UGaussianSplat* SplatData = Cast<UGaussianSplat>(InObject);
	if (SplatData && SplatData->GetAssetImportData())
	{
		SplatData->GetAssetImportData()->ExtractFilenames(OutFilenames);
		return true;
	}
	return false;
}

void UNiagaraGaussianSplatFactory::SetReimportPaths(UObject* InObject, const TArray<FString>& NewReimportPaths)
{
	UGaussianSplat* SplatData = Cast<UGaussianSplat>(InObject);
	if (SplatData && ensure(SplatData->GetAssetImportData()) && ensure(NewReimportPaths.Num() == 1))
	{
		SplatData->GetAssetImportData()->UpdateFilenameOnly(NewReimportPaths[0]);
	}
}

EReimportResult::Type UNiagaraGaussianSplatFactory::Reimport(UObject* InObject)
{
	UGaussianSplat* SplatData = Cast<UGaussianSplat>(InObject);
	if (!SplatData || !SplatData->GetAssetImportData())
	{
		return EReimportResult::Failed;
	}

	const FString Filename = SplatData->GetAssetImportData()->GetFirstFilename();
	if (Filename.IsEmpty() || !FPaths::FileExists(Filename))
	{
		return EReimportResult::Failed;
	}

	TArray<uint8> Data;
	if (FFileHelper::LoadFileToArray(Data, *Filename))
	{
		const uint8* Buffer = Data.GetData();
		const uint8* BufferEnd = Buffer + Data.Num();

		if (FactoryCreateBinary(SplatData->GetClass(), SplatData->GetOuter(), SplatData->GetFName(), SplatData->GetFlags(), nullptr, *FPaths::GetExtension(Filename), Buffer, BufferEnd, GWarn))
		{
			SplatData->GetAssetImportData()->Update(Filename);

			return EReimportResult::Succeeded;
		}
	}

	return  EReimportResult::Failed;
}

int32 UNiagaraGaussianSplatFactory::GetPriority() const
{
	return ImportPriority;
}

bool UNiagaraGaussianSplatFactory::ConfigureProperties()
{
	// Create options if we don't have them
	if (!ImportOptions)
	{
		ImportOptions = NewObject<UNiagaraGaussianSplatImportOptions>(this);
	}

	// Create details view
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	TSharedPtr<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(ImportOptions);

	// Create dialog window
	bool bDoImport = false;

	TSharedRef<SWindow> Window =
		SNew(SWindow)
		.Title(FText::FromString("Niagara Gaussian Splat Import Options"))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	Window->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5)
		[
			DetailsView.ToSharedRef()
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Right)
		.Padding(5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(5, 0)
			[
				SNew(SButton)
				.Text(FText::FromString("Import"))
				.OnClicked_Lambda(
					[&bDoImport, &Window]()
					{
						bDoImport = true;
						Window->RequestDestroyWindow();
						return FReply::Handled();
					}
				)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(5, 0)
			[
				SNew(SButton)
				.Text(FText::FromString("Cancel"))
				.OnClicked_Lambda(
					[&bDoImport, &Window]()
					{
						bDoImport = false;
						Window->RequestDestroyWindow();
						return FReply::Handled();
					}
				)
			]
		]
	);

	GEditor->EditorAddModalWindow(Window);

	return bDoImport;
}
