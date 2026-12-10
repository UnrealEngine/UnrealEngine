// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModel/AlbedoSynthesis.h"

#include "Async/ParallelFor.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Math/VectorRegister.h"
#include "Misc/AssertionMacros.h"

// Every formula below keeps the float operations and their order of the reference results (titan's texture model;
// FPSemantics Precise, no contraction). An algebraically equal rewrite (FMath::Lerp, FMA, regrouped sums, a precomputed
// reciprocal) changes output bytes.
namespace UE::TextureSynthesis::LinearModel
{
namespace AlbedoSynthesisPrivate
{
/** The decode scales: float reciprocals, applied after the code is multiplied by the interval. */
constexpr float Scale8 = 1.0f / 255.0f;
constexpr float Scale16 = 1.0f / 65535.0f;

struct FCubicTap
{
	int32 Index[4];
	float Coeff[4];
	/** The unclamped index of tap 1. */
	int32 First;
};

struct FDecodeRange
{
	float Min[3];
	float Interval[3];
};

FDecodeRange MakeDecodeRange(const FColorRange& Range)
{
	FDecodeRange Out;
	Out.Min[0] = Range.Min.X;
	Out.Min[1] = Range.Min.Y;
	Out.Min[2] = Range.Min.Z;
	Out.Interval[0] = Range.Max.X - Range.Min.X;
	Out.Interval[1] = Range.Max.Y - Range.Min.Y;
	Out.Interval[2] = Range.Max.Z - Range.Min.Z;
	return Out;
}

/** The bicubic coefficients (OpenCV, A = -0.75) at the sample position of output pixel OutIndex. */
FCubicTap MakeCubicTap(int32 OutIndex, int32 InSize, int32 OutSize)
{
	const float Position = (static_cast<float>(OutIndex) + 0.5f) * static_cast<float>(InSize) / static_cast<float>(OutSize) - 0.5f;
	const float Floor = FMath::FloorToFloat(Position);
	const int32 First = static_cast<int32>(Floor);
	const float T = Position - Floor;
	constexpr float A = -0.75f;

	FCubicTap Tap;
	Tap.First = First;
	Tap.Coeff[0] = ((A * (T + 1.0f) - 5.0f * A) * (T + 1.0f) + 8.0f * A) * (T + 1.0f) - 4.0f * A;
	Tap.Coeff[1] = ((A + 2.0f) * T - (A + 3.0f)) * T * T + 1.0f;
	Tap.Coeff[2] = ((A + 2.0f) * (1.0f - T) - (A + 3.0f)) * (1.0f - T) * (1.0f - T) + 1.0f;
	Tap.Coeff[3] = 1.0f - Tap.Coeff[0] - Tap.Coeff[1] - Tap.Coeff[2];
	for (int32 Tap4 = 0; Tap4 < 4; ++Tap4)
	{
		Tap.Index[Tap4] = FMath::Max(FMath::Min(First - 1 + Tap4, InSize - 1), 0);
	}
	return Tap;
}

void MakeCubicTaps(int32 InSize, int32 OutSize, FCubicTap* OutTaps)
{
	for (int32 Index = 0; Index < OutSize; ++Index)
	{
		OutTaps[Index] = MakeCubicTap(Index, InSize, OutSize);
	}
}

/** The neutral LF image read in place from the three LF model rows, with the yellow grading applied per value. */
struct FLFSynthesis
{
	const float* Mean = nullptr;
	const float* CoeffV0 = nullptr;
	const float* CoeffV1 = nullptr;
	const float* Mask = nullptr;
	float V0 = 0.0f;
	float V1 = 0.0f;
	bool bYellow = false;
	float Gain[3] = {1.0f, 1.0f, 1.0f};

