// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WSOLATimeStretcher.h"

#include "Math/UnrealMathUtility.h"
#include "Math/VectorRegister.h"
#include "HAL/UnrealMemory.h"

// Horizontal sum of the four lanes of a SIMD register.
FORCEINLINE float FWSOLATimeStretcher::HorizontalSum(const VectorRegister4Float& V)
{
	float T[4];
	VectorStore(V, T);
	return T[0] + T[1] + T[2] + T[3];
}

// Dst[i] += Src[i] * Mul[i]   (vectorized, scalar tail).
void FWSOLATimeStretcher::MultiplyAddInPlace(float* RESTRICT Dst, const float* RESTRICT Src, const float* RESTRICT Mul, int32 Count)
{
	int32 i = 0;
	const int32 Vecs = Count & ~3;
	for (; i < Vecs; i += 4)
	{
		const VectorRegister4Float D = VectorLoad(Dst + i);
		const VectorRegister4Float S = VectorLoad(Src + i);
		const VectorRegister4Float M = VectorLoad(Mul + i);
		VectorStore(VectorMultiplyAdd(S, M, D), Dst + i);
	}
	for (; i < Count; ++i)
	{
		Dst[i] += Src[i] * Mul[i];
	}
}

// Dst[i] += Src[i]   (vectorized, scalar tail).
FORCEINLINE void FWSOLATimeStretcher::AddInPlace(float* RESTRICT Dst, const float* RESTRICT Src, int32 Count)
{
	int32 i = 0;
	const int32 Vecs = Count & ~3;
	for (; i < Vecs; i += 4)
	{
		VectorStore(VectorAdd(VectorLoad(Dst + i), VectorLoad(Src + i)), Dst + i);
	}
	for (; i < Count; ++i)
	{
		Dst[i] += Src[i];
	}
}

// Returns sum(A*B). Unrolled x4 (independent accumulators) to hide FMA latency instead of
// serializing on one accumulator chain; 4-wide + scalar tail. Called with A==B to get sum(B*B).
FORCEINLINE float FWSOLATimeStretcher::DotProduct(const float* RESTRICT A, const float* RESTRICT B, int32 Count)
{
	VectorRegister4Float D0 = VectorSetFloat1(0.0f), D1 = D0, D2 = D0, D3 = D0;
	int32 i = 0;
	const int32 Vecs = Count & ~15;
	for (; i < Vecs; i += 16)
	{
		D0 = VectorMultiplyAdd(VectorLoad(A + i),      VectorLoad(B + i),      D0);
		D1 = VectorMultiplyAdd(VectorLoad(A + i + 4),  VectorLoad(B + i + 4),  D1);
		D2 = VectorMultiplyAdd(VectorLoad(A + i + 8),  VectorLoad(B + i + 8),  D2);
		D3 = VectorMultiplyAdd(VectorLoad(A + i + 12), VectorLoad(B + i + 12), D3);
	}
	VectorRegister4Float Acc = VectorAdd(VectorAdd(D0, D1), VectorAdd(D2, D3));
	const int32 Vecs4 = Count & ~3;
	for (; i < Vecs4; i += 4)
	{
		Acc = VectorMultiplyAdd(VectorLoad(A + i), VectorLoad(B + i), Acc);
	}
	float Dot = HorizontalSum(Acc);
	for (; i < Count; ++i)
	{
		Dot += A[i] * B[i];
	}
	return Dot;
}

