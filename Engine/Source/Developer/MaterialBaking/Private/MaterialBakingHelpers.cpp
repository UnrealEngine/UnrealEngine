// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakingHelpers.h"
#include "Math/Color.h"
#include "Math/Float16Color.h"
#include "Async/ParallelFor.h"

namespace FMaterialBakingHelpersImpl
{
	struct FColorPixelTraits
	{
		struct FAccumulator
		{
			int32 R = 0;
			int32 G = 0;
			int32 B = 0;
			int32 A = 0;
		};

		static bool ArePixelsEqual(const FColor& Pixel, const FColor& OtherPixel)
		{
			return Pixel.DWColor() == OtherPixel.DWColor();
		}

		static void Accumulate(FAccumulator& Accumulator, const FColor& Pixel)
		{
			Accumulator.R += Pixel.R;
			Accumulator.G += Pixel.G;
			Accumulator.B += Pixel.B;
			Accumulator.A += Pixel.A;
		}

		static FColor UnfilledPixel()
		{
			return FColor::Black;
		}

		static FColor MakeAverage(const FAccumulator& Accumulator, int32 PixelsSampled)
		{
			return FColor(Accumulator.R / PixelsSampled, Accumulator.G / PixelsSampled, Accumulator.B / PixelsSampled, Accumulator.A / PixelsSampled);
		}
	};

	struct FFloat16ColorPixelTraits
	{
		struct FAccumulator
		{
			float R = 0.0f;
			float G = 0.0f;
			float B = 0.0f;
			float A = 0.0f;
		};

		static bool ArePixelsEqual(const FFloat16Color& Pixel, const FFloat16Color& OtherPixel)
		{
			return Pixel.R.GetFloat() == OtherPixel.R.GetFloat()
				&& Pixel.G.GetFloat() == OtherPixel.G.GetFloat()
				&& Pixel.B.GetFloat() == OtherPixel.B.GetFloat()
				&& Pixel.A.GetFloat() == OtherPixel.A.GetFloat();
		}

		static void Accumulate(FAccumulator& Accumulator, const FFloat16Color& Pixel)
		{
			Accumulator.R += Pixel.R.GetFloat();
			Accumulator.G += Pixel.G.GetFloat();
			Accumulator.B += Pixel.B.GetFloat();
			Accumulator.A += Pixel.A.GetFloat();
		}

		static FFloat16Color UnfilledPixel()
		{
			return FFloat16Color(FLinearColor::Black);
		}

		static FFloat16Color MakeAverage(const FAccumulator& Accumulator, int32 PixelsSampled)
		{
			const float Divisor = static_cast<float>(PixelsSampled);
			return FFloat16Color(FLinearColor(Accumulator.R / Divisor, Accumulator.G / Divisor, Accumulator.B / Divisor, Accumulator.A / Divisor));
		}
	};

	template <typename PixelType, typename PixelTraits>
	static PixelType BoxBlurSample(PixelType* InBMP, int32 X, int32 Y, int32 InImageWidth, int32 InImageHeight, const PixelType& BackgroundColor)
	{
		int32 PixelsSampled = 0;
		typename PixelTraits::FAccumulator Accumulator;

		const int32 BaseIndex = (Y * InImageWidth) + X;

		int32 SampleIndex = BaseIndex - (InImageWidth + 1);
		for (int32 YI = 0; YI < 3; ++YI)
		{
			for (int32 XI = 0; XI < 3; ++XI)
			{
				const PixelType SampledColor = InBMP[SampleIndex++];
				// Check if the pixel is a rendered one (not clear color)
				if (!PixelTraits::ArePixelsEqual(SampledColor, BackgroundColor))
				{
					PixelTraits::Accumulate(Accumulator, SampledColor);
					++PixelsSampled;
				}
			}
			SampleIndex += InImageWidth - 3;
		}

		if (PixelsSampled == 0)
		{
			return BackgroundColor;
		}

		return PixelTraits::MakeAverage(Accumulator, PixelsSampled);
	}

	template <typename PixelType, typename PixelTraits>
	static bool HasBorderingPixel(PixelType* InBMP, int32 X, int32 Y, int32 InImageWidth, int32 InImageHeight, const PixelType& BackgroundColor)
	{
		const int32 BaseIndex = Y*InImageWidth + X;

		int32 SampleIndex = BaseIndex - (InImageWidth + 1);
		for (int32 YI = 0; YI < 3; ++YI)
		{
			for (int32 XI = 0; XI < 3; ++XI)
			{
				if (!PixelTraits::ArePixelsEqual(InBMP[SampleIndex++], BackgroundColor))
				{
					return true;
				}
			}
			SampleIndex += InImageWidth - 3;
		}
		return false;
	}