	FLFSynthesis(const FModelArrays& Arrays, const FVector2f& V, float YellownessLF)
	{
		const int64 NumValues = 3 * static_cast<int64>(Arrays.ResolutionLF) * Arrays.ResolutionLF;
		Mean = Arrays.AlbedoLFModel.GetData();
		CoeffV0 = Mean + NumValues;
		CoeffV1 = CoeffV0 + NumValues;
		Mask = Arrays.YellowMask.GetData();
		V0 = V.X;
		V1 = V.Y;
		// An offset of exactly zero, -0 included, takes the ungraded path.
		bYellow = YellownessLF != 0.0f;
		if (bYellow)
		{
			Gain[0] = 1.0f + 1.2f * YellownessLF;
			Gain[1] = 1.0f + 0.25f * YellownessLF;
			Gain[2] = 1.0f - 2.0f * YellownessLF;
		}
	}

	/** graded^T * (1, v0, v1) at value Index: Eigen's lazy product, (M0 * 1 + M1 * v0) + M2 * v1. */
	FORCEINLINE float Value(int64 Index, int32 Channel) const
	{
		float Coeff = CoeffV0[Index];
		if (bYellow)
		{
			const float Graded = Coeff * Gain[Channel];
			Coeff = Coeff * (1.0f - Mask[Index]) + Graded * Mask[Index];
		}
		return (Mean[Index] + Coeff * V0) + CoeffV1[Index] * V1;
	}
};

template <typename CodeType>
FORCEINLINE float DecodeValue(CodeType Code, const FDecodeRange& Range, int32 Channel, float Scale)
{
	return Range.Min[Channel] + Scale * (static_cast<float>(Code) * Range.Interval[Channel]);
}

/** One value of the vertical pass: ((c0 * q0 + c1 * q1) + c2 * q2) + c3 * q3. */
FORCEINLINE float FilterY(const FCubicTap& Tap, const float* Q0, const float* Q1, const float* Q2, const float* Q3, int32 Index)
{
	return ((Tap.Coeff[0] * Q0[Index] + Tap.Coeff[1] * Q1[Index]) + Tap.Coeff[2] * Q2[Index]) + Tap.Coeff[3] * Q3[Index];
}

/** std::min(x, 1.0f), then std::max(x, 0.0f), then truncation of x * 255; NaN gives 0, as in the vector kernel. */
FORCEINLINE uint8 QuantizeTruncate(float Value)
{
	if (FMath::IsNaN(Value))
	{
		return 0;
	}
	Value = (1.0f < Value) ? 1.0f : Value;
	Value = (Value < 0.0f) ? 0.0f : Value;
	return static_cast<uint8>(Value * 255.0f);
}

/**
 * The per-pixel steps after the LF resize (vertical filter, HF decode and grade, combine, quantize) for one output row,
 * four pixels per iteration. Every lane does the scalar operations in the scalar order: separate multiplies and adds
 * (VectorMultiplyAdd may become an FMA), min then max with the constant first to keep std::min / std::max of a NaN.
 */
struct FRowKernel
{
	int32 Resolution = 0;
	FDecodeRange HFRange;
	float GainHF = 0.0f;
	float Saturation = 0.0f;
	float RednessScale = 0.0f;

	/** The vertical filter of one value of the planar rows Q at Index, or the value itself without a resize. */
	FORCEINLINE float Texture(const FCubicTap* Tap, const float* const Q[4], int32 Index) const
	{
		return Tap ? FilterY(*Tap, Q[0], Q[1], Q[2], Q[3], Index) : Q[0][Index];
	}

