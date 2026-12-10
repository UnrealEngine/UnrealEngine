// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

namespace Metasound
{
	class FOperatorSettings;
}

// When a stateful node may stop processing an absent input and leave its own output absent.
//
// Until the cutoff a node keeps processing an absent input as silence, so with the buffer table on it renders
// exactly what it renders with the table off. The cutoff depends on what the node can test:
//
//   Filters    every state term under the threshold                       1 quiet block
//              (biquads: GetQuietBlocks(MinBiquadQuietSeconds))
//   Delays     FDrainTracker::HasDrained                                  1 quiet block
//   Dynamics   envelope under the threshold and gain back at unity        1 quiet block
//              (not the output: a releasing envelope would change the gain on the first block back)
//   Reverbs    internal tank state under the threshold                    1 quiet block
//   Otherwise  IsBelowThreshold on the last output block                  2 quiet blocks
//
// The output-only fallback is safe only for a node that can't carry energy through two silent output blocks.
// Anything with pre-delay, a grain buffer or lookahead can, and has to gate on its state instead.
//
// While absent the node skips processing and Zero()s its output. When input returns, it resets the state the
// gate let decay and processes from there; that state was under the threshold, so the reset is inaudible.
namespace Metasound::AbsenceTail
{
	// Block peak under which a decaying tail counts as gone: -120 dBFS, unless au.MetaSound.AbsenceTail.Threshold
	// overrides it.
	[[nodiscard]] METASOUNDGRAPHCORE_API float GetThreshold();

	// A slow biquad tail can sit inside a zero crossing for milliseconds, so gates on biquad state wait this long.
	constexpr float MinBiquadQuietSeconds = 0.01f;

	// Blocks covering InSeconds at these settings, never under two.
	[[nodiscard]] METASOUNDGRAPHCORE_API int32 GetQuietBlocks(const FOperatorSettings& InSettings, float InSeconds);

	[[nodiscard]] METASOUNDGRAPHCORE_API bool IsBelowThreshold(TArrayView<const float> InBlock);

	// One per node instance. Each block:
	//
	//   if (Gate.ShouldGoAbsent(Input->IsAbsent(), bStateQuiet)) { Output->Zero(); return; }
	//   if (Gate.ConsumeResume()) { ResetState(); }
	//   Process(); bStateQuiet = <the node's own test, per the table above>;
	//
	// and Gate.Reset() from the operator's Reset.
	class FTailGate
	{
	public:
		// Quiet blocks needed, per the table above; biquad gates pass GetQuietBlocks(MinBiquadQuietSeconds).
		explicit FTailGate(const int32 InRequiredQuietBlocks = 1)
			: RequiredQuietBlocks(FMath::Max(1, InRequiredQuietBlocks))
		{
		}

		// Call once per block, before processing. bInStateQuiet is the node's own test from the previous block.
		// True means skip processing and Zero() the output.
		[[nodiscard]] bool ShouldGoAbsent(const bool bInputAbsent, const bool bInStateQuiet)
		{
			if (!bInputAbsent)
			{
				// Kept until consumed, so a node that skips ConsumeResume one block still resets on the next.
				bResumePending |= bAbsent;
				bAbsent = false;
				QuietBlocks = 0;
				return false;
			}

			if (!bAbsent)
			{
				QuietBlocks = bInStateQuiet ? QuietBlocks + 1 : 0;
				bAbsent = QuietBlocks >= RequiredQuietBlocks;
			}
			return bAbsent;
		}

		// True once, on the first block with input after the node went absent: reset state, then process.
		[[nodiscard]] bool ConsumeResume()
		{
			const bool bResume = bResumePending;
			bResumePending = false;
			return bResume;
		}

		void Reset()
		{
			QuietBlocks = 0;
			bAbsent = false;
			bResumePending = false;
		}

	private:
		int32 RequiredQuietBlocks = 1;
		int32 QuietBlocks = 0;
		bool bAbsent = false;
		bool bResumePending = false;
	};

	// Where the last loud sample went into a delay line, so no node scans its line to know it has drained.
	class FDrainTracker
	{
	public:
		// After writing a block: bLoud is whether what went into the line was over the threshold. That is input plus
		// feedback, not the input alone, or a recirculating tail is cut while the table-off render still plays it.
		void NoteWrite(const bool bLoud, const int32 InNumFrames)
		{
			if (bLoud)
			{
				FramesSinceLoudWrite = 0;
			}
			else if (FramesSinceLoudWrite < TNumericLimits<int64>::Max() - InNumFrames)
			{
				FramesSinceLoudWrite += InNumFrames;
			}
		}

		// InLongestReadFrames is the longest the node can ever read back - its maximum delay plus any modulation or
		// interpolation reach - not its current delay. A delay lengthened mid-tail reads samples a shorter one had
		// already passed.
		[[nodiscard]] bool HasDrained(const int32 InLongestReadFrames) const
		{
			return FramesSinceLoudWrite >= InLongestReadFrames;
		}

		void Reset()
		{
			FramesSinceLoudWrite = TNumericLimits<int64>::Max();
		}

	private:
		int64 FramesSinceLoudWrite = TNumericLimits<int64>::Max();
	};
}
