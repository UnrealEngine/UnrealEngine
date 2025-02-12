// Copyright Epic Games, Inc. All Rights Reserved.

#include "LearningFrameRangeSet.h"
#include "LearningFrameSet.h"

#include "Async/ParallelFor.h"

namespace UE::Learning
{
	namespace FrameRangeSet::Private
	{
		static inline void FramesCheck(const TLearningArrayView<1, const int32> Frames)
		{
			const int32 FrameNum = Frames.Num();
			for (int32 FrameIdx = 0; FrameIdx < FrameNum - 1; FrameIdx++)
			{
				UE_LEARNING_CHECK(Frames[FrameIdx + 0] >= 0);
				UE_LEARNING_CHECK(Frames[FrameIdx + 1] >= 0);
				UE_LEARNING_CHECK(Frames[FrameIdx + 0] < Frames[FrameIdx + 1]);
			}
		}

		static inline void RangesCheck(
			const TLearningArrayView<1, const int32> Starts, 
			const TLearningArrayView<1, const int32> Lengths)
		{
			UE_LEARNING_CHECK(Starts.Num() == Lengths.Num());

			const int32 RangeNum = Starts.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum - 1; RangeIdx++)
			{
				UE_LEARNING_CHECK(Lengths[RangeIdx + 0] > 0);
				UE_LEARNING_CHECK(Lengths[RangeIdx + 1] > 0);
				UE_LEARNING_CHECK(Starts[RangeIdx + 0] + Lengths[RangeIdx + 0] <= Starts[RangeIdx + 1]);
			}
		}

		static inline void FrameOffsetsCheck(
			const TLearningArrayView<1, const int32> FrameOffsets,
			const int32 MinimumOffset,
			const int32 MaximumOffset)
		{
			const int32 FrameNum = FrameOffsets.Num();
			for (int32 FrameIdx = 0; FrameIdx < FrameNum - 1; FrameIdx++)
			{
				UE_LEARNING_CHECK(FrameOffsets[FrameIdx + 0] >= MinimumOffset);
				UE_LEARNING_CHECK(FrameOffsets[FrameIdx + 1] >= MinimumOffset);
				UE_LEARNING_CHECK(FrameOffsets[FrameIdx + 0] < MaximumOffset);
				UE_LEARNING_CHECK(FrameOffsets[FrameIdx + 1] < MaximumOffset);
				UE_LEARNING_CHECK(FrameOffsets[FrameIdx + 0] < FrameOffsets[FrameIdx + 1]);
			}
		}

		static inline bool RangesEqual(
			const TLearningArrayView<1, const int32> LhsStarts,
			const TLearningArrayView<1, const int32> LhsLengths,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths)
		{
			UE_LEARNING_CHECK(LhsStarts.Num() == LhsLengths.Num());
			UE_LEARNING_CHECK(RhsStarts.Num() == RhsLengths.Num());

			if (LhsStarts.Num() != RhsStarts.Num()) { return false; }

			const int32 RangeNum = LhsStarts.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				if (LhsStarts[RangeIdx] != RhsStarts[RangeIdx] || LhsLengths[RangeIdx] != RhsLengths[RangeIdx])
				{
					return false;
				}
			}