	FORCEINLINE void ScalarPixel(const FCubicTap* Tap, const float* const Q[4], const uint8* HFRow, int32 X, FColor& OutPixel) const
	{
		const float Div3 = static_cast<float>(1.0 / 3.0);
		float Texture3[3];
		float HF[3];
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			Texture3[Channel] = Texture(Tap, Q, Channel * Resolution + X);
			HF[Channel] = DecodeValue(HFRow[3 * X + Channel], HFRange, Channel, Scale8);
		}
		// GradeHF: Eigen's Vector3f::sum() adds a0 + (a1 + a2).
		const float Luminance = (HF[0] + (HF[1] + HF[2])) * Div3;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			HF[Channel] = Luminance + (HF[Channel] - Luminance) * Saturation;
		}
		HF[0] *= RednessScale;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			Texture3[Channel] = Texture3[Channel] + GainHF * HF[Channel];
		}
		OutPixel.B = QuantizeTruncate(Texture3[2]);
		OutPixel.G = QuantizeTruncate(Texture3[1]);
		OutPixel.R = QuantizeTruncate(Texture3[0]);
		OutPixel.A = 255;
	}

	/** Tap null: Q[0] is the texture row itself (no resize). Q are planar rows of Resolution values per channel. */
	void Run(const FCubicTap* Tap, const float* const Q[4], const uint8* HFRow, FColor* OutRow) const
	{
		const VectorRegister4Float Zero = VectorZeroFloat();
		const VectorRegister4Float One = VectorSetFloat1(1.0f);
		const VectorRegister4Float Max255 = VectorSetFloat1(255.0f);
		const VectorRegister4Float Div3 = VectorSetFloat1(static_cast<float>(1.0 / 3.0));
		const VectorRegister4Float Scale = VectorSetFloat1(Scale8);
		const VectorRegister4Float GainHFV = VectorSetFloat1(GainHF);
		const VectorRegister4Float SaturationV = VectorSetFloat1(Saturation);
		const VectorRegister4Float RednessV = VectorSetFloat1(RednessScale);
		const VectorRegister4Int ByteMask = VectorIntSet1(0xff);
		const VectorRegister4Int Alpha = VectorIntSet1(static_cast<int32>(0xff000000u));
		VectorRegister4Float Min[3];
		VectorRegister4Float Interval[3];
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			Min[Channel] = VectorSetFloat1(HFRange.Min[Channel]);
			Interval[Channel] = VectorSetFloat1(HFRange.Interval[Channel]);
		}
		VectorRegister4Float Coeff[4];
		for (int32 Tap4 = 0; Tap4 < 4; ++Tap4)
		{
			Coeff[Tap4] = VectorSetFloat1(Tap ? Tap->Coeff[Tap4] : 0.0f);
		}

		const int32 NumVector = Resolution & ~3;
		for (int32 X = 0; X < NumVector; X += 4)
		{
			VectorRegister4Float Texture4[3];
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				const int32 Index = Channel * Resolution + X;
				if (Tap)
				{
					const VectorRegister4Float Sum01 = VectorAdd(VectorMultiply(Coeff[0], VectorLoad(Q[0] + Index)), VectorMultiply(Coeff[1], VectorLoad(Q[1] + Index)));
					const VectorRegister4Float Sum012 = VectorAdd(Sum01, VectorMultiply(Coeff[2], VectorLoad(Q[2] + Index)));
					Texture4[Channel] = VectorAdd(Sum012, VectorMultiply(Coeff[3], VectorLoad(Q[3] + Index)));
				}
				else
				{
					Texture4[Channel] = VectorLoad(Q[0] + Index);
				}
			}

			// Four RGB pixels are 12 codes: (r0 g0 b0 r1) (g1 b1 r2 g2) (b2 r3 g3 b3), split into one register per channel.
			// The SSE VectorLoadByte4 macro casts its argument unparenthesized, so it gets plain pointers.
			const uint8* const Codes0 = HFRow + 3 * X;
			const uint8* const Codes1 = Codes0 + 4;
			const uint8* const Codes2 = Codes0 + 8;
			const VectorRegister4Float C0 = VectorLoadByte4(Codes0);
			const VectorRegister4Float C1 = VectorLoadByte4(Codes1);
			const VectorRegister4Float C2 = VectorLoadByte4(Codes2);
			const VectorRegister4Float R12 = VectorShuffle(C1, C2, 2, 2, 1, 1);
			const VectorRegister4Float G01 = VectorShuffle(C0, C1, 1, 1, 0, 0);
			const VectorRegister4Float G23 = VectorShuffle(C1, C2, 3, 3, 2, 2);
			const VectorRegister4Float B01 = VectorShuffle(C0, C1, 2, 2, 1, 1);
			const VectorRegister4Float Code[3] = {VectorShuffle(C0, R12, 0, 3, 0, 2), VectorShuffle(G01, G23, 0, 2, 0, 2), VectorShuffle(B01, C2, 0, 2, 0, 3)};

			VectorRegister4Float HF[3];
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				HF[Channel] = VectorAdd(Min[Channel], VectorMultiply(Scale, VectorMultiply(Code[Channel], Interval[Channel])));
			}
			const VectorRegister4Float Luminance = VectorMultiply(VectorAdd(HF[0], VectorAdd(HF[1], HF[2])), Div3);
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				HF[Channel] = VectorAdd(Luminance, VectorMultiply(VectorSubtract(HF[Channel], Luminance), SaturationV));
			}
			HF[0] = VectorMultiply(HF[0], RednessV);

			VectorRegister4Int Byte[3];
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				const VectorRegister4Float Combined = VectorAdd(Texture4[Channel], VectorMultiply(GainHFV, HF[Channel]));
				const VectorRegister4Float Clamped = VectorMax(Zero, VectorMin(One, Combined));
				Byte[Channel] = VectorIntAnd(VectorFloatToInt(VectorMultiply(Clamped, Max255)), ByteMask);
			}
			// FColor is B, G, R, A in memory: one little-endian uint32 per pixel.
			const VectorRegister4Int Pixels = VectorIntOr(VectorIntOr(Byte[2], VectorShiftLeftImm(Byte[1], 8)), VectorIntOr(VectorShiftLeftImm(Byte[0], 16), Alpha));
			VectorIntStore(Pixels, OutRow + X);
		}
		for (int32 X = NumVector; X < Resolution; ++X)
		{
			ScalarPixel(Tap, Q, HFRow, X, OutRow[X]);
		}
	}
};

