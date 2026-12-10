// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "DSP/BlockIIRFilterTraits.h"
#include "Math/VectorRegister.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{
	// Processes a second-order filter 6 samples at a time as a single 8x8 matrix-vector multiply over
	// [6 inputs, 2 state values] -> [6 outputs, 2 state values].
	class FBlockIIRMatrix
	{
	public:
		static constexpr int32 BlockSize = 6;

		// Builds the matrix by running the filter recursion. Step advances the state (S1, S2) by one sample with
		// input X and returns the output.
		UE_API void Build(TFunctionRef<double(double& S1, double& S2, double X)> Step);

		// Processes NumBlocks whole blocks of one channel. Sample i is read from In[i * Stride] and written to
		// Out[i * Stride]. In and Out may be the same buffer.
		UE_API void ProcessBlocks(FBlockIIRState& InOutState, const float* In, float* Out, int32 NumBlocks, int32 Stride) const;

	private:
		// Column-major 8x8 matrix, split into rows 0-3 (Lo) and rows 4-7 (Hi).
		// Columns 0-5 are the inputs, columns 6-7 are S1 and S2. Rows 0-5 are the outputs, rows 6-7 are S1' and S2'.
		// Lo omits input columns 4 and 5, which are zero by causality: its slots hold columns 0, 1, 2, 3, 6, 7.
		VectorRegister4Float ColumnsLo[6];
		VectorRegister4Float ColumnsHi[BlockSize + 2];

		// Low-order parts of the state-to-state entries (lanes 2-3 of ColumnsHi[6] and ColumnsHi[7]).
		VectorRegister4Float StateResidual[2];
	};

	// Optional helpers for traits of Direct Form I filters, which can use Transposed Direct Form II as their
	// two-value state.
	namespace BlockIIR
	{
		// Second-order IIR coefficients, normalized so that a0 == 1:
		// y(n) = B0*x(n) + B1*x(n-1) + B2*x(n-2) - A1*y(n-1) - A2*y(n-2)
		struct FCoefficients
		{
			float B0 = 1.0f;
			float B1 = 0.0f;
			float B2 = 0.0f;
			float A1 = 0.0f;
			float A2 = 0.0f;
		};

		// One sample of Transposed Direct Form II: y = B0*x + S1;  S1' = B1*x - A1*y + S2;  S2' = B2*x - A2*y
		inline double ProcessOneSampleTransposed(const FCoefficients& C, double& S1, double& S2, double X)
		{
			const double Y = double(C.B0) * X + S1;
			S1 = double(C.B1) * X - double(C.A1) * Y + S2;
			S2 = double(C.B2) * X - double(C.A2) * Y;
			return Y;
		}

		// Converts Direct Form I history (previous inputs XZ1, XZ2 and previous outputs YZ1, YZ2) to TDF-II state.
		inline FBlockIIRState DirectForm1ToTransposedState(const FCoefficients& C, float XZ1, float XZ2, float YZ1, float YZ2)
		{
			FBlockIIRState State;
			State.S1 = C.B1 * XZ1 + C.B2 * XZ2 - C.A1 * YZ1 - C.A2 * YZ2;
			State.S2 = C.B2 * XZ1 - C.A2 * YZ1;
			return State;
		}
	}

	// Optimized processing path for an existing second-order filter. The filter keeps owning its design and state;
	// this object caches the block matrix and rebuilds it whenever the filter's design changes. Output matches the
	// filter's own processing up to rounding. Include the filter's header for its traits specialization.
	template<typename FilterType, typename TraitsType = TBlockIIRFilterTraits<FilterType>>
		requires CBlockIIRFilterTraits<FilterType, TraitsType>
	class TBlockIIRFilter
	{
	public:
		// Process a mono buffer or an interleaved buffer of multichannel audio
		void ProcessAudio(FilterType& Filter, const float* InBuffer, const int32 InNumSamples, float* OutBuffer)
		{
			if (!TraitsType::IsEnabled(Filter))
			{
				return;
			}

			const int32 NumChannels = TraitsType::GetNumChannels(Filter);
			if (NumChannels <= 0)
			{
				return;
			}

			const int32 NumFrames = InNumSamples / NumChannels;
			if (NumFrames >= FBlockIIRMatrix::BlockSize)
			{
				UpdateMatrix(Filter);
			}

			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				ProcessChannel(Filter, Channel, InBuffer + Channel, OutBuffer + Channel, NumFrames, NumChannels);
			}
		}

		// Process a non-interleaved buffer of multichannel audio
		void ProcessAudio(FilterType& Filter, const float* const* InBuffers, const int32 InNumFrames, float* const* OutBuffers)
		{
			if (!TraitsType::IsEnabled(Filter))
			{
				return;
			}

			const int32 NumChannels = TraitsType::GetNumChannels(Filter);
			if (NumChannels <= 0)
			{
				return;
			}

			if (InNumFrames >= FBlockIIRMatrix::BlockSize)
			{
				UpdateMatrix(Filter);
			}

			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				ProcessChannel(Filter, Channel, InBuffers[Channel], OutBuffers[Channel], InNumFrames, 1);
			}
		}

	private:
		void UpdateMatrix(const FilterType& Filter)
		{
			FBlockIIRFilterDesign Design = TraitsType::GetFilterDesign(Filter);
			checkf(!Design.IsEmpty(), TEXT("Block IIR filter traits must return a non-empty design"));
			if (Design != CachedDesign)
			{
				Matrix.Build([&Filter](double& S1, double& S2, double X)
				{
					return TraitsType::ProcessOneSample(Filter, S1, S2, X);
				});
				CachedDesign = MoveTemp(Design);
			}
		}

		void ProcessChannel(FilterType& Filter, int32 Channel, const float* In, float* Out, int32 NumFrames, int32 Stride)
		{
			const int32 NumBlocks = NumFrames / FBlockIIRMatrix::BlockSize;
			const int32 NumBlockFrames = NumBlocks * FBlockIIRMatrix::BlockSize;

			if (NumBlocks > 0)
			{
				const int32 Last = (NumBlockFrames - 1) * Stride;
				const int32 SecondLast = (NumBlockFrames - 2) * Stride;

				// Read the inputs before processing since In may equal Out.
				FBlockIIRHistory History;
				History.X1 = In[Last];
				History.X2 = In[SecondLast];

				FBlockIIRState State = TraitsType::GetState(Filter, Channel);
				Matrix.ProcessBlocks(State, In, Out, NumBlocks, Stride);

				History.Y1 = Out[Last];
				History.Y2 = Out[SecondLast];
				TraitsType::SetState(Filter, Channel, State, History);
			}

			if (NumBlockFrames < NumFrames)
			{
				const int32 Offset = NumBlockFrames * Stride;
				TraitsType::ProcessUnoptimized(Filter, Channel, In + Offset, Out + Offset, NumFrames - NumBlockFrames, Stride);
			}
		}

		FBlockIIRMatrix Matrix;
		// Empty until the first matrix build; valid filter designs are always non-empty.
		FBlockIIRFilterDesign CachedDesign;
	};
}

#undef UE_API