	template <typename PixelType, typename PixelTraits>
	static void PerformShrinking(TArray<PixelType>& InOutPixels, int32& ImageWidth, int32& ImageHeight, const PixelType& BackgroundColor)
	{
		PixelType* Current = InOutPixels.GetData();

		// We can hopefully skip the entire smearing process if there is a single
		// non-background color in the entire array since smearing that completely
		// would lead to a monochome output.
		PixelType SingleColor = BackgroundColor;
		bool   bHasSingleColor = true;
		bool bFoundSingleColor = false;
		for (int32 Index = 0, Num = InOutPixels.Num(); Index < Num; ++Index)
		{
			const PixelType Color = Current[Index];
			if (!PixelTraits::ArePixelsEqual(Color, BackgroundColor))
			{
				if (!bFoundSingleColor)
				{
					// This is the first time we stumble on a color other than background color, keep it.
					SingleColor = Color;
					bFoundSingleColor = true;
				}
				// Compare with the known non-background color
				else if (!PixelTraits::ArePixelsEqual(SingleColor, Color))
				{
					bHasSingleColor = false;
					break;
				}
			}
		}

		// Shrink to a single texel
		if (bHasSingleColor)
		{
			InOutPixels.SetNum(1);
			ImageWidth = ImageHeight = 1;
			Current = InOutPixels.GetData();

			InOutPixels[0] = SingleColor;
		}
	}

