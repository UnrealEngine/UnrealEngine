// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/SameAs.h"
#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "CoreTypes.h"

namespace Audio
{
	// State of a second-order filter as two values. Their meaning depends on the filter topology; see
	// TBlockIIRFilterTraits.
	struct FBlockIIRState
	{
		float S1 = 0.0f;
		float S2 = 0.0f;
	};

	// The last two input and output samples of a processed buffer (X1/Y1 most recent). For a Direct Form I filter
	// this is exactly its state after the buffer.
	struct FBlockIIRHistory
	{
		float X1 = 0.0f;
		float X2 = 0.0f;
		float Y1 = 0.0f;
		float Y2 = 0.0f;
	};

	// Values that fully characterize a filter's current design (e.g. its coefficients, or cutoff and resonance).
	// Their meaning depends on the filter topology; they are only compared for changes.
	using FBlockIIRFilterDesign = TArray<float, TInlineAllocator<8>>;

	// Specialize this in the header of each filter type that opts in to TBlockIIRFilter.
	// Specializations must satisfy CBlockIIRFilterTraits.
	template<typename FilterType>
	struct TBlockIIRFilterTraits;

	// All channels share one design, which must remain constant throughout a block-processing call.
	template<typename FilterType, typename TraitsType>
	concept CBlockIIRFilterTraits = requires(
		FilterType& Filter, const FilterType& ConstFilter, int32 Channel,
		double& S1, double& S2, double X,
		const FBlockIIRState& State, const FBlockIIRHistory& History,
		const float* In, float* Out, int32 NumFrames, int32 Stride)
	{
		{ TraitsType::GetNumChannels(ConstFilter) } -> UE::CSameAs<int32>;

		// When false, ProcessAudio leaves the output untouched.
		{ TraitsType::IsEnabled(ConstFilter) } -> UE::CSameAs<bool>;

		// Must return at least one value, even for fixed designs (e.g. { 0.0f }).
		// An empty cached design marks an uninitialized matrix. Any design change rebuilds the matrix.
		{ TraitsType::GetFilterDesign(ConstFilter) } -> UE::CSameAs<FBlockIIRFilterDesign>;

		// Advances the two-value state by one sample without touching the filter.
		// Used in double precision to build the block matrix.
		{ TraitsType::ProcessOneSample(ConstFilter, S1, S2, X) } -> UE::CSameAs<double>;

		// Reads the channel's native state as the two-value state used by ProcessOneSample.
		{ TraitsType::GetState(ConstFilter, Channel) } -> UE::CSameAs<FBlockIIRState>;

		// Writes back after the whole blocks of a channel. History contains their last two inputs and outputs;
		// use State or History, whichever matches the filter's native state.
		{ TraitsType::SetState(Filter, Channel, State, History) } -> UE::CSameAs<void>;

		// Uses the filter's own processing for short buffers and remainders. Sample i is In[i * Stride] /
		// Out[i * Stride], and In may equal Out.
		{ TraitsType::ProcessUnoptimized(Filter, Channel, In, Out, NumFrames, Stride) } -> UE::CSameAs<void>;
	};
}