// Sum of squares over [Start, Start+Count) across all channels (vectorized).
float FWSOLATimeStretcher::SumEnergyAcrossChannels(const TArray<Audio::FAlignedFloatBuffer>& Ch, int32 NumCh, int32 Start, int32 Count)
{
	float Total = 0.0f;
	for (int32 c = 0; c < NumCh; ++c)
	{
		const float* RESTRICT B = Ch[c].GetData() + Start;
		VectorRegister4Float Acc = VectorSetFloat1(0.0f);
		int32 i = 0;
		const int32 Vecs = Count & ~3;
		for (; i < Vecs; i += 4)
		{
			const VectorRegister4Float V = VectorLoad(B + i);
			Acc = VectorMultiplyAdd(V, V, Acc);
		}
		float E = HorizontalSum(Acc);
		for (; i < Count; ++i)
		{
			E += B[i] * B[i];
		}
		Total += E;
	}
	return Total;
}

// Grow (never shrink) a buffer so it has at least RequiredNum elements.
FORCEINLINE void FWSOLATimeStretcher::EnsureNum(Audio::FAlignedFloatBuffer& Buffer, int32 RequiredNum)
{
	if (Buffer.Num() < RequiredNum)
	{
		Buffer.AddUninitialized(RequiredNum - Buffer.Num());
	}
}

void FWSOLATimeStretcher::Initialize(int32 InSampleRate, int32 InNumChannels, int32 InNumPassthroughChannels)
{
	check(InSampleRate > 0);
	check(InNumChannels >= 1);

	SampleRate = InSampleRate;
	NumChannels = InNumChannels;
	// >= 1 processed channel; the rest of the trailing channels are copy-only.
	NumPassthroughChannels = FMath::Clamp(InNumPassthroughChannels, 0, InNumChannels - 1);
	NumProcessChannels = NumChannels - NumPassthroughChannels;

	// Even window so Hs = N/2 gives 50% overlap (Hann is COLA); ratio-independent.
	int32 N = FMath::RoundToInt((WindowMs / 1000.0f) * SampleRate);
	N = FMath::Max(N, MinWindow);
	N &= ~1;

	WindowSize = N;
	SynthesisHop = N / 2;
	OverlapLength = WindowSize - SynthesisHop;
	ToleranceSamples = FMath::Max(1, FMath::RoundToInt((ToleranceMs / 1000.0f) * SampleRate));
	// Onset windows; OnsetHistorySamples also sets the min retained input history.
	OnsetEnvSamples = FMath::Max(16, FMath::RoundToInt((TransientEnvMs / 1000.0f) * SampleRate));
	OnsetHistorySamples = 6 * OnsetEnvSamples;
	// Onset thresholds (constant; precomputed so DetectTransient avoids a per-call Pow).
	OnsetPowerRatio = FMath::Pow(10.0f, TransientRatioDb / 10.0f); // dB -> power ratio.
	OnsetFloorDensity = 1.0e-5f * static_cast<float>(NumProcessChannels); // matches CurDensity's channel count.

	// Periodic Hann (sums to a constant at 50% overlap).
	HannWindow.SetNumUninitialized(WindowSize);
	{
		float* RESTRICT W = HannWindow.GetData();
		const float Scale = 2.0f * PI / static_cast<float>(WindowSize);
		for (int32 i = 0; i < WindowSize; ++i)
		{
			W[i] = 0.5f * (1.0f - FMath::Cos(Scale * static_cast<float>(i)));
		}
	}

	// Input history for ALL channels (passthrough needs its source); OLA state only for processed.
	InputCh.SetNum(NumChannels);
	for (int32 c = 0; c < NumChannels; ++c)
	{
		InputCh[c].Reset();
	}
	OlaAccum.SetNum(NumProcessChannels);
	Template.SetNum(NumProcessChannels);
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		OlaAccum[c].SetNumZeroed(WindowSize);
		Template[c].SetNumZeroed(OverlapLength);
	}

	OlaWeight.SetNumZeroed(WindowSize);
	OutFifo.Reset();
	InMap.Reset();

	ScratchChannelPtrs.SetNumUninitialized(NumChannels);
	TemplateEnergy.SetNumZeroed(NumProcessChannels);

	// Per-channel candidate-energy prefix scratch: one entry per sample in the widest possible
	// search span [Nominal-Tol, Nominal+Tol+L), plus the leading zero. Reused every frame.
	SearchPrefixStride = 2 * ToleranceSamples + OverlapLength + 1;
	SearchEnergyPrefix.SetNumUninitialized(NumProcessChannels * SearchPrefixStride);

	ValidInputFrames = 0;
	InputReadPos = 0.0;
	OutReadOffset = 0;
	OutWritePos = 0;
	InMapReadOffset = 0;
	InMapWritePos = 0;
	NominalInputPos = 0.0;
	DrainLimitFrames = 0x7fffffff;
	LastProcessedP = 0;
	bHaveTemplate = false;
	TransientGuardUntil = 0;
	TransientDebt = 0.0;
	SpeedRatio = FMath::Clamp(SpeedRatio, MinRatio, MaxRatio);
}