			return true;
		}

		static inline bool RangesContains(
			const TLearningArrayView<1, const int32> Starts,
			const TLearningArrayView<1, const int32> Lengths,
			const int32 Frame)
		{
			UE_LEARNING_CHECK(Starts.Num() == Lengths.Num());

			const int32 RangeNum = Starts.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				if (Frame >= Starts[RangeIdx] && Frame < Starts[RangeIdx] + Lengths[RangeIdx])
				{
					return true;
				}
			}
			return false;
		}

		static inline bool RangesContainsTime(
			const TLearningArrayView<1, const int32> Starts,
			const TLearningArrayView<1, const int32> Lengths,
			const float Time,
			const float FrameDeltaTime)
		{
			UE_LEARNING_CHECK(Starts.Num() == Lengths.Num());

			const int32 RangeNum = Starts.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				const float StartTime = Starts[RangeIdx] * FrameDeltaTime;
				const float EndTime = (StartTime + Lengths[RangeIdx] - 1) * FrameDeltaTime;

				if (Time >= StartTime && Time < EndTime)
				{
					return true;
				}
			}
			return false;
		}

		static inline bool RangesFind(
			int32& OutRangeIdx,
			int32& OutRangeFrame,
			const TLearningArrayView<1, const int32> Starts,
			const TLearningArrayView<1, const int32> Lengths,
			const int32 Frame)
		{
			UE_LEARNING_CHECK(Starts.Num() == Lengths.Num());

			const int32 RangeNum = Starts.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				if (Frame >= Starts[RangeIdx] && Frame < Starts[RangeIdx] + Lengths[RangeIdx])
				{
					OutRangeIdx = RangeIdx;
					OutRangeFrame = Frame - Starts[RangeIdx];
					return true;
				}
			}

			OutRangeIdx = INDEX_NONE;
			OutRangeFrame = INDEX_NONE;
			return false;
		}

		static inline bool RangesFindTime(
			int32& OutRangeIdx,
			float& OutRangeTime,
			const TLearningArrayView<1, const int32> Starts,
			const TLearningArrayView<1, const int32> Lengths,
			const float Time,
			const float FrameDeltaTime)
		{
			UE_LEARNING_CHECK(Starts.Num() == Lengths.Num());

			const int32 RangeNum = Starts.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				const float StartTime = Starts[RangeIdx] * FrameDeltaTime;
				const float EndTime = (StartTime + Lengths[RangeIdx] - 1) * FrameDeltaTime;

				if (Time >= StartTime && Time < EndTime)
				{
					OutRangeIdx = RangeIdx;
					OutRangeTime = Time - StartTime;
					return true;
				}
			}

			OutRangeIdx = INDEX_NONE;
			OutRangeTime = -1.0f;
			return false;
		}

		static inline int32 FramesRangesIntersection(
			TLearningArrayView<1, int32> OutFrames,
			const TLearningArrayView<1, const int32> LhsFrames,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Private::FramesRangesIntersection);

			FramesCheck(LhsFrames);
			RangesCheck(RhsStarts, RhsLengths);

			// Number of frames/ranges in lhs and rhs
			const int32 LhsNum = LhsFrames.Num();
			const int32 RhsNum = RhsStarts.Num();

			// Activation state of ranges
			bool bRhsActive = false;

			// Event index for each list
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;
			int32 OutIndex = 0;

			// While both ranges have events to process
			while (LhsIndex < LhsNum && RhsIndex < RhsNum * 2)
			{
				// Are the rhs events active or inactive
				const bool bRhsActiveNext = RhsIndex % 2 == 0;

				// Time of the next lhs, and rhs events
				const int32 LhsT = LhsFrames[LhsIndex];
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Event from lhs coming first
				if (LhsT < RhsT)
				{
					// Add to output if range is active
					if (bRhsActive)
					{
						OutFrames[OutIndex] = LhsT;
						OutIndex++;
					}

					LhsIndex++;
				}
				// Event from rhs coming first
				else if (RhsT < LhsT)
				{
					bRhsActive = bRhsActiveNext;
					RhsIndex++;
				}
				// Event from lhs and rhs coming at same time
				else
				{
					UE_LEARNING_CHECK(LhsT == RhsT);

					bRhsActive = bRhsActiveNext;
					RhsIndex++;

					// Add to output if range is active
					if (bRhsActive)
					{
						OutFrames[OutIndex] = LhsT;
						OutIndex++;
					}

					LhsIndex++;
				}
			}

			FramesCheck(OutFrames.Slice(0, OutIndex));

			// Return number of frames added
			return OutIndex;
		}

		static inline int32 FramesRangesDifference(
			TLearningArrayView<1, int32> OutFrames,
			const TLearningArrayView<1, const int32> LhsFrames,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Private::FramesRangesDifference);

			FramesCheck(LhsFrames);
			RangesCheck(RhsStarts, RhsLengths);

			// Number of frames/ranges in lhs and rhs
			const int32 LhsNum = LhsFrames.Num();
			const int32 RhsNum = RhsStarts.Num();

			// Activation state of ranges
			bool bRhsActive = false;

			// Event index for each list
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;
			int32 OutIndex = 0;

			// While both ranges have events to process
			while (LhsIndex < LhsNum && RhsIndex < RhsNum * 2)
			{
				// Are the rhs events active or inactive
				const bool bRhsActiveNext = RhsIndex % 2 == 0;

				// Time of the next lhs, and rhs events
				const int32 LhsT = LhsFrames[LhsIndex];
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Event from lhs coming first
				if (LhsT < RhsT)
				{
					// Add to output if range is active
					if (!bRhsActive)
					{
						OutFrames[OutIndex] = LhsT;
						OutIndex++;
					}

					LhsIndex++;
				}
				// Event from rhs coming first
				else if (RhsT < LhsT)
				{
					bRhsActive = bRhsActiveNext;
					RhsIndex++;
				}
				// Event from lhs and rhs coming at same time
				else
				{
					UE_LEARNING_CHECK(LhsT == RhsT);

					bRhsActive = bRhsActiveNext;
					RhsIndex++;

					// Add to output if range is active
					if (!bRhsActive)
					{
						OutFrames[OutIndex] = LhsT;
						OutIndex++;
					}

					LhsIndex++;
				}
			}

			FramesCheck(OutFrames.Slice(0, OutIndex));

			// Return number of events added
			return OutIndex;
		}


		static inline int32 RangesUnion(
			TLearningArrayView<1, int32> OutStarts,
			TLearningArrayView<1, int32> OutLengths,
			const TLearningArrayView<1, const int32> LhsStarts,
			const TLearningArrayView<1, const int32> LhsLengths,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Private::RangesUnion);

			RangesCheck(LhsStarts, LhsLengths);
			RangesCheck(RhsStarts, RhsLengths);

			if (RangesEqual(LhsStarts, LhsLengths, RhsStarts, RhsLengths))
			{
				Array::Copy(OutStarts.Slice(0, LhsStarts.Num()), LhsStarts);
				Array::Copy(OutLengths.Slice(0, LhsLengths.Num()), LhsLengths);
				return LhsLengths.Num();
			}

			// Number of ranges in lhs and rhs
			const int32 LhsNum = LhsStarts.Num();
			const int32 RhsNum = RhsStarts.Num();

			// Activation state of each list of ranges
			bool bOutActive = false;
			bool bLhsActive = false;
			bool bRhsActive = false;

			// Event index for each list of ranges
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;
			int32 OutIndex = 0;

			// While both ranges have events to process
			while (LhsIndex < LhsNum * 2 && RhsIndex < RhsNum * 2)
			{
				// Are the next lhs, and rhs events active or inactive
				const bool bLhsActiveNext = LhsIndex % 2 == 0;
				const bool bRhsActiveNext = RhsIndex % 2 == 0;

				// Time of the next lhs, and rhs events
				const int32 LhsT = bLhsActiveNext ? LhsStarts[LhsIndex / 2] : LhsStarts[LhsIndex / 2] + LhsLengths[LhsIndex / 2];
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Event from lhs is coming first
				if (LhsT < RhsT)
				{
					// Activate output
					if (!bOutActive && bLhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && !bLhsActiveNext && !bRhsActive)
					{

						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					LhsIndex++;
				}
				// Event from rhs is coming first
				else if (RhsT < LhsT)
				{
					// Activate output
					if (!bOutActive && bRhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = RhsT;
					}
					// Deactivate output
					else if (bOutActive && !bLhsActive && !bRhsActiveNext)
					{
						bOutActive = false;
						OutLengths[OutIndex] = RhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bRhsActive = bRhsActiveNext;
					RhsIndex++;
				}
				// Event from lhs and rhs coming at same time
				else
				{
					UE_LEARNING_CHECK(LhsT == RhsT);

					// Activate output
					if (!bOutActive && (bLhsActiveNext || bRhsActiveNext))
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && !(bLhsActiveNext || bRhsActiveNext))
					{
						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					bRhsActive = bRhsActiveNext;
					LhsIndex++; RhsIndex++;
				}
			}

			// Process any remaining lhs events
			while (LhsIndex < LhsNum * 2)
			{
				UE_LEARNING_CHECK(RhsIndex == RhsNum * 2);

				const bool bLhsActiveNext = LhsIndex % 2 == 0;
				const int32 LhsT = bLhsActiveNext ? LhsStarts[LhsIndex / 2] : LhsStarts[LhsIndex / 2] + LhsLengths[LhsIndex / 2];

				// Activate output
				if (!bOutActive && bLhsActiveNext)
				{
					bOutActive = true;
					OutStarts[OutIndex] = LhsT;
				}
				// Deactivate output
				else if (bOutActive && !bLhsActiveNext)
				{
					bOutActive = false;
					OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
					OutIndex++;
				}

				bLhsActive = bLhsActiveNext;
				LhsIndex++;
			}

			// Process any remaining rhs events
			while (RhsIndex < RhsNum * 2)
			{
				UE_LEARNING_CHECK(LhsIndex == LhsNum * 2);

				const bool bRhsActiveNext = RhsIndex % 2 == 0;
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Activate output
				if (!bOutActive && bRhsActiveNext)
				{
					bOutActive = true;
					OutStarts[OutIndex] = RhsT;
				}
				// Deactivate output
				else if (bOutActive && !bRhsActiveNext)
				{
					bOutActive = false;
					OutLengths[OutIndex] = RhsT - OutStarts[OutIndex];
					OutIndex++;
				}

				bRhsActive = bRhsActiveNext;
				RhsIndex++;
			}

			RangesCheck(OutStarts.Slice(0, OutIndex), OutLengths.Slice(0, OutIndex));

			// Return number of ranges added
			return OutIndex;
		}

		static inline int32 RangesIntersection(
			TLearningArrayView<1, int32> OutStarts,
			TLearningArrayView<1, int32> OutLengths,
			const TLearningArrayView<1, const int32> LhsStarts,
			const TLearningArrayView<1, const int32> LhsLengths,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Private::RangesIntersection);

			RangesCheck(LhsStarts, LhsLengths);
			RangesCheck(RhsStarts, RhsLengths);

			if (RangesEqual(LhsStarts, LhsLengths, RhsStarts, RhsLengths))
			{
				Array::Copy(OutStarts.Slice(0, LhsStarts.Num()), LhsStarts);
				Array::Copy(OutLengths.Slice(0, LhsLengths.Num()), LhsLengths);
				return LhsLengths.Num();
			}

			// Number of ranges in lhs and rhs
			const int32 LhsNum = LhsStarts.Num();
			const int32 RhsNum = RhsStarts.Num();

			// Activation state of each list of ranges
			bool bOutActive = false;
			bool bLhsActive = false;
			bool bRhsActive = false;

			// Event index for each list of ranges
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;
			int32 OutIndex = 0;

			// While both ranges have events to process
			while (LhsIndex < LhsNum * 2 && RhsIndex < RhsNum * 2)
			{
				// Are the next lhs, and rhs events active or inactive
				const bool bLhsActiveNext = LhsIndex % 2 == 0;
				const bool bRhsActiveNext = RhsIndex % 2 == 0;

				// Time of the next lhs, and rhs events
				const int32 LhsT = bLhsActiveNext ? LhsStarts[LhsIndex / 2] : LhsStarts[LhsIndex / 2] + LhsLengths[LhsIndex / 2];
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Event from lhs coming first
				if (LhsT < RhsT)
				{
					// Activate output
					if (!bOutActive && bRhsActive && bLhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && !bLhsActiveNext)
					{
						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					LhsIndex++;
				}
				// Event from rhs coming first
				else if (RhsT < LhsT)
				{
					// Activate output
					if (!bOutActive && bLhsActive && bRhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = RhsT;
					}
					// Deactivate output
					else if (bOutActive && !bRhsActiveNext)
					{
						bOutActive = false;
						OutLengths[OutIndex] = RhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bRhsActive = bRhsActiveNext;
					RhsIndex++;
				}
				// Event from lhs and rhs coming at same time
				else
				{
					UE_LEARNING_CHECK(LhsT == RhsT);

					// Activate output
					if (!bOutActive && (bLhsActiveNext && bRhsActiveNext))
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && (!bLhsActiveNext || !bRhsActiveNext))
					{
						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					bRhsActive = bRhsActiveNext;
					LhsIndex++; RhsIndex++;
				}
			}

			RangesCheck(OutStarts.Slice(0, OutIndex), OutLengths.Slice(0, OutIndex));

			// Return number of ranges added
			return OutIndex;
		}

		static inline void RangesFrameOffsets(
			TLearningArrayView<1, int32> OutFrameOffsets,
			const TLearningArrayView<1, const int32> RangeLengths,
			const int32 EntryFrameOffset)
		{
			UE_LEARNING_CHECK(OutFrameOffsets.Num() == RangeLengths.Num());
			
			int32 Offset = EntryFrameOffset;
			const int32 RangeNum = RangeLengths.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				OutFrameOffsets[RangeIdx] = Offset;
				Offset += RangeLengths[RangeIdx];
			}
		}

		static inline int32 RangesTotalFrameNum(const TLearningArrayView<1, const int32> RangeLengths)
		{
			int32 Total = 0;

			const int32 RangeNum = RangeLengths.Num();
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				Total += RangeLengths[RangeIdx];
			}

			return Total;
		}

		static inline int32 RangesIntersectionWithFrameOffsets(
			TLearningArrayView<1, int32> OutStarts,
			TLearningArrayView<1, int32> OutLengths,
			TLearningArrayView<1, int32> OutLhsFrameOffsets,
			TLearningArrayView<1, int32> OutRhsFrameOffsets,
			const TLearningArrayView<1, const int32> LhsStarts,
			const TLearningArrayView<1, const int32> LhsLengths,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths,
			const int32 LhsEntryFrameOffset,
			const int32 RhsEntryFrameOffset)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Private::RangesIntersectionWithFrameOffsets);

			RangesCheck(LhsStarts, LhsLengths);
			RangesCheck(RhsStarts, RhsLengths);

			if (RangesEqual(LhsStarts, LhsLengths, RhsStarts, RhsLengths))
			{
				Array::Copy(OutStarts.Slice(0, LhsStarts.Num()), LhsStarts);
				Array::Copy(OutLengths.Slice(0, LhsStarts.Num()), LhsLengths);
				RangesFrameOffsets(OutLhsFrameOffsets.Slice(0, LhsStarts.Num()), LhsLengths, LhsEntryFrameOffset);
				RangesFrameOffsets(OutRhsFrameOffsets.Slice(0, RhsStarts.Num()), RhsLengths, RhsEntryFrameOffset);
				FrameOffsetsCheck(OutLhsFrameOffsets.Slice(0, LhsStarts.Num()), LhsEntryFrameOffset, LhsEntryFrameOffset + RangesTotalFrameNum(LhsLengths));
				FrameOffsetsCheck(OutRhsFrameOffsets.Slice(0, RhsStarts.Num()), RhsEntryFrameOffset, RhsEntryFrameOffset + RangesTotalFrameNum(RhsLengths));
				return LhsLengths.Num();
			}

			// Number of ranges in lhs and rhs
			const int32 LhsNum = LhsStarts.Num();
			const int32 RhsNum = RhsStarts.Num();

			// Activation state of each list of ranges
			bool bOutActive = false;
			bool bLhsActive = false;
			bool bRhsActive = false;

			// Event index for each list of ranges
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;
			int32 OutIndex = 0;

			// Frame Offsets
			int32 LhsFrameOffset = LhsEntryFrameOffset;
			int32 RhsFrameOffset = RhsEntryFrameOffset;
			int32 LhsActiveStart = INDEX_NONE;
			int32 RhsActiveStart = INDEX_NONE;
			int32 LhsActiveOffset = INDEX_NONE;
			int32 RhsActiveOffset = INDEX_NONE;

			// While both ranges have events to process
			while (LhsIndex < LhsNum * 2 && RhsIndex < RhsNum * 2)
			{
				// Are the next lhs, and rhs events active or inactive
				const bool bLhsActiveNext = LhsIndex % 2 == 0;
				const bool bRhsActiveNext = RhsIndex % 2 == 0;

				// Time of the next lhs, and rhs events
				const int32 LhsT = bLhsActiveNext ? LhsStarts[LhsIndex / 2] : LhsStarts[LhsIndex / 2] + LhsLengths[LhsIndex / 2];
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Event from lhs coming first
				if (LhsT < RhsT)
				{
					// Activate output
					if (!bOutActive && bRhsActive && bLhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && !bLhsActiveNext)
					{
						UE_LEARNING_CHECK(bLhsActive);
						UE_LEARNING_CHECK(bRhsActive);
						UE_LEARNING_CHECK(LhsActiveStart != INDEX_NONE);
						UE_LEARNING_CHECK(LhsActiveOffset != INDEX_NONE);
						UE_LEARNING_CHECK(RhsActiveStart != INDEX_NONE);
						UE_LEARNING_CHECK(RhsActiveOffset != INDEX_NONE);

						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutLhsFrameOffsets[OutIndex] = LhsActiveOffset + (OutStarts[OutIndex] - LhsActiveStart);
						OutRhsFrameOffsets[OutIndex] = RhsActiveOffset + (OutStarts[OutIndex] - RhsActiveStart);
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					LhsActiveStart = bLhsActive ? LhsStarts[LhsIndex / 2] : INDEX_NONE;
					LhsActiveOffset = bLhsActive ? LhsFrameOffset : INDEX_NONE;
					LhsFrameOffset += bLhsActive ? 0 : LhsLengths[LhsIndex / 2];
					LhsIndex++;
				}
				// Event from rhs coming first
				else if (RhsT < LhsT)
				{
					// Activate output
					if (!bOutActive && bLhsActive && bRhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = RhsT;
					}
					// Deactivate output
					else if (bOutActive && !bRhsActiveNext)
					{
						UE_LEARNING_CHECK(bLhsActive);
						UE_LEARNING_CHECK(bRhsActive);
						UE_LEARNING_CHECK(LhsActiveStart != INDEX_NONE);
						UE_LEARNING_CHECK(LhsActiveOffset != INDEX_NONE);
						UE_LEARNING_CHECK(RhsActiveStart != INDEX_NONE);
						UE_LEARNING_CHECK(RhsActiveOffset != INDEX_NONE);

						bOutActive = false;
						OutLengths[OutIndex] = RhsT - OutStarts[OutIndex];
						OutLhsFrameOffsets[OutIndex] = LhsActiveOffset + (OutStarts[OutIndex] - LhsActiveStart);
						OutRhsFrameOffsets[OutIndex] = RhsActiveOffset + (OutStarts[OutIndex] - RhsActiveStart);
						OutIndex++;
					}

					bRhsActive = bRhsActiveNext;
					RhsActiveStart = bRhsActive ? RhsStarts[RhsIndex / 2] : INDEX_NONE;
					RhsActiveOffset = bRhsActive ? RhsFrameOffset : INDEX_NONE;
					RhsFrameOffset += bRhsActive ? 0 : RhsLengths[RhsIndex / 2];
					RhsIndex++;
				}
				// Event from lhs and rhs coming at same time
				else
				{
					UE_LEARNING_CHECK(LhsT == RhsT);

					// Activate output
					if (!bOutActive && (bLhsActiveNext && bRhsActiveNext))
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && (!bLhsActiveNext || !bRhsActiveNext))
					{
						UE_LEARNING_CHECK(bLhsActive);
						UE_LEARNING_CHECK(bRhsActive);
						UE_LEARNING_CHECK(LhsActiveStart != INDEX_NONE);
						UE_LEARNING_CHECK(LhsActiveOffset != INDEX_NONE);
						UE_LEARNING_CHECK(RhsActiveStart != INDEX_NONE);
						UE_LEARNING_CHECK(RhsActiveOffset != INDEX_NONE);

						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutLhsFrameOffsets[OutIndex] = LhsActiveOffset + (OutStarts[OutIndex] - LhsActiveStart);
						OutRhsFrameOffsets[OutIndex] = RhsActiveOffset + (OutStarts[OutIndex] - RhsActiveStart);
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					LhsActiveStart = bLhsActive ? LhsStarts[LhsIndex / 2] : INDEX_NONE;
					LhsActiveOffset = bLhsActive ? LhsFrameOffset : INDEX_NONE;
					bRhsActive = bRhsActiveNext;
					RhsActiveStart = bRhsActive ? RhsStarts[RhsIndex / 2] : INDEX_NONE;
					RhsActiveOffset = bRhsActive ? RhsFrameOffset : INDEX_NONE;
					LhsFrameOffset += bLhsActive ? 0 : LhsLengths[LhsIndex / 2];
					RhsFrameOffset += bRhsActive ? 0 : RhsLengths[RhsIndex / 2];
					LhsIndex++; RhsIndex++;
				}
			}

			RangesCheck(OutStarts.Slice(0, OutIndex), OutLengths.Slice(0, OutIndex));
			FrameOffsetsCheck(OutLhsFrameOffsets.Slice(0, OutIndex), LhsEntryFrameOffset, LhsEntryFrameOffset + RangesTotalFrameNum(LhsLengths));
			FrameOffsetsCheck(OutRhsFrameOffsets.Slice(0, OutIndex), RhsEntryFrameOffset, RhsEntryFrameOffset + RangesTotalFrameNum(RhsLengths));

			// Return number of ranges added
			return OutIndex;
		}

		static inline int32 RangesDifference(
			TLearningArrayView<1, int32> OutStarts,
			TLearningArrayView<1, int32> OutLengths,
			const TLearningArrayView<1, const int32> LhsStarts,
			const TLearningArrayView<1, const int32> LhsLengths,
			const TLearningArrayView<1, const int32> RhsStarts,
			const TLearningArrayView<1, const int32> RhsLengths)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Private::RangesDifference);

			RangesCheck(LhsStarts, LhsLengths);
			RangesCheck(RhsStarts, RhsLengths);

			if (RangesEqual(LhsStarts, LhsLengths, RhsStarts, RhsLengths))
			{
				return 0;
			}

			// Number of ranges in lhs and rhs
			const int32 LhsNum = LhsStarts.Num();
			const int32 RhsNum = RhsStarts.Num();

			// Activation state of each list of ranges
			bool bOutActive = false;
			bool bLhsActive = false;
			bool bRhsActive = false;

			// Event index for each list of ranges
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;
			int32 OutIndex = 0;

			// While both ranges have events to process
			while (LhsIndex < LhsNum * 2 && RhsIndex < RhsNum * 2)
			{
				// Are the next lhs, and rhs events active or inactive
				const bool bLhsActiveNext = LhsIndex % 2 == 0;
				const bool bRhsActiveNext = RhsIndex % 2 == 0;

				// Time of the next lhs, and rhs events
				const int32 LhsT = bLhsActiveNext ? LhsStarts[LhsIndex / 2] : LhsStarts[LhsIndex / 2] + LhsLengths[LhsIndex / 2];
				const int32 RhsT = bRhsActiveNext ? RhsStarts[RhsIndex / 2] : RhsStarts[RhsIndex / 2] + RhsLengths[RhsIndex / 2];

				// Event coming from lhs first
				if (LhsT < RhsT)
				{
					// Activate output
					if (!bOutActive && !bRhsActive && bLhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && !bLhsActiveNext)
					{
						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					LhsIndex++;
				}
				// Event coming from rhs first
				else if (RhsT < LhsT)
				{
					// Activate output
					if (!bOutActive && bLhsActive && !bRhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = RhsT;
					}
					// Deactivate output
					else if (bOutActive && bRhsActiveNext)
					{
						bOutActive = false;
						OutLengths[OutIndex] = RhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bRhsActive = bRhsActiveNext;
					RhsIndex++;
				}
				// Event from lhs and rhs coming at same time
				else
				{
					UE_LEARNING_CHECK(LhsT == RhsT);

					// Activate output
					if (!bOutActive && bLhsActiveNext && !bRhsActiveNext)
					{
						bOutActive = true;
						OutStarts[OutIndex] = LhsT;
					}
					// Deactivate output
					else if (bOutActive && bRhsActiveNext)
					{
						bOutActive = false;
						OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
						OutIndex++;
					}

					bLhsActive = bLhsActiveNext;
					bRhsActive = bRhsActiveNext;
					LhsIndex++; RhsIndex++;
				}
			}

			// Process any remaining lhs events
			while (LhsIndex < LhsNum * 2)
			{
				const bool bLhsActiveNext = LhsIndex % 2 == 0;
				const int32 LhsT = bLhsActiveNext ? LhsStarts[LhsIndex / 2] : LhsStarts[LhsIndex / 2] + LhsLengths[LhsIndex / 2];

				// Activate output
				if (!bOutActive && bLhsActiveNext)
				{
					bOutActive = true;
					OutStarts[OutIndex] = LhsT;
				}
				// Deactivate output
				else if (bOutActive && !bLhsActiveNext)
				{
					bOutActive = false;
					OutLengths[OutIndex] = LhsT - OutStarts[OutIndex];
					OutIndex++;
				}

				bLhsActive = bLhsActiveNext;
				LhsIndex++;
			}

			RangesCheck(OutStarts.Slice(0, OutIndex), OutLengths.Slice(0, OutIndex));

			// Return number of ranges added
			return OutIndex;
		}
	}

	void FFrameRangeSet::Check() const
	{
		const int32 EntryNum = GetEntryNum();
		for (int32 EntryIdx = 0; EntryIdx < EntryNum - 1; EntryIdx++)
		{
			UE_LEARNING_CHECK(EntrySequences[EntryIdx + 0] < EntrySequences[EntryIdx + 1])
		}

		for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
		{
			UE_LEARNING_CHECK(EntryRangeNums[EntryIdx] > 0);
			FrameRangeSet::Private::RangesCheck(GetEntryRangeStarts(EntryIdx), GetEntryRangeLengths(EntryIdx));
		}
	}

	bool FFrameRangeSet::IsEmpty() const { return EntrySequences.IsEmpty(); }

	void FFrameRangeSet::Empty()
	{
		EntrySequences.Empty();
		EntryRangeOffsets.Empty();
		EntryRangeNums.Empty();
		RangeStarts.Empty();
		RangeLengths.Empty();
	}

	int32 FFrameRangeSet::GetEntryNum() const { return EntrySequences.Num(); }
	TLearningArrayView<1, const int32> FFrameRangeSet::GetEntrySequences() const { return EntrySequences; }
	TLearningArrayView<1, const int32> FFrameRangeSet::GetEntryRangeNums() const { return EntryRangeNums; }
	int32 FFrameRangeSet::GetEntrySequence(const int32 EntryIdx) const { return EntrySequences[EntryIdx]; }
	int32 FFrameRangeSet::GetEntryRangeNum(const int32 EntryIdx) const { return EntryRangeNums[EntryIdx]; }

	int32 FFrameRangeSet::GetEntryTotalFrameNum(const int32 EntryIdx) const
	{
		int32 Total = 0;
		const int32 RangeNum = GetEntryRangeNum(EntryIdx);
		for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
		{
			Total += GetEntryRangeLength(EntryIdx, RangeIdx);
		}
		return Total;
	}

	int32 FFrameRangeSet::GetEntryFrameOffset(const int32 EntryIdx) const
	{
		int32 Offset = 0;
		for (int32 PrevEntryIdx = 0; PrevEntryIdx < EntryIdx; PrevEntryIdx++)
		{
			Offset += GetEntryTotalFrameNum(PrevEntryIdx);
		}

		return Offset;
	}

	TLearningArrayView<1, const int32> FFrameRangeSet::GetEntryRangeStarts(const int32 EntryIdx) const { return RangeStarts.Slice(EntryRangeOffsets[EntryIdx], EntryRangeNums[EntryIdx]); }
	TLearningArrayView<1, const int32> FFrameRangeSet::GetEntryRangeLengths(const int32 EntryIdx) const { return RangeLengths.Slice(EntryRangeOffsets[EntryIdx], EntryRangeNums[EntryIdx]); }
	int32 FFrameRangeSet::GetEntryRangeStart(const int32 EntryIdx, const int32 RangeIdx) const { return RangeStarts[EntryRangeOffsets[EntryIdx] + RangeIdx]; }
	int32 FFrameRangeSet::GetEntryRangeLength(const int32 EntryIdx, const int32 RangeIdx) const { return RangeLengths[EntryRangeOffsets[EntryIdx] + RangeIdx]; }
	
	int32 FFrameRangeSet::GetEntryRangeFrameOffset(const int32 EntryIdx, const int32 RangeIdx) const
	{
		int32 Offset = GetEntryFrameOffset(EntryIdx);

		for (int32 PrevRangeIdx = 0; PrevRangeIdx < RangeIdx; PrevRangeIdx++)
		{
			Offset += GetEntryRangeLength(EntryIdx, PrevRangeIdx);
		}

		return Offset;
	}

	float FFrameRangeSet::GetEntryRangeStartTime(const int32 EntryIdx, const int32 RangeIdx, const float FrameDeltaTime) const
	{
		return GetEntryRangeStart(EntryIdx, RangeIdx) * FrameDeltaTime;
	}
	
	float FFrameRangeSet::GetEntryRangeEndTime(const int32 EntryIdx, const int32 RangeIdx, const float FrameDeltaTime) const
	{
		return (GetEntryRangeStart(EntryIdx, RangeIdx) + GetEntryRangeLength(EntryIdx, RangeIdx) - 1) * FrameDeltaTime;
	}

	float FFrameRangeSet::GetEntryRangeDuration(const int32 EntryIdx, const int32 RangeIdx, const float FrameDeltaTime) const
	{
		return (GetEntryRangeLength(EntryIdx, RangeIdx) - 1) * FrameDeltaTime;
	}
	
	int32 FFrameRangeSet::GetTotalRangeNum() const { return RangeStarts.Num(); }
	
	TLearningArrayView<1, const int32> FFrameRangeSet::GetAllRangeStarts() const { return RangeStarts; }
	TLearningArrayView<1, const int32> FFrameRangeSet::GetAllRangeLengths() const { return RangeLengths; }

	int32 FFrameRangeSet::GetTotalFrameNum() const
	{
		int32 Total = 0;
		const int32 RangeNum = RangeLengths.Num();
		for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
		{
			Total += RangeLengths[RangeIdx];
		}
		return Total;
	}

	bool FFrameRangeSet::ContainsSequence(const int32 Sequence) const
	{
		return EntrySequences.ArrayView().Contains(Sequence);
	}

	bool FFrameRangeSet::Contains(const int32 Sequence, const int32 Frame) const
	{
		const int32 EntryIdx = FindSequenceEntry(Sequence);

		return EntryIdx != INDEX_NONE && FrameRangeSet::Private::RangesContains(
			GetEntryRangeStarts(EntryIdx),
			GetEntryRangeLengths(EntryIdx),
			Frame);
	}

	bool FFrameRangeSet::ContainsTime(const int32 Sequence, const float Time, const float FrameDeltaTime) const
	{
		const int32 EntryIdx = FindSequenceEntry(Sequence);

		return EntryIdx != INDEX_NONE && FrameRangeSet::Private::RangesContainsTime(
			GetEntryRangeStarts(EntryIdx),
			GetEntryRangeLengths(EntryIdx),
			Time,
			FrameDeltaTime);
	}

	int32 FFrameRangeSet::FindSequenceEntry(const int32 Sequence) const
	{
		return EntrySequences.ArrayView().Find(Sequence);
	}

	bool FFrameRangeSet::Find(int32& OutEntryIdx, int32& OutRangeIdx, int32& OutRangeFrame, const int32 Sequence, const int32 Frame) const
	{
		const int32 EntryIdx = FindSequenceEntry(Sequence);

		if (EntryIdx != INDEX_NONE)
		{
			int32 FoundRangeIdx = INDEX_NONE;
			int32 FoundRangeFrame = INDEX_NONE;
			if (FrameRangeSet::Private::RangesFind(
				FoundRangeIdx,
				FoundRangeFrame,
				GetEntryRangeStarts(EntryIdx),
				GetEntryRangeLengths(EntryIdx),
				Frame))
			{
				OutEntryIdx = EntryIdx;
				OutRangeIdx = FoundRangeIdx;
				OutRangeFrame = FoundRangeFrame;
				return true;
			}
		}

		OutEntryIdx = INDEX_NONE;
		OutRangeIdx = INDEX_NONE;
		OutRangeFrame = INDEX_NONE;
		return false;
	}

	bool FFrameRangeSet::FindTime(int32& OutEntryIdx, int32& OutRangeIdx, float& OutRangeTime, const int32 Sequence, const float Time, const float FrameDeltaTime) const
	{
		const int32 EntryIdx = FindSequenceEntry(Sequence);

		if (EntryIdx != INDEX_NONE)
		{
			int32 FoundRangeIdx = INDEX_NONE;
			float FoundRangeTime = -1.0f;
			if (FrameRangeSet::Private::RangesFindTime(
				FoundRangeIdx,
				FoundRangeTime,
				GetEntryRangeStarts(EntryIdx),
				GetEntryRangeLengths(EntryIdx),
				Time,
				FrameDeltaTime))
			{
				OutEntryIdx = EntryIdx;
				OutRangeIdx = FoundRangeIdx;
				OutRangeTime = FoundRangeTime;
				return true;
			}
		}

		OutEntryIdx = INDEX_NONE;
		OutRangeIdx = INDEX_NONE;
		OutRangeTime = -1.0f;
		return false;
	}

	bool FFrameRangeSet::FindFrameOffset(int32& OutEntryIdx, int32& OutRangeIdx, int32& OutRangeFrame, const int32 FrameOffset) const
	{
		const int32 EntryNum = GetEntryNum();

		int32 Offset = 0;
		for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
		{
			const int32 Sequence = GetEntrySequence(EntryIdx);
			const int32 RangeNum = GetEntryRangeNum(EntryIdx);

			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				const int32 RangeStart = GetEntryRangeStart(EntryIdx, RangeIdx);
				const int32 RangeLength = GetEntryRangeLength(EntryIdx, RangeIdx);

				if (FrameOffset >= Offset && FrameOffset < Offset + RangeLength)
				{
					OutEntryIdx = EntryIdx;
					OutRangeIdx = RangeIdx;
					OutRangeFrame = RangeStart + FrameOffset - Offset;
					return true;
				}

				Offset += RangeLength;
			}
		}

		OutEntryIdx = INDEX_NONE;
		OutRangeIdx = INDEX_NONE;
		OutRangeFrame = INDEX_NONE;
		return false;
	}

	void FFrameRangeSet::AddEntry(
		const int32 InSequence,
		const TLearningArrayView<1, const int32> InStarts,
		const TLearningArrayView<1, const int32> InLengths)
	{
		UE_LEARNING_CHECK(InStarts.Num() == InLengths.Num());
		UE_LEARNING_CHECK(!ContainsSequence(InSequence));
		UE::Learning::FrameRangeSet::Private::RangesCheck(InStarts, InLengths);

		if (InStarts.IsEmpty()) { return; }

		const int32 CurrRangeNum = RangeStarts.Num();
		const int32 AddRangeNum = InStarts.Num();
		RangeStarts.SetNumUninitialized({ CurrRangeNum + AddRangeNum });
		RangeLengths.SetNumUninitialized({ CurrRangeNum + AddRangeNum });
		Array::Copy(RangeStarts.Slice(CurrRangeNum, AddRangeNum), InStarts);
		Array::Copy(RangeLengths.Slice(CurrRangeNum, AddRangeNum), InLengths);

		const int32 CurrEntryNum = EntrySequences.Num();
		EntrySequences.SetNumUninitialized({ CurrEntryNum + 1 });
		EntryRangeOffsets.SetNumUninitialized({ CurrEntryNum + 1 });
		EntryRangeNums.SetNumUninitialized({ CurrEntryNum + 1 });
		EntrySequences[CurrEntryNum] = InSequence;
		EntryRangeOffsets[CurrEntryNum] = CurrRangeNum;
		EntryRangeNums[CurrEntryNum] = AddRangeNum;

		Check();
	}

	namespace FrameRangeSet
	{
		bool Equal(const FFrameRangeSet& Lhs, const FFrameRangeSet& Rhs)
		{
			return
				Lhs.EntrySequences.Num() == Rhs.EntrySequences.Num() &&
				Lhs.RangeStarts.Num() == Rhs.RangeStarts.Num() &&
				Array::Equal(Lhs.EntrySequences, Rhs.EntrySequences) &&
				Array::Equal(Lhs.EntryRangeOffsets, Rhs.EntryRangeOffsets) &&
				Array::Equal(Lhs.EntryRangeNums, Rhs.EntryRangeNums) &&
				Array::Equal(Lhs.RangeStarts, Rhs.RangeStarts) &&
				Array::Equal(Lhs.RangeLengths, Rhs.RangeLengths);
		}

		void Intersection(FFrameSet& OutFrameSet, const FFrameSet& FrameSet, const FFrameRangeSet& FrameRangeSet)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Intersection);

			FrameSet.Check(); FrameRangeSet.Check();

			const int32 LhsEntryNum = FrameSet.GetEntryNum();
			const int32 RhsEntryNum = FrameRangeSet.GetEntryNum();
			const int32 LhsFrameNum = FrameSet.GetTotalFrameNum();

			// Allocate potential maximum number of entries and frames we might to output
			OutFrameSet.EntrySequences.SetNumUninitialized({ LhsEntryNum });
			OutFrameSet.EntryFrameOffsets.SetNumUninitialized({ LhsEntryNum });
			OutFrameSet.EntryFrameNums.SetNumUninitialized({ LhsEntryNum });
			OutFrameSet.Frames.SetNumUninitialized({ LhsFrameNum });

			// Entry index for each list of entries
			int32 OutIndex = 0;
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;

			// Output entry index
			int32 FrameIndex = 0;

			// While both sets have entries
			while (LhsIndex < LhsEntryNum && RhsIndex < RhsEntryNum)
			{
				// If entry from lhs is first
				if (FrameSet.GetEntrySequence(LhsIndex) < FrameRangeSet.GetEntrySequence(RhsIndex))
				{
					LhsIndex++;
				}
				// If entry from rhs is first
				else if (FrameRangeSet.GetEntrySequence(RhsIndex) < FrameSet.GetEntrySequence(LhsIndex))
				{
					RhsIndex++;
				}
				// If both contain the same entry
				else
				{
					UE_LEARNING_CHECK(FrameRangeSet.GetEntrySequence(RhsIndex) == FrameSet.GetEntrySequence(LhsIndex));

					// Append intersection of frames to output
					const int32 EventNum = Private::FramesRangesIntersection(
						OutFrameSet.Frames.Slice(FrameIndex, OutFrameSet.Frames.Num() - FrameIndex),
						FrameSet.GetEntryFrames(LhsIndex),
						FrameRangeSet.GetEntryRangeStarts(RhsIndex),
						FrameRangeSet.GetEntryRangeLengths(RhsIndex));

					UE_LEARNING_CHECK(EventNum <= FrameSet.GetEntryFrameNum(LhsIndex));

					if (EventNum > 0)
					{
						OutFrameSet.EntrySequences[OutIndex] = FrameSet.GetEntrySequence(LhsIndex);
						OutFrameSet.EntryFrameOffsets[OutIndex] = FrameIndex;
						OutFrameSet.EntryFrameNums[OutIndex] = EventNum;
						FrameIndex += EventNum;
						OutIndex++;
					}

					LhsIndex++; RhsIndex++;
				}
			}

			// Resize output to match what was added
			OutFrameSet.EntrySequences.SetNumUninitialized({ OutIndex });
			OutFrameSet.EntryFrameOffsets.SetNumUninitialized({ OutIndex });
			OutFrameSet.EntryFrameNums.SetNumUninitialized({ OutIndex });
			OutFrameSet.Frames.SetNumUninitialized({ FrameIndex });
			OutFrameSet.Check();
		}

		void Difference(FFrameSet& OutFrameSet, const FFrameSet& FrameSet, const FFrameRangeSet& FrameRangeSet)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Difference);

			FrameSet.Check(); FrameRangeSet.Check();

			const int32 LhsEntryNum = FrameSet.GetEntryNum();
			const int32 RhsEntryNum = FrameRangeSet.GetEntryNum();
			const int32 LhsFrameNum = FrameSet.GetTotalFrameNum();

			// Allocate potential maximum number of entries and frames we might to output
			OutFrameSet.EntrySequences.SetNumUninitialized({ LhsEntryNum });
			OutFrameSet.EntryFrameOffsets.SetNumUninitialized({ LhsEntryNum });
			OutFrameSet.EntryFrameNums.SetNumUninitialized({ LhsEntryNum });
			OutFrameSet.Frames.SetNumUninitialized({ LhsFrameNum });

			// Entry index for each list of entries
			int32 OutIndex = 0;
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;

			// Output event index
			int32 FrameIndex = 0;

			// While both sets have entries
			while (LhsIndex < LhsEntryNum && RhsIndex < RhsEntryNum)
			{
				// If entry from lhs is first
				if (FrameSet.GetEntrySequence(LhsIndex) < FrameRangeSet.GetEntrySequence(RhsIndex))
				{
					// Append frames to output
					if (FrameSet.GetEntryFrameNum(LhsIndex) > 0)
					{
						OutFrameSet.EntrySequences[OutIndex] = FrameSet.GetEntrySequence(LhsIndex);
						OutFrameSet.EntryFrameOffsets[OutIndex] = FrameIndex;
						OutFrameSet.EntryFrameNums[OutIndex] = FrameSet.GetEntryFrameNum(LhsIndex);

						Array::Copy(
							OutFrameSet.Frames.Slice(FrameIndex, FrameSet.GetEntryFrameNum(LhsIndex)),
							FrameSet.GetEntryFrames(LhsIndex));

						FrameIndex += FrameSet.GetEntryFrameNum(LhsIndex);
						OutIndex++;
					}

					LhsIndex++;
				}
				// If entry from rhs is first
				else if (FrameRangeSet.GetEntrySequence(RhsIndex) < FrameSet.GetEntrySequence(LhsIndex))
				{
					RhsIndex++;
				}
				// If both contain the same entry
				else
				{
					UE_LEARNING_CHECK(FrameRangeSet.GetEntrySequence(RhsIndex) == FrameSet.GetEntrySequence(LhsIndex));

					// Append difference of frames to output
					const int32 EventNum = Private::FramesRangesDifference(
						OutFrameSet.Frames.Slice(FrameIndex, OutFrameSet.Frames.Num() - FrameIndex),
						FrameSet.GetEntryFrames(LhsIndex),
						FrameRangeSet.GetEntryRangeStarts(RhsIndex),
						FrameRangeSet.GetEntryRangeLengths(RhsIndex));

					UE_LEARNING_CHECK(EventNum <= FrameSet.GetEntryFrameNum(LhsIndex));

					if (EventNum > 0)
					{
						OutFrameSet.EntrySequences[OutIndex] = FrameSet.GetEntrySequence(LhsIndex);
						OutFrameSet.EntryFrameOffsets[OutIndex] = FrameIndex;
						OutFrameSet.EntryFrameNums[OutIndex] = EventNum;
						FrameIndex += EventNum;
						OutIndex++;
					}

					LhsIndex++; RhsIndex++;
				}
			}

			// Process any remaining lhs entries
			while (LhsIndex < LhsEntryNum)
			{
				// Append frames to output
				if (FrameSet.GetEntryFrameNum(LhsIndex) > 0)
				{
					OutFrameSet.EntrySequences[OutIndex] = FrameSet.GetEntrySequence(LhsIndex);
					OutFrameSet.EntryFrameOffsets[OutIndex] = FrameIndex;
					OutFrameSet.EntryFrameNums[OutIndex] = FrameSet.GetEntryFrameNum(LhsIndex);

					Array::Copy(
						OutFrameSet.Frames.Slice(FrameIndex, FrameSet.GetEntryFrameNum(LhsIndex)),
						FrameSet.GetEntryFrames(LhsIndex));

					FrameIndex += FrameSet.GetEntryFrameNum(LhsIndex);
					OutIndex++;
				}

				LhsIndex++;
			}

			// Resize output to match what was added
			OutFrameSet.EntrySequences.SetNumUninitialized({ OutIndex });
			OutFrameSet.EntryFrameOffsets.SetNumUninitialized({ OutIndex });
			OutFrameSet.EntryFrameNums.SetNumUninitialized({ OutIndex });
			OutFrameSet.Frames.SetNumUninitialized({ FrameIndex });
			OutFrameSet.Check();
		}

		void Union(FFrameRangeSet& Out, const FFrameRangeSet& Lhs, const FFrameRangeSet& Rhs)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Union);

			Lhs.Check(); Rhs.Check();

			if (Equal(Lhs, Rhs)) { Out = Lhs; return; }

			// Allocate potential maximum number of entries and ranges we might to output

			const int32 LhsEntryNum = Lhs.GetEntryNum();
			const int32 RhsEntryNum = Rhs.GetEntryNum();
			const int32 LhsRangeNum = Lhs.GetTotalRangeNum();
			const int32 RhsRangeNum = Rhs.GetTotalRangeNum();

			// Allocate potential maximum number of entries and ranges we might to output
			Out.EntrySequences.SetNumUninitialized({ LhsEntryNum + RhsEntryNum });
			Out.EntryRangeOffsets.SetNumUninitialized({ LhsEntryNum + RhsEntryNum });
			Out.EntryRangeNums.SetNumUninitialized({ LhsEntryNum + RhsEntryNum });
			Out.RangeStarts.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });
			Out.RangeLengths.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });

			// Entry index for each list of ranges
			int32 OutIndex = 0;
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;

			// Output ranges index
			int32 RangeIndex = 0;

			// While both sets have entries
			while (LhsIndex < LhsEntryNum && RhsIndex < RhsEntryNum)
			{
				// If entry from lhs is first
				if (Lhs.GetEntrySequence(LhsIndex) < Rhs.GetEntrySequence(RhsIndex))
				{
					UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);

					// Append subranges to output
					Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
					Out.EntryRangeOffsets[OutIndex] = RangeIndex;
					Out.EntryRangeNums[OutIndex] = Lhs.GetEntryRangeNum(LhsIndex);

					Array::Copy(
						Out.RangeStarts.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
						Lhs.GetEntryRangeStarts(LhsIndex));

					Array::Copy(
						Out.RangeLengths.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
						Lhs.GetEntryRangeLengths(LhsIndex));

					RangeIndex += Lhs.GetEntryRangeNum(LhsIndex);
					OutIndex++;
					LhsIndex++;
				}
				// If entry from rhs is first
				else if (Rhs.GetEntrySequence(RhsIndex) < Lhs.GetEntrySequence(LhsIndex))
				{
					UE_LEARNING_CHECK(Rhs.GetEntryRangeNum(RhsIndex) > 0);

					// Append subranges to output
					Out.EntrySequences[OutIndex] = Rhs.GetEntrySequence(RhsIndex);
					Out.EntryRangeOffsets[OutIndex] = RangeIndex;
					Out.EntryRangeNums[OutIndex] = Rhs.GetEntryRangeNum(RhsIndex);

					Array::Copy(
						Out.RangeStarts.Slice(RangeIndex, Rhs.GetEntryRangeNum(RhsIndex)),
						Rhs.GetEntryRangeStarts(RhsIndex));

					Array::Copy(
						Out.RangeLengths.Slice(RangeIndex, Rhs.GetEntryRangeNum(RhsIndex)),
						Rhs.GetEntryRangeLengths(RhsIndex));

					RangeIndex += Rhs.GetEntryRangeNum(RhsIndex);
					OutIndex++;
					RhsIndex++;
				}
				// If both contain the same entry
				else
				{
					UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);
					UE_LEARNING_CHECK(Rhs.GetEntryRangeNum(RhsIndex) > 0);

					// Append union of subranges to output
					const int32 RangeNum = FrameRangeSet::Private::RangesUnion(
						Out.RangeStarts.Slice(RangeIndex, Out.RangeStarts.Num() - RangeIndex),
						Out.RangeLengths.Slice(RangeIndex, Out.RangeLengths.Num() - RangeIndex),
						Lhs.GetEntryRangeStarts(LhsIndex),
						Lhs.GetEntryRangeLengths(LhsIndex),
						Rhs.GetEntryRangeStarts(RhsIndex),
						Rhs.GetEntryRangeLengths(RhsIndex));

					UE_LEARNING_CHECK(RangeNum > 0);
					UE_LEARNING_CHECK(RangeNum <= Lhs.GetEntryRangeNum(LhsIndex) + Rhs.GetEntryRangeNum(RhsIndex));

					Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
					Out.EntryRangeOffsets[OutIndex] = RangeIndex;
					Out.EntryRangeNums[OutIndex] = RangeNum;
					RangeIndex += RangeNum;
					OutIndex++;
					LhsIndex++;
					RhsIndex++;
				}
			}

			// Process any remaining lhs entries
			while (LhsIndex < LhsEntryNum)
			{
				UE_LEARNING_CHECK(RhsIndex == RhsEntryNum);
				UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);

				// Append subranges to output
				Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
				Out.EntryRangeOffsets[OutIndex] = RangeIndex;
				Out.EntryRangeNums[OutIndex] = Lhs.GetEntryRangeNum(LhsIndex);

				Array::Copy(
					Out.RangeStarts.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
					Lhs.GetEntryRangeStarts(LhsIndex));

				Array::Copy(
					Out.RangeLengths.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
					Lhs.GetEntryRangeLengths(LhsIndex));

				RangeIndex += Lhs.GetEntryRangeNum(LhsIndex);
				OutIndex++;
				LhsIndex++;
			}

			// Process any remaining rhs entries
			while (RhsIndex < RhsEntryNum)
			{
				UE_LEARNING_CHECK(LhsIndex == LhsEntryNum);
				UE_LEARNING_CHECK(Rhs.GetEntryRangeNum(RhsIndex) > 0);

				// Append subranges to output
				Out.EntrySequences[OutIndex] = Rhs.GetEntrySequence(RhsIndex);
				Out.EntryRangeOffsets[OutIndex] = RangeIndex;
				Out.EntryRangeNums[OutIndex] = Rhs.GetEntryRangeNum(RhsIndex);

				Array::Copy(
					Out.RangeStarts.Slice(RangeIndex, Rhs.GetEntryRangeNum(RhsIndex)),
					Rhs.GetEntryRangeStarts(RhsIndex));

				Array::Copy(
					Out.RangeLengths.Slice(RangeIndex, Rhs.GetEntryRangeNum(RhsIndex)),
					Rhs.GetEntryRangeLengths(RhsIndex));

				RangeIndex += Rhs.GetEntryRangeNum(RhsIndex);
				OutIndex++;
				RhsIndex++;
			}

			// Resize output to match what was added
			Out.EntrySequences.SetNumUninitialized({ OutIndex });
			Out.EntryRangeOffsets.SetNumUninitialized({ OutIndex });
			Out.EntryRangeNums.SetNumUninitialized({ OutIndex });
			Out.RangeStarts.SetNumUninitialized({ RangeIndex });
			Out.RangeLengths.SetNumUninitialized({ RangeIndex });
			Out.Check();
		}

		void Intersection(FFrameRangeSet& Out, const FFrameRangeSet& Lhs, const FFrameRangeSet& Rhs)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Intersection);

			Lhs.Check(); Rhs.Check();

			if (Equal(Lhs, Rhs)) { Out = Lhs; return; }

			const int32 LhsEntryNum = Lhs.GetEntryNum();
			const int32 RhsEntryNum = Rhs.GetEntryNum();
			const int32 LhsRangeNum = Lhs.GetTotalRangeNum();
			const int32 RhsRangeNum = Rhs.GetTotalRangeNum();

			// Allocate potential maximum number of entries and ranges we might to output
			Out.EntrySequences.SetNumUninitialized({ FMath::Max(LhsEntryNum, RhsEntryNum) });
			Out.EntryRangeOffsets.SetNumUninitialized({ FMath::Max(LhsEntryNum, RhsEntryNum) });
			Out.EntryRangeNums.SetNumUninitialized({ FMath::Max(LhsEntryNum, RhsEntryNum) });
			Out.RangeStarts.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });
			Out.RangeLengths.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });

			// Anim index for each list of ranges
			int32 OutIndex = 0;
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;

			// Output ranges index
			int32 RangeIndex = 0;

			// While both sets have entries
			while (LhsIndex < LhsEntryNum && RhsIndex < RhsEntryNum)
			{
				// If entry is in lhs but not rhs skip
				if (Lhs.GetEntrySequence(LhsIndex) < Rhs.GetEntrySequence(RhsIndex))
				{
					LhsIndex++;
				}
				// If entry is in rhs but not lhs skip
				else if (Rhs.GetEntrySequence(RhsIndex) < Lhs.GetEntrySequence(LhsIndex))
				{
					RhsIndex++;
				}
				// If entry is in both lhs and rhs
				else
				{
					UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);
					UE_LEARNING_CHECK(Rhs.GetEntryRangeNum(RhsIndex) > 0);

					// Append intersection of subranges to output
					const int32 RangeNum = FrameRangeSet::Private::RangesIntersection(
						Out.RangeStarts.Slice(RangeIndex, Out.RangeStarts.Num() - RangeIndex),
						Out.RangeLengths.Slice(RangeIndex, Out.RangeLengths.Num() - RangeIndex),
						Lhs.GetEntryRangeStarts(LhsIndex),
						Lhs.GetEntryRangeLengths(LhsIndex),
						Rhs.GetEntryRangeStarts(RhsIndex),
						Rhs.GetEntryRangeLengths(RhsIndex));

					UE_LEARNING_CHECK(RangeNum <= Lhs.GetEntryRangeNum(LhsIndex) + Rhs.GetEntryRangeNum(RhsIndex));

					if (RangeNum > 0)
					{
						Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
						Out.EntryRangeOffsets[OutIndex] = RangeIndex;
						Out.EntryRangeNums[OutIndex] = RangeNum;
						RangeIndex += RangeNum;
						OutIndex++;
					}

					LhsIndex++; RhsIndex++;
				}
			}

			// Resize output to match what was added
			Out.EntrySequences.SetNumUninitialized({ OutIndex });
			Out.EntryRangeOffsets.SetNumUninitialized({ OutIndex });
			Out.EntryRangeNums.SetNumUninitialized({ OutIndex });
			Out.RangeStarts.SetNumUninitialized({ RangeIndex });
			Out.RangeLengths.SetNumUninitialized({ RangeIndex });
			Out.Check();
		}

		void Difference(FFrameRangeSet& Out, const FFrameRangeSet& Lhs, const FFrameRangeSet& Rhs)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::Difference);

			Lhs.Check(); Rhs.Check();

			if (Equal(Lhs, Rhs)) { Out.Empty(); return; }

			const int32 LhsEntryNum = Lhs.GetEntryNum();
			const int32 RhsEntryNum = Rhs.GetEntryNum();
			const int32 LhsRangeNum = Lhs.GetTotalRangeNum();
			const int32 RhsRangeNum = Rhs.GetTotalRangeNum();

			// Allocate potential maximum number of entries and ranges we might to output
			Out.EntrySequences.SetNumUninitialized({ LhsEntryNum });
			Out.EntryRangeOffsets.SetNumUninitialized({ LhsEntryNum });
			Out.EntryRangeNums.SetNumUninitialized({ LhsEntryNum });
			Out.RangeStarts.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });
			Out.RangeLengths.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });

			// Anim index for each list of ranges
			int32 OutIndex = 0;
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;

			// Output ranges index
			int32 RangeIndex = 0;

			// While both sets have entries
			while (LhsIndex < LhsEntryNum && RhsIndex < RhsEntryNum)
			{
				// If entry from lhs is first
				if (Lhs.GetEntrySequence(LhsIndex) < Rhs.GetEntrySequence(RhsIndex))
				{
					UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);

					// Append subranges to output
					Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
					Out.EntryRangeOffsets[OutIndex] = RangeIndex;
					Out.EntryRangeNums[OutIndex] = Lhs.GetEntryRangeNum(LhsIndex);

					Array::Copy(
						Out.RangeStarts.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
						Lhs.GetEntryRangeStarts(LhsIndex));

					Array::Copy(
						Out.RangeLengths.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
						Lhs.GetEntryRangeLengths(LhsIndex));

					RangeIndex += Lhs.GetEntryRangeNum(LhsIndex);
					OutIndex++;
					LhsIndex++;
				}
				// If entry is in rhs but not lhs skip
				else if (Rhs.GetEntrySequence(RhsIndex) < Lhs.GetEntrySequence(LhsIndex))
				{
					RhsIndex++;
				}
				// If entry is in both lhs and rhs
				else
				{
					UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);
					UE_LEARNING_CHECK(Rhs.GetEntryRangeNum(RhsIndex) > 0);

					// Append difference of subranges to output
					const int32 RangeNum = FrameRangeSet::Private::RangesDifference(
						Out.RangeStarts.Slice(RangeIndex, Out.RangeStarts.Num() - RangeIndex),
						Out.RangeLengths.Slice(RangeIndex, Out.RangeLengths.Num() - RangeIndex),
						Lhs.GetEntryRangeStarts(LhsIndex),
						Lhs.GetEntryRangeLengths(LhsIndex),
						Rhs.GetEntryRangeStarts(RhsIndex),
						Rhs.GetEntryRangeLengths(RhsIndex));

					UE_LEARNING_CHECK(RangeNum <= Lhs.GetEntryRangeNum(LhsIndex) + Rhs.GetEntryRangeNum(RhsIndex));

					if (RangeNum > 0)
					{
						Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
						Out.EntryRangeOffsets[OutIndex] = RangeIndex;
						Out.EntryRangeNums[OutIndex] = RangeNum;
						RangeIndex += RangeNum;
						OutIndex++;
					}

					LhsIndex++; RhsIndex++;
				}
			}

			// Process any remaining lhs entries
			while (LhsIndex < LhsEntryNum)
			{
				UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);

				// Append subranges to output
				Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
				Out.EntryRangeOffsets[OutIndex] = RangeIndex;
				Out.EntryRangeNums[OutIndex] = Lhs.GetEntryRangeNum(LhsIndex);

				Array::Copy(
					Out.RangeStarts.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
					Lhs.GetEntryRangeStarts(LhsIndex));

				Array::Copy(
					Out.RangeLengths.Slice(RangeIndex, Lhs.GetEntryRangeNum(LhsIndex)),
					Lhs.GetEntryRangeLengths(LhsIndex));

				RangeIndex += Lhs.GetEntryRangeNum(LhsIndex);
				OutIndex++;
				LhsIndex++;
			}

			// Resize output to match what was added
			Out.EntrySequences.SetNumUninitialized({ OutIndex });
			Out.EntryRangeOffsets.SetNumUninitialized({ OutIndex });
			Out.EntryRangeNums.SetNumUninitialized({ OutIndex });
			Out.RangeStarts.SetNumUninitialized({ RangeIndex });
			Out.RangeLengths.SetNumUninitialized({ RangeIndex });
			Out.Check();
		}

		int32 IntersectionWithFrameOffsets(
			FFrameRangeSet& Out,
			TLearningArrayView<1, int32> OutLhsFrameOffsets,
			TLearningArrayView<1, int32> OutRhsFrameOffsets,
			const FFrameRangeSet& Lhs,
			const FFrameRangeSet& Rhs)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Learning::FrameRangeSet::IntersectionWithFrameOffsets);

			Lhs.Check(); Rhs.Check();

			if (Equal(Lhs, Rhs))
			{
				Out = Lhs;
				AllRangeFrameOffsets(OutLhsFrameOffsets.Slice(0, Lhs.GetTotalRangeNum()), Lhs);
				AllRangeFrameOffsets(OutRhsFrameOffsets.Slice(0, Rhs.GetTotalRangeNum()), Rhs);
				return Out.GetTotalRangeNum();
			}

			const int32 LhsEntryNum = Lhs.GetEntryNum();
			const int32 RhsEntryNum = Rhs.GetEntryNum();
			const int32 LhsRangeNum = Lhs.GetTotalRangeNum();
			const int32 RhsRangeNum = Rhs.GetTotalRangeNum();

			// Allocate potential maximum number of entries and ranges we might to output
			Out.EntrySequences.SetNumUninitialized({ FMath::Max(LhsEntryNum, RhsEntryNum) });
			Out.EntryRangeOffsets.SetNumUninitialized({ FMath::Max(LhsEntryNum, RhsEntryNum) });
			Out.EntryRangeNums.SetNumUninitialized({ FMath::Max(LhsEntryNum, RhsEntryNum) });
			Out.RangeStarts.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });
			Out.RangeLengths.SetNumUninitialized({ LhsRangeNum + RhsRangeNum });

			// Anim index for each list of ranges
			int32 OutIndex = 0;
			int32 LhsIndex = 0;
			int32 RhsIndex = 0;

			// Output ranges index
			int32 RangeIndex = 0;

			// Frame Offsets
			int32 OutIntersectionIdx = 0;
			int32 LhsFrameOffset = 0;
			int32 RhsFrameOffset = 0;

			// While both sets have entries
			while (LhsIndex < LhsEntryNum && RhsIndex < RhsEntryNum)
			{
				// If entry is in lhs but not rhs skip
				if (Lhs.GetEntrySequence(LhsIndex) < Rhs.GetEntrySequence(RhsIndex))
				{
					LhsFrameOffset += Lhs.GetEntryTotalFrameNum(LhsIndex);
					LhsIndex++;
				}
				// If entry is in rhs but not lhs skip
				else if (Rhs.GetEntrySequence(RhsIndex) < Lhs.GetEntrySequence(LhsIndex))
				{
					RhsFrameOffset += Rhs.GetEntryTotalFrameNum(RhsIndex);
					RhsIndex++;
				}
				// If entry is in both lhs and rhs
				else
				{
					UE_LEARNING_CHECK(Lhs.GetEntryRangeNum(LhsIndex) > 0);
					UE_LEARNING_CHECK(Rhs.GetEntryRangeNum(RhsIndex) > 0);

					// Append intersection of subranges to output
					const int32 RangeNum = FrameRangeSet::Private::RangesIntersectionWithFrameOffsets(
						Out.RangeStarts.Slice(RangeIndex, Out.RangeStarts.Num() - RangeIndex),
						Out.RangeLengths.Slice(RangeIndex, Out.RangeLengths.Num() - RangeIndex),
						OutLhsFrameOffsets.Slice(RangeIndex, OutLhsFrameOffsets.Num() - RangeIndex),
						OutRhsFrameOffsets.Slice(RangeIndex, OutRhsFrameOffsets.Num() - RangeIndex),
						Lhs.GetEntryRangeStarts(LhsIndex),
						Lhs.GetEntryRangeLengths(LhsIndex),
						Rhs.GetEntryRangeStarts(RhsIndex),
						Rhs.GetEntryRangeLengths(RhsIndex),
						LhsFrameOffset,
						RhsFrameOffset);

					Private::FrameOffsetsCheck(OutLhsFrameOffsets.Slice(0, RangeIndex + RangeNum), 0, LhsFrameOffset + Lhs.GetEntryTotalFrameNum(LhsIndex));
					Private::FrameOffsetsCheck(OutRhsFrameOffsets.Slice(0, RangeIndex + RangeNum), 0, RhsFrameOffset + Rhs.GetEntryTotalFrameNum(RhsIndex));

					UE_LEARNING_CHECK(RangeNum <= Lhs.GetEntryRangeNum(LhsIndex) + Rhs.GetEntryRangeNum(RhsIndex));

					if (RangeNum > 0)
					{
						Out.EntrySequences[OutIndex] = Lhs.GetEntrySequence(LhsIndex);
						Out.EntryRangeOffsets[OutIndex] = RangeIndex;
						Out.EntryRangeNums[OutIndex] = RangeNum;
						RangeIndex += RangeNum;
						OutIndex++;
					}

					LhsFrameOffset += Lhs.GetEntryTotalFrameNum(LhsIndex);
					RhsFrameOffset += Rhs.GetEntryTotalFrameNum(RhsIndex);
					LhsIndex++; RhsIndex++;
				}
			}

			// Resize output to match what was added
			Out.EntrySequences.SetNumUninitialized({ OutIndex });
			Out.EntryRangeOffsets.SetNumUninitialized({ OutIndex });
			Out.EntryRangeNums.SetNumUninitialized({ OutIndex });
			Out.RangeStarts.SetNumUninitialized({ RangeIndex });
			Out.RangeLengths.SetNumUninitialized({ RangeIndex });
			Out.Check();

			Private::FrameOffsetsCheck(OutLhsFrameOffsets.Slice(0, RangeIndex), 0, Lhs.GetTotalFrameNum());
			Private::FrameOffsetsCheck(OutRhsFrameOffsets.Slice(0, RangeIndex), 0, Rhs.GetTotalFrameNum());

			UE_LEARNING_CHECK(RangeIndex == Out.GetTotalRangeNum());
			return RangeIndex;
		}

		void TrimLeft(FFrameRangeSet& Out, const FFrameRangeSet& FrameRangeSet, const int32 TrimFrameNum)
		{
			UE_LEARNING_CHECK(TrimFrameNum >= 0);
			FrameRangeSet.Check();

			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			Out.Empty();

			TArray<int32> RangeStartsAdded;
			TArray<int32> RangeLengthsAdded;

			int32 RangeOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 Sequence = FrameRangeSet.GetEntrySequence(EntryIdx);
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);

				RangeStartsAdded.Reset();
				RangeLengthsAdded.Reset();
				for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
				{
					const int32 RangeStart = FrameRangeSet.GetEntryRangeStart(EntryIdx, RangeIdx);
					const int32 RangeLength = FrameRangeSet.GetEntryRangeLength(EntryIdx, RangeIdx);
					if (RangeLength - TrimFrameNum > 0)
					{
						RangeStartsAdded.Add(RangeStart + TrimFrameNum);
						RangeLengthsAdded.Add(RangeLength - TrimFrameNum);
					}
				}

				Out.AddEntry(Sequence, RangeStartsAdded, RangeLengthsAdded);
			}

			Out.Check();
		}

		void TrimRight(FFrameRangeSet& Out, const FFrameRangeSet& FrameRangeSet, const int32 TrimFrameNum)
		{
			UE_LEARNING_CHECK(TrimFrameNum >= 0);
			FrameRangeSet.Check();

			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			Out.Empty();

			TArray<int32> RangeStartsAdded;
			TArray<int32> RangeLengthsAdded;

			int32 RangeOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 Sequence = FrameRangeSet.GetEntrySequence(EntryIdx);
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);

				RangeStartsAdded.Reset();
				RangeLengthsAdded.Reset();
				for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
				{
					const int32 RangeStart = FrameRangeSet.GetEntryRangeStart(EntryIdx, RangeIdx);
					const int32 RangeLength = FrameRangeSet.GetEntryRangeLength(EntryIdx, RangeIdx);
					if (RangeLength - TrimFrameNum > 0)
					{
						RangeStartsAdded.Add(RangeStart);
						RangeLengthsAdded.Add(RangeLength - TrimFrameNum);
					}
				}

				Out.AddEntry(Sequence, RangeStartsAdded, RangeLengthsAdded);
			}

			Out.Check();
		}

		void TrimLeftAndRight(FFrameRangeSet& Out, const FFrameRangeSet& FrameRangeSet, const int32 TrimFrameNum)
		{
			UE_LEARNING_CHECK(TrimFrameNum >= 0);
			FrameRangeSet.Check();

			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			Out.Empty();

			TArray<int32> RangeStartsAdded;
			TArray<int32> RangeLengthsAdded;

			int32 RangeOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 Sequence = FrameRangeSet.GetEntrySequence(EntryIdx);
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);

				RangeStartsAdded.Reset();
				RangeLengthsAdded.Reset();
				for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
				{
					const int32 RangeStart = FrameRangeSet.GetEntryRangeStart(EntryIdx, RangeIdx);
					const int32 RangeLength = FrameRangeSet.GetEntryRangeLength(EntryIdx, RangeIdx);
					if (RangeLength - 2 * TrimFrameNum > 0)
					{
						RangeStartsAdded.Add(RangeStart + TrimFrameNum);
						RangeLengthsAdded.Add(RangeLength - 2 * TrimFrameNum);
					}
				}

				Out.AddEntry(Sequence, RangeStartsAdded, RangeLengthsAdded);
			}

			Out.Check();
		}

		void MakeFrameSetFromRangeStarts(FFrameSet& OutFrameSet, const FFrameRangeSet& FrameRangeSet)
		{
			OutFrameSet.EntrySequences = FrameRangeSet.EntrySequences;
			OutFrameSet.EntryFrameOffsets = FrameRangeSet.EntryRangeOffsets;
			OutFrameSet.EntryFrameNums = FrameRangeSet.EntryRangeNums;
			OutFrameSet.Frames = FrameRangeSet.RangeStarts;
		}

		void MakeFrameSetFromRangeEnds(FFrameSet& OutFrameSet, const FFrameRangeSet& FrameRangeSet)
		{
			OutFrameSet.EntrySequences = FrameRangeSet.EntrySequences;
			OutFrameSet.EntryFrameOffsets = FrameRangeSet.EntryRangeOffsets;
			OutFrameSet.EntryFrameNums = FrameRangeSet.EntryRangeNums;

			const int32 RangeNum = FrameRangeSet.RangeStarts.Num();
			OutFrameSet.Frames.SetNumUninitialized({ RangeNum });
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				OutFrameSet.Frames[RangeIdx] = FrameRangeSet.RangeStarts[RangeIdx] + FrameRangeSet.RangeLengths[RangeIdx] - 1;
			}
		}

		void RangesBeforeFrameSet(FFrameRangeSet& OutFrameRangeSet, const FFrameRangeSet& FrameRangeSet, const FFrameSet& FrameSet)
		{
			OutFrameRangeSet.Empty();

			const int32 RangeSetEntryNum = FrameRangeSet.GetEntryNum();
			const int32 FrameSetEntryNum = FrameSet.GetEntryNum();

			TArray<int32> RangeStartsAdded;
			TArray<int32> RangeLengthsAdded;

			int32 RangeOffset = 0;
			for (int32 RangeSetEntryIdx = 0; RangeSetEntryIdx < RangeSetEntryNum; RangeSetEntryIdx++)
			{
				const int32 Sequence = FrameRangeSet.GetEntrySequence(RangeSetEntryIdx);
				const int32 FrameSetEntryIdx = FrameSet.FindSequenceEntry(Sequence);

				if (FrameSetEntryIdx != INDEX_NONE)
				{
					const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(RangeSetEntryIdx);
					const int32 FrameNum = FrameSet.GetEntryFrameNum(FrameSetEntryIdx);

					RangeStartsAdded.Reset();
					RangeLengthsAdded.Reset();
					for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
					{
						const int32 RangeStart = FrameRangeSet.GetEntryRangeStart(RangeSetEntryIdx, RangeIdx);
						const int32 RangeLength = FrameRangeSet.GetEntryRangeLength(RangeSetEntryIdx, RangeIdx);

						for (int32 FrameIdx = 0; FrameIdx < FrameNum; FrameIdx++)
						{
							const int32 Frame = FrameSet.GetEntryFrame(FrameSetEntryIdx, FrameIdx);
							if (Frame > RangeStart && Frame < RangeStart + RangeLength)
							{
								RangeStartsAdded.Add(RangeStart);
								RangeLengthsAdded.Add(Frame - RangeStart);
							}
						}
					}

					OutFrameRangeSet.AddEntry(Sequence, RangeStartsAdded, RangeLengthsAdded);
				}
			}

			OutFrameRangeSet.Check();
		}

		void RangesAfterFrameSet(FFrameRangeSet& OutFrameRangeSet, const FFrameRangeSet& FrameRangeSet, const FFrameSet& FrameSet)
		{
			OutFrameRangeSet.Empty();

			const int32 RangeSetEntryNum = FrameRangeSet.GetEntryNum();
			const int32 FrameSetEntryNum = FrameSet.GetEntryNum();

			TArray<int32> RangeStartsAdded;
			TArray<int32> RangeLengthsAdded;

			int32 RangeOffset = 0;
			for (int32 RangeSetEntryIdx = 0; RangeSetEntryIdx < RangeSetEntryNum; RangeSetEntryIdx++)
			{
				const int32 Sequence = FrameRangeSet.GetEntrySequence(RangeSetEntryIdx);
				const int32 FrameSetEntryIdx = FrameSet.FindSequenceEntry(Sequence);

				if (FrameSetEntryIdx != INDEX_NONE)
				{
					const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(RangeSetEntryIdx);
					const int32 FrameNum = FrameSet.GetEntryFrameNum(FrameSetEntryIdx);

					RangeStartsAdded.Reset();
					RangeLengthsAdded.Reset();
					for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
					{
						const int32 RangeStart = FrameRangeSet.GetEntryRangeStart(RangeSetEntryIdx, RangeIdx);
						const int32 RangeLength = FrameRangeSet.GetEntryRangeLength(RangeSetEntryIdx, RangeIdx);

						for (int32 FrameIdx = 0; FrameIdx < FrameNum; FrameIdx++)
						{
							const int32 Frame = FrameSet.GetEntryFrame(FrameSetEntryIdx, FrameIdx);
							if (Frame >= RangeStart && Frame < RangeStart + RangeLength)
							{
								RangeStartsAdded.Add(Frame);
								RangeLengthsAdded.Add(RangeLength - (Frame - RangeStart));
							}
						}
					}

					OutFrameRangeSet.AddEntry(Sequence, RangeStartsAdded, RangeLengthsAdded);
				}
			}

			OutFrameRangeSet.Check();
		}

		void AllRangeEntries(
			TLearningArrayView<1, int32> OutRangeEntries,
			const FFrameRangeSet& FrameRangeSet)
		{
			UE_LEARNING_CHECK(OutRangeEntries.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			int32 RangeOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);
				Array::Set(OutRangeEntries.Slice(RangeOffset, RangeNum), EntryIdx);
				RangeOffset += RangeNum;
			}

			UE_LEARNING_CHECK(RangeOffset == TotalRangeNum);
		}

		void AllRangeIndices(
			TLearningArrayView<1, int32> OutRangeIndices,
			const FFrameRangeSet& FrameRangeSet)
		{
			UE_LEARNING_CHECK(OutRangeIndices.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			int32 RangeOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);
				for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
				{
					OutRangeIndices[RangeOffset + RangeIdx] = RangeIdx;
				}
				RangeOffset += RangeNum;
			}

			UE_LEARNING_CHECK(RangeOffset == TotalRangeNum);
		}

		void AllRangeSequences(
			TLearningArrayView<1, int32> OutRangeSequences,
			const FFrameRangeSet& FrameRangeSet)
		{
			UE_LEARNING_CHECK(OutRangeSequences.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			int32 RangeOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);
				Array::Set(OutRangeSequences.Slice(RangeOffset, RangeNum), FrameRangeSet.GetEntrySequence(EntryIdx));
				RangeOffset += RangeNum;
			}

			UE_LEARNING_CHECK(RangeOffset == TotalRangeNum);
		}

		void AllRangeFrameOffsets(
			TLearningArrayView<1, int32> OutRangeFrameOffsets,
			const FFrameRangeSet& FrameRangeSet)
		{
			UE_LEARNING_CHECK(OutRangeFrameOffsets.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			const int32 TotalFrameNum = FrameRangeSet.GetTotalFrameNum();
			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			const int32 RangeNum = FrameRangeSet.GetTotalRangeNum();

			int32 FrameOffset = 0;
			for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
			{
				OutRangeFrameOffsets[RangeIdx] = FrameOffset;
				FrameOffset += FrameRangeSet.RangeLengths[RangeIdx];
			}

			UE_LEARNING_CHECK(FrameOffset == TotalFrameNum);
		}

		void AllRangeStartTimes(
			TLearningArrayView<1, float> OutRangeStartTimes,
			const FFrameRangeSet& FrameRangeSet, 
			const float FrameDeltaTime)
		{
			UE_LEARNING_CHECK(OutRangeStartTimes.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			for (int32 RangeIdx = 0; RangeIdx < TotalRangeNum; RangeIdx++)
			{
				OutRangeStartTimes[RangeIdx] = FrameRangeSet.RangeStarts[RangeIdx] * FrameDeltaTime;
			}
		}

		void AllRangeEndTimes(
			TLearningArrayView<1, float> OutRangeEndTimes,
			const FFrameRangeSet& FrameRangeSet, 
			const float FrameDeltaTime)
		{
			UE_LEARNING_CHECK(OutRangeEndTimes.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			for (int32 RangeIdx = 0; RangeIdx < TotalRangeNum; RangeIdx++)
			{
				OutRangeEndTimes[RangeIdx] = (FrameRangeSet.RangeStarts[RangeIdx] + FrameRangeSet.RangeLengths[RangeIdx] - 1) * FrameDeltaTime;
			}
		}

		void AllRangeDurations(
			TLearningArrayView<1, float> OutRangeDurations,
			const FFrameRangeSet& FrameRangeSet,
			const float FrameDeltaTime)
		{
			UE_LEARNING_CHECK(OutRangeDurations.Num() == FrameRangeSet.GetTotalRangeNum());

			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();
			for (int32 RangeIdx = 0; RangeIdx < TotalRangeNum; RangeIdx++)
			{
				OutRangeDurations[RangeIdx] = (FrameRangeSet.RangeLengths[RangeIdx] - 1) * FrameDeltaTime;
			}
		}

		void ForEachRange(
			const FFrameRangeSet& FrameRangeSet,
			const TFunctionRef<void(
				const int32 TotalRangeIdx,
				const int32 EntryIdx,
				const int32 RangeIdx,
				const int32 FrameOffset)> Body)
		{
			const int32 EntryNum = FrameRangeSet.GetEntryNum();

			int32 TotalRangeIdx = 0;
			int32 FrameOffset = 0;
			for (int32 EntryIdx = 0; EntryIdx < EntryNum; EntryIdx++)
			{
				const int32 RangeNum = FrameRangeSet.GetEntryRangeNum(EntryIdx);
				
				for (int32 RangeIdx = 0; RangeIdx < RangeNum; RangeIdx++)
				{
					Body(
						TotalRangeIdx,
						EntryIdx,
						RangeIdx,
						FrameOffset);

					TotalRangeIdx++;
					FrameOffset += FrameRangeSet.GetEntryRangeLength(EntryIdx, RangeIdx);
				}
			}
		}

		void ParallelForEachRange(
			const FFrameRangeSet& FrameRangeSet,
			const TFunctionRef<void(
				const int32 TotalRangeIdx,
				const int32 EntryIdx,
				const int32 RangeIdx,
				const int32 FrameOffset)> Body)
		{
			const int32 TotalRangeNum = FrameRangeSet.GetTotalRangeNum();

			TLearningArray<1, int32> RangeEntries;
			TLearningArray<1, int32> RangeIndices;
			TLearningArray<1, int32> RangeFrameOffsets;

			RangeEntries.SetNumUninitialized({ TotalRangeNum });
			RangeIndices.SetNumUninitialized({ TotalRangeNum });
			RangeFrameOffsets.SetNumUninitialized({ TotalRangeNum });

			AllRangeEntries(RangeEntries, FrameRangeSet);
			AllRangeIndices(RangeIndices, FrameRangeSet);
			AllRangeFrameOffsets(RangeFrameOffsets, FrameRangeSet);

			ParallelFor(TotalRangeNum, [&Body, &RangeEntries, &RangeIndices, &RangeFrameOffsets](const int32 TotalRangeIdx) {
				Body(
					TotalRangeIdx,
					RangeEntries[TotalRangeIdx],
					RangeIndices[TotalRangeIdx],
					RangeFrameOffsets[TotalRangeIdx]);
			});
		}
	}
}