	template <typename PixelType, typename PixelTraits>
	static void PerformUVBorderSmear(TArray<PixelType>& InOutPixels, int32& ImageWidth, int32& ImageHeight, int32 MaxIterations, const PixelType& BackgroundColor)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialBakingHelpers::PerformUVBorderSmear)

		check(InOutPixels.Num() == ImageWidth*ImageHeight);

		// No smearing needed for a single pixel
		if (ImageWidth * ImageHeight == 1)
		{
			return;
		}

		const int32 PaddedImageWidth = ImageWidth + 2;
		const int32 PaddedImageHeight = ImageHeight + 2;

		TArray<uint32> RowsSwap1;
		TArray<uint32> RowsSwap2;
		TArray<uint32>* CurrentRowsLeft = &RowsSwap1;
		TArray<uint32>* NextRowsLeft = &RowsSwap2;

		//
		// Create a copy of the image with a 1 pixel background color border around the edge.
		// This avoids needing to bounds check in inner loops.
		//

		TArray<PixelType> ScratchBuffer;
		ScratchBuffer.SetNumUninitialized(PaddedImageWidth*PaddedImageHeight);
		PixelType* Scratch = ScratchBuffer.GetData();

		// Set top and bottom bordering pixels to background color
		for (int32 X = 0; X < PaddedImageWidth; ++X)
		{
			Scratch[X] = BackgroundColor;
			Scratch[(PaddedImageHeight - 1) * PaddedImageWidth + X] = BackgroundColor;
		}

		PixelType* Current = InOutPixels.GetData();

		// Set left and right border pixels to background color and copy image data into rows
		for (int32 Y = 1; Y <= ImageHeight; ++Y)
		{
			const int32 YOffset = Y * PaddedImageWidth;
			Scratch[YOffset] = BackgroundColor;
			FMemory::Memcpy(&Scratch[YOffset + 1], &Current[(Y - 1) * ImageWidth], ImageWidth * sizeof(PixelType));
			Scratch[YOffset + ImageWidth + 1] = BackgroundColor;
		}

		//
		// Find our initial workset of all rows that have background colored pixels bordering non-background pixels.
		// Also find all rows that have zero background colored pixels - these will never be added to the workset.
		//

		TArray<bool> RowCompleted;
		RowCompleted.SetNumZeroed(PaddedImageHeight);

		// Set border rows to start completed
		RowCompleted[0] = true;
		RowCompleted[PaddedImageHeight - 1] = true;

		bool bHasAnyData = false;
		for (int32 Y = 1; Y <= ImageHeight; ++Y)
		{
			bool bHasBackground = false;
			bool bBordersNonBackground = false;
			const int32 YOffset = Y * PaddedImageWidth;
			for (int32 X = 1; X <= ImageWidth; ++X)
			{
				if (PixelTraits::ArePixelsEqual(Scratch[YOffset + X], BackgroundColor))
				{
					bHasBackground = true;
					if (HasBorderingPixel<PixelType, PixelTraits>(Scratch, X, Y, PaddedImageWidth, PaddedImageHeight, BackgroundColor))
					{
						bBordersNonBackground = true;
						break;
					}
				}
			}

			if (!bHasBackground)
			{
				bHasAnyData = true;
				RowCompleted[Y] = true;
			}
			else if (bBordersNonBackground)
			{
				bHasAnyData = true;
				CurrentRowsLeft->Add(Y);
			}
		}

		// early-out if no valid pixels were found.
		if (!bHasAnyData)
		{
			FMemory::Memzero(InOutPixels.GetData(), ImageWidth * ImageHeight * sizeof(PixelType));
			return;
		}

		// Early out if all pixels were valid.
		if (CurrentRowsLeft->Num() == 0)
		{
			return;
		}

		TArray<uint32> RowRemainingPixels;
		RowRemainingPixels.SetNumZeroed(PaddedImageHeight);

		const int32 MaxThreads = FPlatformProcess::SupportsMultithreading() ? FPlatformMisc::NumberOfCoresIncludingHyperthreads() : 1;

		// A float average can equal the background sentinel, so filling is not guaranteed to make progress.
		const int32 LastIteration = MaxIterations > 0 ? MaxIterations : FMath::Max(ImageWidth, ImageHeight) - 1;
		int32 LoopCount = 0;
		while (CurrentRowsLeft->Num() && LoopCount <= LastIteration)
		{
			const int32 NumThreads = FMath::Min(CurrentRowsLeft->Num(), MaxThreads);
			const int32 LinesPerThread = FMath::CeilToInt((float)CurrentRowsLeft->Num() / (float)NumThreads);

			// split up rows that still have background colored pixels amongst threads
			ParallelFor(NumThreads, [ImageWidth, PaddedImageWidth, PaddedImageHeight, Current, Scratch, CurrentRowsLeft, LinesPerThread, &RowRemainingPixels, BackgroundColor](int32 ThreadIndex)
			{
				const int32 StartY = ThreadIndex*LinesPerThread;
				const int32 EndY = FMath::Min((ThreadIndex + 1) * LinesPerThread, CurrentRowsLeft->Num());

				for (int32 Index = StartY; Index < EndY; Index++)
				{
					const int32 Y = (*CurrentRowsLeft)[Index];
					RowRemainingPixels[Index] = 0;

					int32 PixelIndex = (Y - 1) * ImageWidth;
					for (int32 X = 1; X <= ImageWidth; X++)
					{
						PixelType& Color = Current[PixelIndex++];
						if (PixelTraits::ArePixelsEqual(Color, BackgroundColor))
						{
							const PixelType SampledColor = BoxBlurSample<PixelType, PixelTraits>(Scratch, X, Y, PaddedImageWidth, PaddedImageHeight, BackgroundColor);
							// If it's a valid pixel
							if (!PixelTraits::ArePixelsEqual(SampledColor, BackgroundColor))
							{
								Color = SampledColor;
							}
							else
							{
								RowRemainingPixels[Index]++;
							}
						}
					}
				}
			});

			// Mark all completed rows and copy data between buffers
			const int32 RowMemorySize = ImageWidth * sizeof(PixelType);
			for (int32 RowIndex = 0; RowIndex < CurrentRowsLeft->Num(); ++RowIndex)
			{
				const int32 Y = (*CurrentRowsLeft)[RowIndex];
				if (!RowRemainingPixels[RowIndex])
				{
					RowCompleted[Y] = true;
				}
				FMemory::Memcpy(&Scratch[Y * PaddedImageWidth + 1], &Current[(Y - 1) * ImageWidth], RowMemorySize);
			}

			// Find the next set of rows to process.
			// This will be our current rows that haven't completed, plus any bordering rows that haven't been marked completed.
			NextRowsLeft->SetNum(0, EAllowShrinking::No);
			{
				int32 PreviousY = -1;
				for (int32 RowIndex = 0; RowIndex < CurrentRowsLeft->Num(); ++RowIndex)
				{
					const int32 Y = (*CurrentRowsLeft)[RowIndex];
					if (!RowCompleted[Y - 1] && PreviousY < Y - 1)
					{
						PreviousY = Y - 1;
						NextRowsLeft->Add(Y - 1);
					}
					if (PreviousY < Y && !RowCompleted[Y] && RowRemainingPixels[RowIndex])
					{
						PreviousY = Y;
						NextRowsLeft->Add(Y);
					}
					if (!RowCompleted[Y + 1])
					{
						PreviousY = Y + 1;
						NextRowsLeft->Add(Y + 1);
					}
				}
			}

			// Swap rows left buffers
			{
				TArray<uint32>* Temp = NextRowsLeft;
				NextRowsLeft = CurrentRowsLeft;
				CurrentRowsLeft = Temp;
			}

			LoopCount++;
		}

		// If we finished before replacing all pixels, replace the remaining pixels with black.
		for (int32 Index = 0; Index < CurrentRowsLeft->Num(); Index++)
		{
			const int32 Y = (*CurrentRowsLeft)[Index];

			int32 PixelIndex = (Y - 1) * ImageWidth;
			for (int32 X = 1; X <= ImageWidth; X++)
			{
				PixelType& Color = Current[PixelIndex++];
				if (PixelTraits::ArePixelsEqual(Color, BackgroundColor))
				{
					Color = PixelTraits::UnfilledPixel();
				}
			}
		}
	}
}