void FWSOLATimeStretcher::SetSpeedRatio(float InRatio)
{
	SpeedRatio = FMath::Clamp(InRatio, MinRatio, MaxRatio);
}

void FWSOLATimeStretcher::PushFrames(const float* InInterleaved, int32 InNumFrames)
{
	check(IsInitialized());
	if (InNumFrames <= 0)
	{
		return;
	}
	check(InInterleaved != nullptr);

	const int32 Base = ValidInputFrames;

	// Deinterleave into planar per-channel buffers (contiguous == SIMD friendly).
	for (int32 c = 0; c < NumChannels; ++c)
	{
		EnsureNum(InputCh[c], Base + InNumFrames);
		float* RESTRICT Dst = InputCh[c].GetData() + Base;
		const float* RESTRICT Src = InInterleaved + c;
		for (int32 f = 0; f < InNumFrames; ++f)
		{
			Dst[f] = Src[f * NumChannels];
		}
	}
	ValidInputFrames += InNumFrames;

	ProcessAvailable(/*bDraining=*/false);
}

void FWSOLATimeStretcher::ProcessAvailable(bool bDraining)
{
	// Full lookahead when live (every frame gets a full search); draining needs only the window.
	const int32 Needed = bDraining ? WindowSize : (WindowSize + ToleranceSamples);

	// DrainLimitFrames stops the drain at the last real frame (frames inside the zero pad = silence).
	while (static_cast<int32>(FMath::FloorToDouble(InputReadPos)) + Needed <= ValidInputFrames &&
		   static_cast<int32>(FMath::FloorToDouble(InputReadPos)) < DrainLimitFrames)
	{
		ProcessOneFrame();
	}

	// Compaction shifts InputReadPos; skip while draining (a bounded pass before a full reset).
	if (!bDraining)
	{
		CompactInput();
	}
}

