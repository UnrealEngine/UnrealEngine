// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/BlockIIRFilter.h"

namespace Audio
{
	namespace BlockIIRFilterPrivate
	{
		constexpr int32 BlockSize = FBlockIIRMatrix::BlockSize;

		template<bool bContiguous>
		void ProcessBlocksInternal(
			const VectorRegister4Float (&ColumnsLo)[6],
			const VectorRegister4Float (&ColumnsHi)[BlockSize + 2],
			const VectorRegister4Float (&StateResidual)[2],
			FBlockIIRState& InOutState,
			const float* In,
			float* Out,
			int32 NumBlocks,
			int32 Stride)
		{
			const int32 BlockStride = BlockSize * Stride;

			VectorRegister4Float S1 = VectorSetFloat1(InOutState.S1);
			VectorRegister4Float S2 = VectorSetFloat1(InOutState.S2);

			for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
			{
				// Load all inputs before any store so in-place processing is safe.
				const VectorRegister4Float X0 = VectorLoadFloat1(In);
				const VectorRegister4Float X1 = VectorLoadFloat1(In + Stride);
				const VectorRegister4Float X2 = VectorLoadFloat1(In + 2 * Stride);
				const VectorRegister4Float X3 = VectorLoadFloat1(In + 3 * Stride);
				const VectorRegister4Float X4 = VectorLoadFloat1(In + 4 * Stride);
				const VectorRegister4Float X5 = VectorLoadFloat1(In + 5 * Stride);

				// Rows 0-3 of columns 4 and 5 are zero by causality, so they are skipped.
				VectorRegister4Float Lo = VectorMultiply(X0, ColumnsLo[0]);
				Lo = VectorMultiplyAdd(X1, ColumnsLo[1], Lo);
				Lo = VectorMultiplyAdd(X2, ColumnsLo[2], Lo);
				Lo = VectorMultiplyAdd(X3, ColumnsLo[3], Lo);

				VectorRegister4Float Hi = VectorMultiply(X0, ColumnsHi[0]);
				Hi = VectorMultiplyAdd(X1, ColumnsHi[1], Hi);
				Hi = VectorMultiplyAdd(X2, ColumnsHi[2], Hi);
				Hi = VectorMultiplyAdd(X3, ColumnsHi[3], Hi);
				Hi = VectorMultiplyAdd(X4, ColumnsHi[4], Hi);
				Hi = VectorMultiplyAdd(X5, ColumnsHi[5], Hi);

				Lo = VectorMultiplyAdd(S1, ColumnsLo[4], Lo);
				Lo = VectorMultiplyAdd(S2, ColumnsLo[5], Lo);

				// Hi carries the next state, so its state terms are summed as a tree to keep the block-to-block
				// dependency chain three operations deep.
				const VectorRegister4Float HiS1 = VectorMultiplyAdd(S1, ColumnsHi[6], Hi);
				const VectorRegister4Float HiS2 = VectorMultiply(S2, ColumnsHi[7]);
				const VectorRegister4Float HiResidual = VectorMultiplyAdd(S1, StateResidual[0], VectorMultiply(S2, StateResidual[1]));
				Hi = VectorAdd(VectorAdd(HiS1, HiS2), HiResidual);

				if constexpr (bContiguous)
				{
					VectorStore(Lo, Out);
				}
				else
				{
					VectorStoreFloat1(Lo, Out);
					VectorStoreFloat1(VectorReplicate(Lo, 1), Out + Stride);
					VectorStoreFloat1(VectorReplicate(Lo, 2), Out + 2 * Stride);
					VectorStoreFloat1(VectorReplicate(Lo, 3), Out + 3 * Stride);
				}
				VectorStoreFloat1(Hi, Out + 4 * Stride);
				VectorStoreFloat1(VectorReplicate(Hi, 1), Out + 5 * Stride);

				S1 = VectorReplicate(Hi, 2);
				S2 = VectorReplicate(Hi, 3);

				In += BlockStride;
				Out += BlockStride;
			}

			VectorStoreFloat1(S1, &InOutState.S1);
			VectorStoreFloat1(S2, &InOutState.S2);
		}
	}