void FMaterialBakingHelpers::PerformUVBorderSmear(TArray<FColor>& InOutPixels, int32 ImageWidth, int32 ImageHeight, int32 MaxIterations, FColor BackgroundColor)
{
	FMaterialBakingHelpersImpl::PerformUVBorderSmear<FColor, FMaterialBakingHelpersImpl::FColorPixelTraits>(InOutPixels, ImageWidth, ImageHeight, MaxIterations, BackgroundColor);
}

void FMaterialBakingHelpers::PerformShrinking(TArray<FColor>& InOutPixels, int32& InOutImageWidth, int32& InOutImageHeight, FColor BackgroundColor)
{
	FMaterialBakingHelpersImpl::PerformShrinking<FColor, FMaterialBakingHelpersImpl::FColorPixelTraits>(InOutPixels, InOutImageWidth, InOutImageHeight, BackgroundColor);
}

void FMaterialBakingHelpers::PerformUVBorderSmearAndShrink(TArray<FColor>& InOutPixels, int32& InOutImageWidth, int32& InOutImageHeight, FColor BackgroundColor)
{
	FMaterialBakingHelpersImpl::PerformShrinking<FColor, FMaterialBakingHelpersImpl::FColorPixelTraits>(InOutPixels, InOutImageWidth, InOutImageHeight, BackgroundColor);

	const int32 DefaultMaxIteration = -1; // Perform smearing over the whole image
	FMaterialBakingHelpersImpl::PerformUVBorderSmear<FColor, FMaterialBakingHelpersImpl::FColorPixelTraits>(InOutPixels, InOutImageWidth, InOutImageHeight, DefaultMaxIteration, BackgroundColor);
}

void FMaterialBakingHelpers::PerformUVBorderSmear(TArray<FFloat16Color>& InOutPixels, int32 ImageWidth, int32 ImageHeight, int32 MaxIterations, FFloat16Color BackgroundColor)
{
	FMaterialBakingHelpersImpl::PerformUVBorderSmear<FFloat16Color, FMaterialBakingHelpersImpl::FFloat16ColorPixelTraits>(InOutPixels, ImageWidth, ImageHeight, MaxIterations, BackgroundColor);
}

void FMaterialBakingHelpers::PerformShrinking(TArray<FFloat16Color>& InOutPixels, int32& InOutImageWidth, int32& InOutImageHeight, FFloat16Color BackgroundColor)
{
	FMaterialBakingHelpersImpl::PerformShrinking<FFloat16Color, FMaterialBakingHelpersImpl::FFloat16ColorPixelTraits>(InOutPixels, InOutImageWidth, InOutImageHeight, BackgroundColor);
}

void FMaterialBakingHelpers::PerformUVBorderSmearAndShrink(TArray<FFloat16Color>& InOutPixels, int32& InOutImageWidth, int32& InOutImageHeight, FFloat16Color BackgroundColor)
{
	FMaterialBakingHelpersImpl::PerformShrinking<FFloat16Color, FMaterialBakingHelpersImpl::FFloat16ColorPixelTraits>(InOutPixels, InOutImageWidth, InOutImageHeight, BackgroundColor);

	const int32 DefaultMaxIteration = -1;
	FMaterialBakingHelpersImpl::PerformUVBorderSmear<FFloat16Color, FMaterialBakingHelpersImpl::FFloat16ColorPixelTraits>(InOutPixels, InOutImageWidth, InOutImageHeight, DefaultMaxIteration, BackgroundColor);
}