void FWSOLATimeStretcher::ProcessOneFrame()
{
	const int32 Nominal = static_cast<int32>(FMath::FloorToDouble(InputReadPos));

	// Preserve an upcoming onset (only when slowing). Skipped while debt is large so the
	// outstanding debt stays bounded (see the jump/repay logic below).
	int32 OnsetFrame = 0;
	const bool bTransient = bPreserveTransients && SpeedRatio < 1.0f && Nominal >= TransientGuardUntil &&
		TransientDebt < static_cast<double>(WindowSize) &&
		DetectTransient(Nominal, Nominal + WindowSize, OnsetFrame);

	int32 P;
	if (bTransient)
	{
		// Center the onset in the window (Hann peak) so it is not attenuated.
		P = FMath::Clamp(OnsetFrame - SynthesisHop, 0, ValidInputFrames - WindowSize);
	}
	else
	{
		// Search for the best-matching offset. Suppressed (delta 0) on the first frame and
		// inside the post-transient guard, so a just-preserved onset is not re-grabbed.
		const bool bSearch = bHaveTemplate && Nominal >= TransientGuardUntil;
		const int32 Delta = bSearch ? FindBestOffset(Nominal) : 0;
		P = FMath::Clamp(Nominal + Delta, 0, ValidInputFrames - WindowSize);
	}

	// Window + overlap-add the frame (processed channels; passthrough copied at emit).
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		MultiplyAddInPlace(OlaAccum[c].GetData(), InputCh[c].GetData() + P, HannWindow.GetData(), WindowSize);
	}
	AddInPlace(OlaWeight.GetData(), HannWindow.GetData(), WindowSize);

	LastProcessedP = P;
	EmitSynthesisHop(P);

	// Next frame's reference = this frame's continuation (input at P + Hs); cache its
	// per-channel energy for the NCC normalization.
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		float* RESTRICT Tmpl = Template[c].GetData();
		FMemory::Memcpy(Tmpl, InputCh[c].GetData() + P + SynthesisHop, OverlapLength * sizeof(float));
		TemplateEnergy[c] = DotProduct(Tmpl, Tmpl, OverlapLength); // self-dot == sum of squares.
	}
	bHaveTemplate = true;

	const double Ha = static_cast<double>(SynthesisHop) * static_cast<double>(SpeedRatio);
	if (bTransient)
	{
		// Jump past the onset (emit it once), banking the excess advance as debt. Guard
		// must outreach the tolerance so a later search can't pull the onset back in.
		const double NewPos = static_cast<double>(P + SynthesisHop);
		TransientDebt += (NewPos - InputReadPos) - Ha;
		InputReadPos = NewPos;
		TransientGuardUntil = (P + SynthesisHop) + FMath::Max(SynthesisHop, ToleranceSamples);
	}
	else
	{
		// Advance one hop, repaying debt gradually (bounded to +/-DebtRepayFraction*Ha so the
		// advance stays positive and the local rate change is gentle). Fractional = exact timing.
		const double MaxPayback = Ha * static_cast<double>(DebtRepayFraction);
		const double Payback = FMath::Clamp(TransientDebt, -MaxPayback, MaxPayback);
		double Advance = Ha - Payback;
		if (Advance < 0.0)
		{
			Advance = 0.0;
		}
		TransientDebt -= (Ha - Advance);
		InputReadPos += Advance;
	}
}

// score = sum_c dot_c / sqrt(E_template_c * E_candidate_c); per-channel normalization keeps every
// channel in phase. Candidate energy is an O(1) read from the prefix sums (Base = prefix origin).
float FWSOLATimeStretcher::ScoreOffset(int32 Pos, int32 Base) const
{
	const int32 m = Pos - Base;
	float Score = 0.0f;
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		const float Dot = DotProduct(Template[c].GetData(), InputCh[c].GetData() + Pos, OverlapLength);
		const double* RESTRICT Pref = SearchEnergyPrefix.GetData() + c * SearchPrefixStride;
		const float Energy = static_cast<float>(Pref[m + OverlapLength] - Pref[m]);
		Score += Dot * FMath::InvSqrt(TemplateEnergy[c] * Energy + Epsilon);
	}
	return Score;
}