/**
 * The horizontal filter split by phase. With OutSize = Ratio * InSize, output X = Ratio * K + Phase has the tap
 * coefficients of its phase and first tap K + FirstOffset[Phase]; each X is checked against its phase bit for bit, so the
 * vector path only computes what the per-pixel taps would. Pixels outside [Ratio * KBegin, Ratio * KEnd) (clamped taps) and sizes
 * without such a ratio use the per-pixel taps.
 */
struct FPhaseFilter
{
	static constexpr int32 MaxRatio = 16;

	int32 InSize = 0;
	int32 OutSize = 0;
	int32 Ratio = 0;
	int32 KBegin = 0;
	int32 KEnd = 0;
	int32 FirstOffset[MaxRatio] = {};
	float Coeff[MaxRatio][4] = {};

	void Init(const FCubicTap* Taps, int32 InInSize, int32 InOutSize)
	{
		InSize = InInSize;
		OutSize = InOutSize;
		Ratio = 0;
		KBegin = 0;
		KEnd = 0;
		if (InSize <= 0 || OutSize % InSize != 0 || (OutSize / InSize) % 4 != 0 || OutSize / InSize > MaxRatio)
		{
			return;
		}
		const int32 InRatio = OutSize / InSize;
		const int32 Middle = InSize / 2;
		for (int32 Phase = 0; Phase < InRatio; ++Phase)
		{
			const FCubicTap& Template = Taps[InRatio * Middle + Phase];
			FirstOffset[Phase] = Template.First - Middle;
			FMemory::Memcpy(Coeff[Phase], Template.Coeff, sizeof(Template.Coeff));
		}
		const auto IsRegular = [&](int32 K)
		{
			for (int32 Phase = 0; Phase < InRatio; ++Phase)
			{
				const FCubicTap& Tap = Taps[InRatio * K + Phase];
				if (FMemory::Memcmp(Tap.Coeff, Coeff[Phase], sizeof(Tap.Coeff)) != 0 || Tap.First != K + FirstOffset[Phase]
					|| Tap.First - 1 < 0 || Tap.First + 2 > InSize - 1)
				{
					return false;
				}
			}
			return true;
		};
		if (!IsRegular(Middle))
		{
			return;
		}
		KBegin = Middle;
		while (KBegin > 0 && IsRegular(KBegin - 1))
		{
			--KBegin;
		}
		KEnd = Middle + 1;
		while (KEnd < InSize && IsRegular(KEnd))
		{
			++KEnd;
		}
		Ratio = InRatio;
	}

