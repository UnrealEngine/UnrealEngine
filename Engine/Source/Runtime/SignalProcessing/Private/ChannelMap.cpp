// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/ChannelMap.h"
#include "AudioDefines.h"
#include "Misc/AssertionMacros.h"

namespace Audio
{
	namespace ChannelMapPrivate
	{
		// Input speakers a channel map mixes from. A generic input's channel index is its speaker.
		enum class ESpeaker : uint8
		{
			FrontLeft,
			FrontRight,
			FrontCenter,
			LowFrequency,
			SideLeft,
			SideRight,
			BackLeft,
			BackRight,
		};

		static_assert(static_cast<uint32>(ESpeaker::BackRight) + 1 == ChannelMapMaxNumChannels);

		// How much of each input speaker an output position plays.
		struct FInputGains
		{
			float FrontLeft = 0.0f;
			float FrontRight = 0.0f;
			float FrontCenter = 0.0f;
			float LowFrequency = 0.0f;
			float SideLeft = 0.0f;
			float SideRight = 0.0f;
			float BackLeft = 0.0f;
			float BackRight = 0.0f;

			constexpr float& operator[](ESpeaker Speaker)
			{
				switch (Speaker)
				{
				case ESpeaker::FrontLeft:		return FrontLeft;
				case ESpeaker::FrontRight:		return FrontRight;
				case ESpeaker::FrontCenter:		return FrontCenter;
				case ESpeaker::LowFrequency:	return LowFrequency;
				case ESpeaker::SideLeft:		return SideLeft;
				case ESpeaker::SideRight:		return SideRight;
				case ESpeaker::BackLeft:		return BackLeft;
				case ESpeaker::BackRight:		return BackRight;
				}
				checkNoEntry();
				return BackRight;
			}

			constexpr float operator[](ESpeaker Speaker) const
			{
				switch (Speaker)
				{
				case ESpeaker::FrontLeft:		return FrontLeft;
				case ESpeaker::FrontRight:		return FrontRight;
				case ESpeaker::FrontCenter:		return FrontCenter;
				case ESpeaker::LowFrequency:	return LowFrequency;
				case ESpeaker::SideLeft:		return SideLeft;
				case ESpeaker::SideRight:		return SideRight;
				case ESpeaker::BackLeft:		return BackLeft;
				case ESpeaker::BackRight:		return BackRight;
				}
				checkNoEntry();
				return BackRight;
			}
		};

		static_assert(sizeof(FInputGains) == ChannelMapMaxNumChannels * sizeof(float));

		// An output position that plays one input speaker at full gain.
		constexpr FInputGains PlaysOnly(ESpeaker Speaker)
		{
			FInputGains Gains;
			Gains[Speaker] = 1.0f;
			return Gains;
		}

		// Tables based on AC-3 down-mixing, one per output channel count. Rows are output positions in the order the platform's
		// device takes them, so they aren't labelled with output speakers.

		static constexpr FInputGains ToMonoMatrix[] =
		{
			{ .FrontLeft = 0.707f, .FrontRight = 0.707f, .FrontCenter = 1.0f, .SideLeft = 0.5f, .SideRight = 0.5f, .BackLeft = 0.5f, .BackRight = 0.5f },
		};

		static constexpr FInputGains ToStereoMatrix[] =
		{
			{ .FrontLeft = 1.0f, .FrontCenter = 0.707f, .SideLeft = 0.707f, .BackLeft = 0.707f },
			{ .FrontRight = 1.0f, .FrontCenter = 0.707f, .SideRight = 0.707f, .BackRight = 0.707f },
		};

		// Experimental
		static constexpr FInputGains ToTriMatrix[] =
		{
			{ .FrontLeft = 1.0f, .SideLeft = 0.707f, .BackLeft = 0.707f },
			{ .FrontRight = 1.0f, .SideRight = 0.707f, .BackRight = 0.707f },
			PlaysOnly(ESpeaker::FrontCenter),
		};