int32 FWSOLATimeStretcher::FindBestOffset(int32 Nominal)
{
	// Clamp so every candidate (and the frame it selects) stays in range.
	int32 Lo = -ToleranceSamples;
	if (Nominal + Lo < 0)
	{
		Lo = -Nominal;
	}
	int32 Hi = ToleranceSamples;
	if (Nominal + Hi + WindowSize > ValidInputFrames)
	{
		Hi = ValidInputFrames - WindowSize - Nominal;
	}
	if (Hi < Lo)
	{
		return 0;
	}

	// Prefix sum-of-squares over the candidate span so each lag's normalization energy is an O(1)
	// difference, not an L-re-sum. Base = lowest candidate position; double keeps differences exact.
	const int32 Base = Nominal + Lo;
	const int32 SpanLen = (Hi - Lo) + OverlapLength;
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		const float* RESTRICT X = InputCh[c].GetData() + Base;
		double* RESTRICT Pref = SearchEnergyPrefix.GetData() + c * SearchPrefixStride;
		double Acc = 0.0;
		Pref[0] = 0.0;
		for (int32 k = 0; k < SpanLen; ++k)
		{
			Acc += static_cast<double>(X[k]) * static_cast<double>(X[k]);
			Pref[k + 1] = Acc;
		}
	}

	// Coarse pass every SearchDecimation-th lag (the similarity surface varies on the
	// period scale, so the coarse grid finds the right basin cheaply).
	const int32 Decim = FMath::Max(1, SearchDecimation);
	int32 BestDelta = Lo;
	float BestScore = TNumericLimits<float>::Lowest();
	for (int32 Delta = Lo; Delta <= Hi; Delta += Decim)
	{
		const float Score = ScoreOffset(Nominal + Delta, Base);
		if (Score > BestScore)
		{
			BestScore = Score;
			BestDelta = Delta;
		}
	}

	// Fine pass: refine +/-(Decim-1) around the coarse winner.
	const int32 FineLo = FMath::Max(Lo, BestDelta - (Decim - 1));
	const int32 FineHi = FMath::Min(Hi, BestDelta + (Decim - 1));
	for (int32 Delta = FineLo; Delta <= FineHi; ++Delta)
	{
		if (Delta == BestDelta)
		{
			continue; // already scored in the coarse pass.
		}
		const float Score = ScoreOffset(Nominal + Delta, Base);
		if (Score > BestScore)
		{
			BestScore = Score;
			BestDelta = Delta;
		}
	}

	return BestDelta;
}

bool FWSOLATimeStretcher::DetectTransient(int32 FromFrame, int32 SearchTo, int32& OutOnsetFrame) const
{
	const int32 EnvWin = OnsetEnvSamples;
	const int32 LongWin = OnsetHistorySamples;
	const float PowerRatio = OnsetPowerRatio;     // precomputed in Initialize.
	const float FloorDensity = OnsetFloorDensity; // precomputed in Initialize.

	int32 Start = FMath::Max(FromFrame, LongWin); // need LongWin of preceding history.
	const int32 Limit = FMath::Min(SearchTo, ValidInputFrames - EnvWin);
	const int32 Step = FMath::Max(1, EnvWin / 2);

	for (int32 Pos = Start; Pos <= Limit; Pos += Step)
	{
		// Onset = a sharp jump in short-window energy density over the longer preceding
		// average (a steady/slowly-sweeping tone keeps constant density and won't trigger).
		const float CurDensity = SumEnergyAcrossChannels(InputCh, NumProcessChannels, Pos, EnvWin) / static_cast<float>(EnvWin);
		const float PrevDensity = SumEnergyAcrossChannels(InputCh, NumProcessChannels, Pos - LongWin, LongWin) / static_cast<float>(LongWin);
		if (CurDensity > FloorDensity && CurDensity > PowerRatio * (PrevDensity + Epsilon))
		{
			OutOnsetFrame = Pos;
			return true;
		}
	}
	return false;
}