	/** One output value of the per-pixel taps from planar input. */
	static FORCEINLINE float FilterPixel(const FCubicTap& Tap, const float* InPlane, float Offset)
	{
		return (((Tap.Coeff[0] * InPlane[Tap.Index[0]] + Tap.Coeff[1] * InPlane[Tap.Index[1]]) + Tap.Coeff[2] * InPlane[Tap.Index[2]]) + Tap.Coeff[3] * InPlane[Tap.Index[3]]) + Offset;
	}

	/** Planar input (InSize values per channel) to planar output (OutSize values per channel), Offset added last. */
	void Run(const float* InPlanes, const FCubicTap* Taps, const float Offset[3], float* OutPlanes) const
	{
		const int32 VectorKEnd = Ratio > 0 ? KBegin + ((KEnd - KBegin) & ~3) : 0;
		const int32 VectorBegin = Ratio * KBegin;
		const int32 VectorEnd = Ratio * VectorKEnd;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			const float* InPlane = InPlanes + Channel * InSize;
			float* OutPlane = OutPlanes + Channel * OutSize;
			for (int32 X = 0; X < VectorBegin; ++X)
			{
				OutPlane[X] = FilterPixel(Taps[X], InPlane, Offset[Channel]);
			}
			if (VectorEnd > VectorBegin)
			{
				const VectorRegister4Float OffsetV = VectorSetFloat1(Offset[Channel]);
				for (int32 Group = 0; Group < Ratio; Group += 4)
				{
					VectorRegister4Float C[4][4];
					for (int32 Lane = 0; Lane < 4; ++Lane)
					{
						for (int32 Tap4 = 0; Tap4 < 4; ++Tap4)
						{
							C[Lane][Tap4] = VectorSetFloat1(Coeff[Group + Lane][Tap4]);
						}
					}
					for (int32 K = KBegin; K < VectorKEnd; K += 4)
					{
						// Phase vectors: lane J holds output X = Ratio * (K + J) + Group + Lane.
						VectorRegister4Float V[4];
						for (int32 Lane = 0; Lane < 4; ++Lane)
						{
							const float* P = InPlane + K + FirstOffset[Group + Lane] - 1;
							const VectorRegister4Float Sum01 = VectorAdd(VectorMultiply(C[Lane][0], VectorLoad(P)), VectorMultiply(C[Lane][1], VectorLoad(P + 1)));
							const VectorRegister4Float Sum012 = VectorAdd(Sum01, VectorMultiply(C[Lane][2], VectorLoad(P + 2)));
							V[Lane] = VectorAdd(VectorAdd(Sum012, VectorMultiply(C[Lane][3], VectorLoad(P + 3))), OffsetV);
						}
						// Transpose: row J holds X = Ratio * (K + J) + Group .. + 3.
						const VectorRegister4Float T0 = VectorShuffle(V[0], V[1], 0, 1, 0, 1);
						const VectorRegister4Float T1 = VectorShuffle(V[0], V[1], 2, 3, 2, 3);
						const VectorRegister4Float T2 = VectorShuffle(V[2], V[3], 0, 1, 0, 1);
						const VectorRegister4Float T3 = VectorShuffle(V[2], V[3], 2, 3, 2, 3);
						float* Out = OutPlane + Ratio * K + Group;
						VectorStore(VectorShuffle(T0, T2, 0, 2, 0, 2), Out);
						VectorStore(VectorShuffle(T0, T2, 1, 3, 1, 3), Out + Ratio);
						VectorStore(VectorShuffle(T1, T3, 0, 2, 0, 2), Out + 2 * Ratio);
						VectorStore(VectorShuffle(T1, T3, 1, 3, 1, 3), Out + 3 * Ratio);
					}
				}
			}
			for (int32 X = FMath::Max(VectorEnd, VectorBegin); X < OutSize; ++X)
			{
				OutPlane[X] = FilterPixel(Taps[X], InPlane, Offset[Channel]);
			}
		}
	}
};