	void FBlockIIRMatrix::Build(TFunctionRef<double(double& S1, double& S2, double X)> Step)
	{
		using namespace BlockIIRFilterPrivate;

		constexpr int32 Size = BlockSize + 2;
		double Matrix[Size][Size]; // [Col][Row]

		// Impulse response from zero state. By time invariance, input column J is this response delayed by J samples.
		// ImpulseS1/S2[N] is the state after the impulse has run for N + 1 samples.
		double Impulse[BlockSize];
		double ImpulseS1[BlockSize];
		double ImpulseS2[BlockSize];
		{
			double S1 = 0.0;
			double S2 = 0.0;
			for (int32 N = 0; N < BlockSize; ++N)
			{
				Impulse[N] = Step(S1, S2, N == 0 ? 1.0 : 0.0);
				ImpulseS1[N] = S1;
				ImpulseS2[N] = S2;
			}
		}

		for (int32 Col = 0; Col < BlockSize; ++Col)
		{
			for (int32 Row = 0; Row < BlockSize; ++Row)
			{
				Matrix[Col][Row] = Row >= Col ? Impulse[Row - Col] : 0.0;
			}
			Matrix[Col][BlockSize] = ImpulseS1[BlockSize - 1 - Col];
			Matrix[Col][BlockSize + 1] = ImpulseS2[BlockSize - 1 - Col];
		}

		// State columns: zero input, starting from unit state.
		for (int32 StateIndex = 0; StateIndex < 2; ++StateIndex)
		{
			const int32 Col = BlockSize + StateIndex;
			double S1 = StateIndex == 0 ? 1.0 : 0.0;
			double S2 = StateIndex == 1 ? 1.0 : 0.0;
			for (int32 Row = 0; Row < BlockSize; ++Row)
			{
				Matrix[Col][Row] = Step(S1, S2, 0.0);
			}
			Matrix[Col][BlockSize] = S1;
			Matrix[Col][BlockSize + 1] = S2;
		}

		for (int32 Col = 0; Col < Size; ++Col)
		{
			alignas(16) float Hi[4];
			for (int32 Row = 0; Row < 4; ++Row)
			{
				Hi[Row] = float(Matrix[Col][Row + 4]);
			}
			ColumnsHi[Col] = VectorLoadAligned(Hi);

			// Pack the nonzero Lo columns, omitting input columns 4 and 5.
			if (Col < 4 || Col >= BlockSize)
			{
				alignas(16) float Lo[4];
				for (int32 Row = 0; Row < 4; ++Row)
				{
					Lo[Row] = float(Matrix[Col][Row]);
				}
				const int32 PackedCol = Col < 4 ? Col : Col - 2;
				ColumnsLo[PackedCol] = VectorLoadAligned(Lo);
			}
		}

		// The state-to-state block is the only part of the matrix that feeds back on itself, so rounding it to float
		// moves the effective poles. For poles near z = 1 that shows up as a large gain error. Keep the rounding error
		// of those four entries as a second float term so they are effectively exact.
		for (int32 StateIndex = 0; StateIndex < 2; ++StateIndex)
		{
			const int32 Col = BlockSize + StateIndex;
			const double S1 = Matrix[Col][BlockSize];
			const double S2 = Matrix[Col][BlockSize + 1];
			alignas(16) const float Residual[4] = { 0.0f, 0.0f, float(S1 - double(float(S1))), float(S2 - double(float(S2))) };
			StateResidual[StateIndex] = VectorLoadAligned(Residual);
		}
	}

	void FBlockIIRMatrix::ProcessBlocks(FBlockIIRState& InOutState, const float* In, float* Out, int32 NumBlocks, int32 Stride) const
	{
		using namespace BlockIIRFilterPrivate;

		if (NumBlocks <= 0)
		{
			return;
		}

		if (Stride == 1)
		{
			ProcessBlocksInternal<true>(ColumnsLo, ColumnsHi, StateResidual, InOutState, In, Out, NumBlocks, Stride);
		}
		else
		{
			ProcessBlocksInternal<false>(ColumnsLo, ColumnsHi, StateResidual, InOutState, In, Out, NumBlocks, Stride);
		}
	}
}