void FWSOLATimeStretcher::EmitSynthesisHop(int32 ControlSrcPos)
{
	const int32 Hs = SynthesisHop;
	const int32 Tail = WindowSize - Hs; // == Hs

	EnsureNum(OutFifo, OutWritePos + Hs * NumChannels);

	// Input-frame map: one entry per output frame, advancing by the ratio. Absolute in the
	// current stream (CompactInput doesn't touch NominalInputPos); Flush resets it.
	if (InMap.Num() < InMapWritePos + Hs)
	{
		InMap.AddUninitialized(InMapWritePos + Hs - InMap.Num());
	}
	{
		double* RESTRICT Map = InMap.GetData() + InMapWritePos;
		const double Step = static_cast<double>(SpeedRatio);
		for (int32 i = 0; i < Hs; ++i)
		{
			Map[i] = NominalInputPos + static_cast<double>(i) * Step;
		}
		NominalInputPos += static_cast<double>(Hs) * Step;
		InMapWritePos += Hs;
	}

	// Source pointer per channel: OLA accumulator (processed) or raw input at ControlSrcPos (passthrough).
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		ScratchChannelPtrs[c] = OlaAccum[c].GetData();
	}
	for (int32 c = NumProcessChannels; c < NumChannels; ++c)
	{
		ScratchChannelPtrs[c] = InputCh[c].GetData() + ControlSrcPos;
	}

	float* RESTRICT Out = OutFifo.GetData() + OutWritePos;
	const float* RESTRICT Weight = OlaWeight.GetData();

	for (int32 i = 0; i < Hs; ++i)
	{
		const float W = Weight[i];
		const float Inv = (W > Epsilon) ? (1.0f / W) : 0.0f;
		for (int32 c = 0; c < NumProcessChannels; ++c)
		{
			*Out++ = ScratchChannelPtrs[c][i] * Inv;      // normalized OLA.
		}
		for (int32 c = NumProcessChannels; c < NumChannels; ++c)
		{
			*Out++ = ScratchChannelPtrs[c][i];            // control: verbatim.
		}
	}
	OutWritePos += Hs * NumChannels;

	// Slide accumulator + weights left one hop and zero the exposed tail.
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		float* RESTRICT A = OlaAccum[c].GetData();
		FMemory::Memmove(A, A + Hs, Tail * sizeof(float));
		FMemory::Memzero(A + Tail, Hs * sizeof(float));
	}
	FMemory::Memmove(OlaWeight.GetData(), OlaWeight.GetData() + Hs, Tail * sizeof(float));
	FMemory::Memzero(OlaWeight.GetData() + Tail, Hs * sizeof(float));
}

void FWSOLATimeStretcher::CompactInput()
{
	// Drop frames no future frame references, but retain enough history before the cursor
	// for both the search (ToleranceSamples) and the onset detector (OnsetHistorySamples).
	const int32 History = FMath::Max(ToleranceSamples, OnsetHistorySamples);
	int32 KeepFrom = static_cast<int32>(FMath::FloorToDouble(InputReadPos)) - History;
	KeepFrom = FMath::Min(KeepFrom, ValidInputFrames);
	if (KeepFrom <= 0)
	{
		return;
	}

	const int32 Remaining = ValidInputFrames - KeepFrom;
	for (int32 c = 0; c < NumChannels; ++c)
	{
		float* Data = InputCh[c].GetData();
		FMemory::Memmove(Data, Data + KeepFrom, Remaining * sizeof(float));
	}
	ValidInputFrames = Remaining;
	InputReadPos -= static_cast<double>(KeepFrom);
	TransientGuardUntil = FMath::Max(0, TransientGuardUntil - KeepFrom);
	LastProcessedP = FMath::Max(0, LastProcessedP - KeepFrom);
}

void FWSOLATimeStretcher::CompactOutput()
{
	if (OutReadOffset <= 0)
	{
		return;
	}
	if (OutReadOffset >= OutWritePos)
	{
		OutReadOffset = 0;
		OutWritePos = 0;
		InMapReadOffset = 0;
		InMapWritePos = 0;
		return;
	}
	if (OutReadOffset * 2 >= OutWritePos)
	{
		const int32 Remaining = OutWritePos - OutReadOffset;
		float* Data = OutFifo.GetData();
		FMemory::Memmove(Data, Data + OutReadOffset, Remaining * sizeof(float));
		OutWritePos = Remaining;
		OutReadOffset = 0;

		// Compact the parallel input-frame map by the same number of frames.
		const int32 RemFrames = InMapWritePos - InMapReadOffset;
		double* MapData = InMap.GetData();
		FMemory::Memmove(MapData, MapData + InMapReadOffset, RemFrames * sizeof(double));
		InMapWritePos = RemFrames;
		InMapReadOffset = 0;
	}
}