/** Runs Body(Begin, End, Chunk) over NumChunks contiguous row ranges; the first NumRows % NumChunks ranges have one row more. */
template <typename BodyType>
void ForEachRowRange(int32 NumRows, int32 NumChunks, const BodyType& Body)
{
	const int32 PerChunk = NumRows / NumChunks;
	const int32 Remainder = NumRows % NumChunks;
	const auto RunChunk = [&](int32 Chunk)
	{
		const int32 Begin = Chunk * PerChunk + FMath::Min(Chunk, Remainder);
		const int32 End = Begin + PerChunk + (Chunk < Remainder ? 1 : 0);
		Body(Begin, End, Chunk);
	};
	if (NumChunks <= 1)
	{
		RunChunk(0);
		return;
	}
	ParallelFor(TEXT("TextureSynthesis.LinearModel"), NumChunks, 1, RunChunk);
}

int32 GetNumChunks(int32 NumRows, int32 NumThreads)
{
	return NumThreads > 0 ? FMath::Max(FMath::Min(NumThreads, NumRows), 1) : 1;
}
}

void SynthesizeNeutralAlbedo(const FModelParams& Params, const FModelArrays& Arrays, const FAlbedoRequest& Request, int32 NumThreads, TArrayView<FColor> OutBGRA)
{
	using namespace AlbedoSynthesisPrivate;

	const int32 Resolution = Arrays.Resolution;
	const int32 ResolutionLF = Arrays.ResolutionLF;
	const int32 HFIndex = Request.HFIndex;
	checkSlow(Resolution > 0 && ResolutionLF > 0 && Params.NumAlbedoMaps >= 1);
	checkSlow(HFIndex >= 0 && HFIndex < Arrays.NumCharacters && HFIndex < Params.Characters.Num());
	checkSlow(OutBGRA.Num() == static_cast<int64>(Resolution) * Resolution);
	const FCharacterParams& Character = Params.Characters[HFIndex];
	const FColorRanges& HFRanges = Character.HFRanges.FindChecked(Resolution);
	const int64 NumValuesLF = 3 * static_cast<int64>(ResolutionLF) * ResolutionLF;
	const int64 NumValuesHF = 3 * static_cast<int64>(Resolution) * Resolution;

	const FCalibration& Calibration = Request.Calibration;
	const FLFSynthesis Synthesis(Arrays, Request.V, Calibration.YellownessLF);
	const FDecodeRange LFRange = MakeDecodeRange(Character.LFRanges.Maps[0]);
	const FDecodeRange HFRange = MakeDecodeRange(HFRanges.Maps[0]);
	const uint16* LFCodes = Arrays.AlbedoLF.GetData() + HFIndex * NumValuesLF;
	const uint8* HFCodes = Arrays.AlbedoHF.GetData() + HFIndex * NumValuesHF;
	const float Offset[3] = {Request.SkinTone.X, Request.SkinTone.Y, Request.SkinTone.Z};
	// Equal sizes and a zero offset leave the LF texture as it is (no resize filter).
	const bool bResize = ResolutionLF != Resolution || Offset[0] != 0.0f || Offset[1] != 0.0f || Offset[2] != 0.0f;

	const int32 NumChunks = GetNumChunks(Resolution, NumThreads);
	const int32 RowValuesLF = 3 * ResolutionLF;
	const int32 RowValues = 3 * Resolution;
	constexpr int32 RingRows = 4;
	const int64 ChunkFloats = bResize ? static_cast<int64>(RingRows) * RowValues + RowValuesLF : RowValues;
	// The cubic taps, which serve both passes because the image is square, then per chunk a ring of the four horizontally
	// resized LF rows that the vertical filter reads and one LF row.
	TArray<FCubicTap> TapStorage;
	TapStorage.SetNumUninitialized(bResize ? Resolution : 0);
	TArray64<float> Scratch;
	Scratch.SetNumUninitialized(NumChunks * ChunkFloats);
	FCubicTap* const Taps = TapStorage.GetData();
	float* const ChunkScratch = Scratch.GetData();
	FPhaseFilter PhaseFilter;
	if (bResize)
	{
		MakeCubicTaps(ResolutionLF, Resolution, Taps);
		PhaseFilter.Init(Taps, ResolutionLF, Resolution);
	}

	// Steps 5 to 7: LF texture row = LF + GainLF * complement, planar.
	const float GainLF = Calibration.GainLF;
	const auto MakeLFTextureRow = [&](int32 Y, float* Row)
	{
		const int64 RowStart = static_cast<int64>(Y) * RowValuesLF;
		for (int32 Index = 0; Index < RowValuesLF; Index += 3)
		{
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				const int64 Value = RowStart + Index + Channel;
				const float LF = Synthesis.Value(Value, Channel);
				const float Complement = DecodeValue(LFCodes[Value], LFRange, Channel, Scale16);
				Row[Channel * ResolutionLF + Index / 3] = LF + GainLF * Complement;
			}
		}
	};

	// Steps 8 to 12 per output row: resize (the X pass of each LF row once per chunk, as the taps only move forward),
	// decode and grade HF, combine, quantize to BGRA. The resized rows are planar so that the kernel reads 4 pixels at once.
	FRowKernel Kernel;
	Kernel.Resolution = Resolution;
	Kernel.HFRange = HFRange;
	Kernel.GainHF = Calibration.GainHF;
	Kernel.Saturation = Calibration.SaturationHF;
	Kernel.RednessScale = 1.0f - Calibration.RednessHF;
	ForEachRowRange(Resolution, NumChunks, [&](int32 Begin, int32 End, int32 Chunk)
		{
			float* const Ring = ChunkScratch + static_cast<int64>(Chunk) * ChunkFloats;
			float* const LFRow = Ring + (bResize ? RingRows * RowValues : 0);
			// Rows that the vertical filter reads at one output row lie in four consecutive LF rows, so their ring slots differ.
			int32 RingRow[RingRows] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
			const auto GetResizedRow = [&](int32 Y) -> const float*
			{
				float* const Slot = Ring + (Y % RingRows) * RowValues;
				if (RingRow[Y % RingRows] != Y)
				{
					MakeLFTextureRow(Y, LFRow);
					PhaseFilter.Run(LFRow, Taps, Offset, Slot);
					RingRow[Y % RingRows] = Y;
				}
				return Slot;
			};

			for (int32 Y = Begin; Y < End; ++Y)
			{
				const FCubicTap* Tap = nullptr;
				const float* Q[4] = {};
				if (bResize)
				{
					Tap = &Taps[Y];
					for (int32 Tap4 = 0; Tap4 < 4; ++Tap4)
					{
						Q[Tap4] = GetResizedRow(Tap->Index[Tap4]);
					}
				}
				else
				{
					MakeLFTextureRow(Y, Ring);
					Q[0] = Ring;
				}
				Kernel.Run(Tap, Q, HFCodes + static_cast<int64>(Y) * RowValues, OutBGRA.GetData() + static_cast<int64>(Y) * Resolution);
			}
		});
}
}