		static constexpr FInputGains ToQuadMatrix[] =
		{
			{ .FrontLeft = 1.0f, .FrontCenter = 0.707f },
			{ .FrontRight = 1.0f, .FrontCenter = 0.707f },
			{ .SideLeft = 1.0f, .BackLeft = 1.0f },
			{ .SideRight = 1.0f, .BackRight = 1.0f },
		};

		// Experimental
		static constexpr FInputGains To5Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			{ .SideLeft = 1.0f, .BackLeft = 1.0f },
			{ .SideRight = 1.0f, .BackRight = 1.0f },
		};

		static constexpr FInputGains To5Point1Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			PlaysOnly(ESpeaker::LowFrequency),
			{ .SideLeft = 1.0f, .BackLeft = 1.0f },
			{ .SideRight = 1.0f, .BackRight = 1.0f },
		};

		// Experimental
		static constexpr FInputGains ToHexMatrix[] =
		{
			{ .FrontLeft = 1.0f, .FrontCenter = 0.707f },
			{ .FrontRight = 1.0f, .FrontCenter = 0.707f },
			PlaysOnly(ESpeaker::BackLeft),
			PlaysOnly(ESpeaker::LowFrequency),
			PlaysOnly(ESpeaker::BackRight),
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

#if PLATFORM_MICROSOFT

		static constexpr FInputGains To7Point1Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			PlaysOnly(ESpeaker::LowFrequency),
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
			PlaysOnly(ESpeaker::BackLeft),
			PlaysOnly(ESpeaker::BackRight),
		};

#else //PLATFORM_MICROSOFT

		// NOTE: the BackLeft/BackRight and SideLeft/SideRight are reversed than they should be since our 7.1 importer code has it backward
		static constexpr FInputGains To7Point1Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			PlaysOnly(ESpeaker::LowFrequency),
			PlaysOnly(ESpeaker::BackLeft),
			PlaysOnly(ESpeaker::BackRight),
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