const double* FWSOLATimeStretcher::GetInputFrameMap() const
{
	if (InMapWritePos - InMapReadOffset <= 0)
	{
		return nullptr;
	}
	return InMap.GetData() + InMapReadOffset;
}

int32 FWSOLATimeStretcher::GetNumAvailableFrames() const
{
	if (NumChannels <= 0)
	{
		return 0;
	}
	return (OutWritePos - OutReadOffset) / NumChannels;
}

const float* FWSOLATimeStretcher::GetProcessedSamples() const
{
	if (OutWritePos - OutReadOffset <= 0)
	{
		return nullptr;
	}
	return OutFifo.GetData() + OutReadOffset;
}

void FWSOLATimeStretcher::ConsumeFrames(int32 InNumFrames)
{
	if (InNumFrames <= 0 || NumChannels <= 0)
	{
		return;
	}
	const int32 AvailableFrames = (OutWritePos - OutReadOffset) / NumChannels;
	InNumFrames = FMath::Min(InNumFrames, AvailableFrames);
	OutReadOffset += InNumFrames * NumChannels;
	InMapReadOffset += InNumFrames;
	CompactOutput();
}

void FWSOLATimeStretcher::Flush()
{
	if (!IsInitialized() || (!bHaveTemplate && ValidInputFrames == 0))
	{
		return; // Nothing buffered and nothing produced.
	}

	// Real length before padding; cap the drain here so frames don't start in the pad.
	const int32 RealFrames = ValidInputFrames;

	// Zero-pad so the buffered tail (and short streams below the lookahead threshold) can emit.
	const int32 Pad = WindowSize;
	for (int32 c = 0; c < NumChannels; ++c)
	{
		EnsureNum(InputCh[c], ValidInputFrames + Pad);
		FMemory::Memzero(InputCh[c].GetData() + ValidInputFrames, Pad * sizeof(float));
	}
	ValidInputFrames += Pad;

	DrainLimitFrames = RealFrames;
	ProcessAvailable(/*bDraining=*/true);
	DrainLimitFrames = 0x7fffffff;

	// Emit the residual OLA tail (control channels copy the source tail one hop past the last frame).
	if (bHaveTemplate)
	{
		EmitSynthesisHop(LastProcessedP + SynthesisHop);
	}

	// Reset processing state for a fresh stream; queued output (and its map) stays available.
	ValidInputFrames = 0;
	InputReadPos = 0.0;
	NominalInputPos = 0.0;
	bHaveTemplate = false;
	TransientGuardUntil = 0;
	TransientDebt = 0.0;
	LastProcessedP = 0;
	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		FMemory::Memzero(OlaAccum[c].GetData(), WindowSize * sizeof(float));
		FMemory::Memzero(Template[c].GetData(), OverlapLength * sizeof(float));
	}
	FMemory::Memzero(OlaWeight.GetData(), WindowSize * sizeof(float));
}

void FWSOLATimeStretcher::Reset()
{
	if (!IsInitialized())
	{
		return;
	}

	ValidInputFrames = 0;
	InputReadPos = 0.0;
	OutReadOffset = 0;
	OutWritePos = 0;
	InMapReadOffset = 0;
	InMapWritePos = 0;
	NominalInputPos = 0.0;
	DrainLimitFrames = 0x7fffffff;
	bHaveTemplate = false;
	TransientGuardUntil = 0;
	TransientDebt = 0.0;
	LastProcessedP = 0;

	for (int32 c = 0; c < NumProcessChannels; ++c)
	{
		FMemory::Memzero(OlaAccum[c].GetData(), WindowSize * sizeof(float));
		FMemory::Memzero(Template[c].GetData(), OverlapLength * sizeof(float));
	}
	FMemory::Memzero(OlaWeight.GetData(), WindowSize * sizeof(float));
}