#endif//PLATFORM_MICROSOFT

		// 5.1 Vorbis files have a different channel order than normal.
		static constexpr ESpeaker VorbisInputSpeakers[ChannelMapVorbisNumChannels] =
		{
			ESpeaker::FrontLeft,
			ESpeaker::FrontCenter,
			ESpeaker::FrontRight,
			ESpeaker::SideLeft,
			ESpeaker::SideRight,
			ESpeaker::LowFrequency,
		};

		static constexpr FInputGains VorbisToMonoMatrix[] =
		{
			{ .FrontLeft = 0.707f, .FrontRight = 0.707f, .FrontCenter = 1.0f, .SideLeft = 0.5f, .SideRight = 0.5f },
		};

		static constexpr FInputGains VorbisToStereoMatrix[] =
		{
			{ .FrontLeft = 1.0f, .FrontCenter = 0.707f, .SideLeft = 0.707f },
			{ .FrontRight = 1.0f, .FrontCenter = 0.707f, .SideRight = 0.707f },
		};

		// Experimental
		static constexpr FInputGains VorbisToTriMatrix[] =
		{
			{ .FrontLeft = 1.0f, .SideLeft = 0.707f },
			{ .FrontRight = 1.0f, .SideRight = 0.707f },
			PlaysOnly(ESpeaker::FrontCenter),
		};

		static constexpr FInputGains VorbisToQuadMatrix[] =
		{
			{ .FrontLeft = 1.0f, .FrontCenter = 0.707f },
			{ .FrontRight = 1.0f, .FrontCenter = 0.707f },
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

		// Experimental
		static constexpr FInputGains VorbisTo5Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

		static constexpr FInputGains VorbisTo5Point1Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			PlaysOnly(ESpeaker::LowFrequency),
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

		// Experimental
		static constexpr FInputGains VorbisToHexMatrix[] =
		{
			{ .FrontLeft = 1.0f, .FrontCenter = 0.707f },
			{ .FrontRight = 1.0f, .FrontCenter = 0.707f },
			{},
			PlaysOnly(ESpeaker::LowFrequency),
			{},
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

		// Vorbis surrounds play from output positions 6 and 7 on every platform.
		static constexpr FInputGains VorbisTo7Point1Matrix[] =
		{
			PlaysOnly(ESpeaker::FrontLeft),
			PlaysOnly(ESpeaker::FrontRight),
			PlaysOnly(ESpeaker::FrontCenter),
			PlaysOnly(ESpeaker::LowFrequency),
			{},
			{},
			PlaysOnly(ESpeaker::SideLeft),
			PlaysOnly(ESpeaker::SideRight),
		};

		static constexpr const FInputGains* OutputChannelMaps[ChannelMapMaxNumChannels] =
		{
			ToMonoMatrix,
			ToStereoMatrix,
			ToTriMatrix,
			ToQuadMatrix,
			To5Matrix,
			To5Point1Matrix,
			ToHexMatrix,
			To7Point1Matrix
		};

		static constexpr const FInputGains* VorbisChannelMaps[ChannelMapMaxNumChannels] =
		{
			VorbisToMonoMatrix,
			VorbisToStereoMatrix,
			VorbisToTriMatrix,
			VorbisToQuadMatrix,
			VorbisTo5Matrix,
			VorbisTo5Point1Matrix,
			VorbisToHexMatrix,
			VorbisTo7Point1Matrix
		};

		// Create a channel map for a generic multichannel input to any supported
		// multichannel output.
		//
		// @param InNumInputChannels - The number of channels in the input content.
		// @param InNumOutputChannels - The number of channels in the output audio.
		// @param OutChannelMap - An array of channel gains in OutputMajorOrder (see EChannelMapOrder for details on format).
		//
		// @return true on success, false on failure. 
		bool Create2DGenericInputChannelMap(int32 InNumInputChannels, int32 InNumOutputChannels, TArray<float>& OutChannelMap)
		{
			const int32 OutputChannelMapIndex = InNumOutputChannels - 1;
			check(OutputChannelMapIndex >= 0);
			check(OutputChannelMapIndex < ChannelMapMaxNumChannels);

			const FInputGains* Matrix = OutputChannelMaps[OutputChannelMapIndex];
			check(Matrix != nullptr);

			for (int32 InputChannel = 0; InputChannel < InNumInputChannels; ++InputChannel)
			{
				const ESpeaker InputSpeaker = static_cast<ESpeaker>(InputChannel);
				for (int32 OutputChannel = 0; OutputChannel < InNumOutputChannels; ++OutputChannel)
				{
					OutChannelMap.Add(Matrix[OutputChannel][InputSpeaker]);
				}
			}

			return true;
		}

		// Create a channel map for a mono input to any supported multichannel output.
		//
		// @param InNumOutputChannels - The number of channels in the output audio.
		// @param InMonoChannelUpmixMethod - Method for upmixing mono to front-left and front-right (not used if bInIsCenterChannelOnly is true and output format has center channel, or if output is Mono or Quad).
		// @param bInIsCenterChannelOnly - If true, and if the output channel count corresponds to format containing a center channel, the mono input will be mapped directly to the center channel.
		// @param OutChannelMap - An array of channel gains in OutputMajorOrder (see EChannelMapOrder for details on format).
		//
		// @return true on success, false on failure. 
		bool Create2DMonoInputChannelMap(int32 InNumOutputChannels, EChannelMapMonoUpmixMethod InMonoChannelUpmixMethod, bool bInIsCenterChannelOnly, TArray<float>& OutChannelMap)
		{
			const int32 OutputChannelMapIndex = InNumOutputChannels - 1;
			check(OutputChannelMapIndex >= 0);
			check(OutputChannelMapIndex < ChannelMapMaxNumChannels);

			// Mono-in mono-out channel map
			if (InNumOutputChannels == 1)
			{
				OutChannelMap.Add(1.0f);
			}
			else
			{
				// If we have more than stereo output (means we have center channel, which is always the 3rd index)
				// Then we need to only apply 1.0 to the center channel, 0.0 for everything else
				if ((InNumOutputChannels == 3 || InNumOutputChannels > 4) && bInIsCenterChannelOnly)
				{
					for (int32 OutputChannel = 0; OutputChannel < InNumOutputChannels; ++OutputChannel)
					{
						// Center channel is always 3rd index
						if (OutputChannel == 2)
						{
							OutChannelMap.Add(1.0f);
						}
						else
						{
							OutChannelMap.Add(0.0f);
						}
					}
				}
				else
				{
					// Mapping out to more than 2 channels, mono inputs should be equally spread to left and right
					switch (InMonoChannelUpmixMethod)
					{
						case EChannelMapMonoUpmixMethod::Linear:
							OutChannelMap.Add(Audio::MonoUpmixLinear);
							OutChannelMap.Add(Audio::MonoUpmixLinear);
							break;

						case EChannelMapMonoUpmixMethod::EqualPower:
							OutChannelMap.Add(Audio::MonoUpmixEqualPower);
							OutChannelMap.Add(Audio::MonoUpmixEqualPower);
							break;

						case EChannelMapMonoUpmixMethod::FullVolume:
							OutChannelMap.Add(Audio::MonoUpmixFullVolume);
							OutChannelMap.Add(Audio::MonoUpmixFullVolume);
							break;
					}

					const FInputGains* Matrix = OutputChannelMaps[OutputChannelMapIndex];
					check(Matrix != nullptr);

					// Past the front pair, mono is mixed as if it were front-left.
					for (int32 OutputChannel = 2; OutputChannel < InNumOutputChannels; ++OutputChannel)
					{
						OutChannelMap.Add(Matrix[OutputChannel][ESpeaker::FrontLeft]);
					}
				}
			}

			return true;
		}

		// Create a channel map for a quad input to any supported multichannel output.
		//
		// @param InNumOutputChannels - The number of channels in the output audio.
		// @param OutChannelMap - An array of channel gains in OutputMajorOrder (see EChannelMapOrder for details on format).
		//
		// @return true on success, false on failure. 
		bool Create2DQuadInputChannelMap(int32 InNumOutputChannels, TArray<float>& OutChannelMap)
		{
			const int32 OutputChannelMapIndex = InNumOutputChannels - 1;

			check(OutputChannelMapIndex >= 0);
			check(OutputChannelMapIndex < ChannelMapMaxNumChannels);

			const FInputGains* Matrix = OutputChannelMaps[OutputChannelMapIndex];
			check(Matrix != nullptr);

			// Quad inputs are the front and side pairs, not the first four generic slots.
			static constexpr ESpeaker QuadInputSpeakers[] = { ESpeaker::FrontLeft, ESpeaker::FrontRight, ESpeaker::SideLeft, ESpeaker::SideRight };
			for (const ESpeaker InputSpeaker : QuadInputSpeakers)
			{
				for (int32 OutputChannel = 0; OutputChannel < InNumOutputChannels; ++OutputChannel)
				{
					OutChannelMap.Add(Matrix[OutputChannel][InputSpeaker]);
				}
			}

			return true;
		}

		// Returns true if channel counts are supported by the hardcoded channel maps.
		bool EnsureValidChannelCounts(int32 InNumInputChannels, int32 InNumOutputChannels)
		{
			const bool bIsValidNumOutputChannels = (InNumOutputChannels > 0) && (InNumOutputChannels <= ChannelMapMaxNumChannels);
			if (ensureMsgf(bIsValidNumOutputChannels, TEXT("Invalid number of output channels: %d"), InNumOutputChannels))
			{
				const bool bIsValidNumInputChannels = (InNumInputChannels > 0) && (InNumInputChannels <= ChannelMapMaxNumChannels);
				if (ensureMsgf(bIsValidNumInputChannels, TEXT("Invalid number of input channels: %d"), InNumInputChannels))
				{
					return true;
				}
			}

			return false;
		}

		// Transpose a matrix from OutputMajorOrder to InputMajorOrder. See EChannelMapOrder
		// for details on the formats. 
		void TransposeOutputMajorOrderToInputMajorOrder(int32 InNumInputChannels, int32 InNumOutputChannels, TArray<float>& OutChannelMap)
		{
			check(OutChannelMap.Num() == (InNumInputChannels * InNumOutputChannels));

			// Transpose matrix to get input major order. 
			TArray<float> CopyOfMap = OutChannelMap;
			for (int32 InputChannelIndex = 0; InputChannelIndex < InNumInputChannels; InputChannelIndex++)
			{
				int32 OriginalIndex = InputChannelIndex * InNumOutputChannels;
				int32 NewIndex = InputChannelIndex;
				for (int32 OutputChannelIndex = 0; OutputChannelIndex < InNumOutputChannels; OutputChannelIndex++)
				{
					OutChannelMap[NewIndex] = CopyOfMap[OriginalIndex];
					OriginalIndex++;
					NewIndex += InNumInputChannels;
				}
			}
		}
	}


	bool Create2DChannelMap(const FChannelMapParams& InParams, TArray<float>& OutChannelMap)
	{
		using namespace ChannelMapPrivate;

		if (!EnsureValidChannelCounts(InParams.NumInputChannels, InParams.NumOutputChannels))
		{
			return false;
		}

		bool bSuccess = false;

		// Mono and quad have special considerations for upmixing.
		if (InParams.NumInputChannels == 1)
		{
			bSuccess = Create2DMonoInputChannelMap(InParams.NumOutputChannels, InParams.MonoUpmixMethod, InParams.bIsCenterChannelOnly, OutChannelMap);
		}
		else if (InParams.NumInputChannels == 4)
		{
			bSuccess = Create2DQuadInputChannelMap(InParams.NumOutputChannels, OutChannelMap);
		}
		else
		{
			bSuccess = Create2DGenericInputChannelMap(InParams.NumInputChannels, InParams.NumOutputChannels, OutChannelMap);
		}

		// By default, functions create channel map in "OutputMajorOrder". Check
		// if it needs to be transposed. 
		if (bSuccess && (InParams.Order == EChannelMapOrder::InputMajorOrder))
		{
			TransposeOutputMajorOrderToInputMajorOrder(InParams.NumInputChannels, InParams.NumOutputChannels, OutChannelMap);
		}

		return bSuccess;
	}

	bool CreateVorbis2DChannelMap(int32 InNumOutputChannels, EChannelMapOrder InOrder, TArray<float>& OutVorbisChannelMap)
	{
		using namespace ChannelMapPrivate;

		if (!ensureMsgf((InNumOutputChannels > 0) && (InNumOutputChannels <= ChannelMapMaxNumChannels), TEXT("Invalid number of output channels: %d"), InNumOutputChannels))
		{
			return false;
		}

		// Get the matrix for the channel map index
		const int32 OutputChannelMapIndex = InNumOutputChannels - 1;
		const FInputGains* VorbisMatrix = VorbisChannelMaps[OutputChannelMapIndex];
		check(nullptr != VorbisMatrix);

		for (const ESpeaker InputSpeaker : VorbisInputSpeakers)
		{
			for (int32 OutputChannel = 0; OutputChannel < InNumOutputChannels; ++OutputChannel)
			{
				OutVorbisChannelMap.Add(VorbisMatrix[OutputChannel][InputSpeaker]);
			}
		}

		// By default, channel map is in "OutputMajorOrder". Check if it needs to be transposed. 
		if (InOrder == EChannelMapOrder::InputMajorOrder)
		{
			TransposeOutputMajorOrderToInputMajorOrder(ChannelMapVorbisNumChannels, InNumOutputChannels, OutVorbisChannelMap);
		}

		return true;
	}
}
