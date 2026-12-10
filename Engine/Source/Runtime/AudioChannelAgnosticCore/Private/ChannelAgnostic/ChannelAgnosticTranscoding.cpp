// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"

#include "AmbisonicDecodeCache.h"
#include "Algo/AllOf.h"
#include "Algo/Transform.h"
#include "DSP/Ambisonics.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/MultiMono.h"
#include "DSP/SphericalHarmonicCalculator.h"
#include "DSP/Vbap.h"
#include "TypeFamily/ChannelTypeFamily.h"

namespace Audio
{
	bool MakeGainMatrixFrom(const FDiscreteChannelTypeFamily& InSrc, const FDiscreteChannelTypeFamily& InDst, TArray<float>& OutMatrix);
	
	namespace ChannelAgnosticTranscoder
	{
		using FSourceViews = TArray<TArrayView<const float>, TInlineAllocator<MaxStackMultiMonoChannels>>;

		static FSourceViews GatherSourceViews(const FTranscodeParams& InTranscode)
		{
			FSourceViews Views;
			Views.Reserve(InTranscode.SourceChannels.Num());
			for (const FAudioBufferHandle* Handle : InTranscode.SourceChannels)
			{
				// A source still on its old table mid re-delivery reads as absent.
				if (Handle->IsBound() && !InTranscode.Table.OwnsHandle(*Handle))
				{
					Views.Add(TArrayView<const float>());
					continue;
				}

				Views.Add(InTranscode.Table.GetView(*Handle));
			}
			return Views;
		}

		static void PassThroughChannel(const FTranscodeParams& InTranscode, const int32 InSourceIndex, const int32 InDestinationIndex)
		{
			const FAudioBufferHandle& SourceHandle = *InTranscode.SourceChannels[InSourceIndex];
			if ((SourceHandle.IsBound() && !InTranscode.Table.OwnsHandle(SourceHandle)) || InTranscode.Table.GetView(SourceHandle).IsEmpty())
			{
				InTranscode.Table.Release(*InTranscode.DestinationChannels[InDestinationIndex]);
				return;
			}

			InTranscode.Table.Forward(SourceHandle, *InTranscode.DestinationChannels[InDestinationIndex]);
		}

		// Uninitialized, since every caller clears the destination before mixing into it.
		static TStackArrayOfPointers<float> GatherDestination(const FTranscodeParams& InTranscode)
		{
			TStackArrayOfPointers<float> Pointers;
			Pointers.Reserve(InTranscode.DestinationChannels.Num());
			for (FAudioBufferHandle* Handle : InTranscode.DestinationChannels)
			{
				Pointers.Add(InTranscode.Table.GetOrCreateView(*Handle, EAudioBufferInit::Uninitialized).GetData());
			}
			return Pointers;
		}

		// Discrete to Discrete
		FTranscoder GetTranscoder(const FDiscrete& InSrcType, const FDiscrete& InDstType, const FParams& InParams)
		{
			// Exact match? We can just memcpy each channel.
			// TODO. in future these could be shared-ptrs from the main CAT memory block.
			if (&InDstType == &InSrcType)
			{
				const int32 NumChannels = InDstType.NumChannels();
				return [NumChannels](const FTranscodeParams& InTranscode)
					{
						for (int32 i = 0; i < NumChannels; ++i)
						{
							PassThroughChannel(InTranscode, i, i);
						}
					};
			}

			switch (InParams.TranscodeMethod)
			{
			case EChannelTranscodeMethod::ChannelDrop:
				{
					const TArray<FDiscreteChannelTypeFamily::FSpeaker> SrcOrder = InSrcType.GetSpeakerOrder();
					const TArray<FDiscreteChannelTypeFamily::FSpeaker> DstOrder = InDstType.GetSpeakerOrder();
					const int32 NumSrcChannels = InSrcType.NumChannels();
					const int32 NumDstChannels = InDstType.NumChannels();
					return [SrcOrder, DstOrder, NumSrcChannels, NumDstChannels](const FTranscodeParams& InTranscode)
						{
							checkSlow(InTranscode.SourceChannels.Num() == NumSrcChannels);
							checkSlow(InTranscode.DestinationChannels.Num() == NumDstChannels);
							// Forward everything the destination wants, and nothing else.
							for (int32 i = 0; i < NumDstChannels; ++i)
							{
								const FName DstSpeaker = DstOrder[i].ID;
								if (const int32 SrcChannelIndex = SrcOrder.IndexOfByPredicate([DstSpeaker](const FDiscreteChannelTypeFamily::FSpeaker& InSpeaker) { return InSpeaker.ID == DstSpeaker; });
									SrcChannelIndex != INDEX_NONE)
								{
									PassThroughChannel(InTranscode, SrcChannelIndex, i);
								}
								else
								{
									InTranscode.Table.Release(*InTranscode.DestinationChannels[i]);
								}
							}
						};
				}

			case EChannelTranscodeMethod::MixUpOrDown:
				{
					if (TArray<float> Gains; MakeGainMatrixFrom(InSrcType, InDstType, Gains))
					{
						return [MixGains = MoveTemp(Gains)](const FTranscodeParams& InTranscode)
							{
								const FSourceViews Source = GatherSourceViews(InTranscode);
								TStackArrayOfPointers<float> Destination = GatherDestination(InTranscode);
								MultiMonoSparseMixUpOrDown(Source, Destination, InTranscode.NumFrames, MixGains);
							};
					}
				}
			}
			// fail.
			return {};
		}

		static void ComputeSpeakerAmbisonicGains(const int32 InOrder, const FDiscreteChannelTypeFamily::FSpeaker& InSpeaker, TArrayView<float> OutGains)
		{
			const FVector2f Direction = GetAmbiXDirection(InSpeaker);
			FSphericalHarmonicCalculator::ComputeAmbiXChannelGains(InOrder, Direction.X, Direction.Y, OutGains);
		}

		// Discrete to Ambisonics
		FTranscoder GetTranscoder(const FDiscrete& InFromType, const FSoundfield& InToType, const FParams&)
		{
			const TArray<FDiscreteChannelTypeFamily::FSpeaker>& Speakers = InFromType.GetSpeakerOrder();
			TArray<TArray<float>> AllChannelGainArrays;
			AllChannelGainArrays.SetNum(InFromType.NumChannels());

			for (int32 i = 0; i < InFromType.NumChannels(); ++i)
			{
				const FDiscreteChannelTypeFamily::FSpeaker& Speaker = Speakers[i];
			
				TArray<float>& GainArray = AllChannelGainArrays[i];
				GainArray.SetNumZeroed(InToType.NumChannels());

				if (Speaker.IsLFE() || !Speaker.bIsSpatialized)
				{
					continue;
				}
			
				ComputeSpeakerAmbisonicGains(InToType.GetAmbisonicsOrder(), Speaker, GainArray);
			}
	
			return [Gains = MoveTemp(AllChannelGainArrays)](const FTranscodeParams& InTranscode)
				{
					const FSourceViews Source = GatherSourceViews(InTranscode);
					TStackArrayOfPointers<float> Destination = GatherDestination(InTranscode);

					for (float* DestinationChannel : Destination)
					{
						FMemory::Memzero(DestinationChannel, sizeof(float) * InTranscode.NumFrames);
					}

					// An absent speaker encodes to nothing, which EncodeMonoAmbisonicMixIn early-outs on.
					for (int32 SourceChannelIndex = 0; SourceChannelIndex < Source.Num(); ++SourceChannelIndex)
					{
						EncodeMonoAmbisonicMixIn(Source[SourceChannelIndex], Destination, Gains[SourceChannelIndex]);
					}
				};
		}
	
		// Discrete to Composite
		FTranscoder GetTranscoder(const FDiscrete& InFrom,	const FComposite&	InTo,	const FParams&)
		{
			return {}; // TBD.
		}
		
		// Ambisonics to Discrete
		FTranscoder GetTranscoder(const FSoundfield& InFromType, const FDiscrete& InToType, const FParams&)
		{
			TArray<TArray<float>> AllChannelGainArrays = GetAmbisonicDecodeGains(InFromType.GetAmbisonicsOrder(), InToType);

			return [NumSpeakers = InToType.NumChannels(), Gains = MoveTemp(AllChannelGainArrays)](const FTranscodeParams& InTranscode)
				{
					// Every speaker decodes from every ambisonic channel, so nothing passes through.
					const FSourceViews Source = GatherSourceViews(InTranscode);

					for (int32 i = 0; i < NumSpeakers; ++i)
					{
						const TArrayView<float> DstChannel = InTranscode.Table.GetOrCreateView(*InTranscode.DestinationChannels[i], EAudioBufferInit::Uninitialized);
						FMemory::Memzero(DstChannel.GetData(), DstChannel.NumBytes()); // Decoder is MixIn.
						DecodeMonoAmbisonicSparseMixIn(Source, DstChannel, Gains[i]);
					}
				};
		}

		// Ambisonics to Ambisonics
		FTranscoder GetTranscoder(const FSoundfield& InFromType,const FSoundfield& InToType, const FParams& InParams)
		{
			// Ambisonics to Ambisonics
			if (&InToType == &InFromType)
			{
				// Same, so forward.
				return [](const FTranscodeParams& InTranscode)
					{
						for (int32 i = 0; i < InTranscode.SourceChannels.Num(); ++i)
						{
							PassThroughChannel(InTranscode, i, i);
						}
					};
			}

			const int32 NumChannelsToCopy = FMath::Min(InToType.NumChannels(), InFromType.NumChannels());
			return [NumChannelsToCopy](const FTranscodeParams& InTranscode)
				{
					checkSlow(InTranscode.SourceChannels.Num() >= NumChannelsToCopy);
					checkSlow(InTranscode.DestinationChannels.Num() >= NumChannelsToCopy);
					for (int32 i = 0; i < NumChannelsToCopy; ++i)
					{
						PassThroughChannel(InTranscode, i, i);
					}

					// Channels the lower order does not carry read absent rather than as zeros.
					for (int32 i = NumChannelsToCopy; i < InTranscode.DestinationChannels.Num(); ++i)
					{
						InTranscode.Table.Release(*InTranscode.DestinationChannels[i]);
					}
				};
		}
		
		// Ambisonics to Composite
		FTranscoder GetTranscoder(const FSoundfield&	InFrom,	const FComposite&	InTo,	const FParams&)
		{
			return {};	// TBD.
		}
				
		static FTranscoder GetCompositeToX(const FComposite&	InFrom,	const FChannelTypeFamily&	InTo,	const FParams& InParams)
		{
			using FCoderInfo = TTuple<FComposite::FContainedType, FTranscoder>;
			TArray<FCoderInfo> Coders;
			Coders.Reserve(InFrom.NumTypes());
			for (int32 i = 0; i < InFrom.NumTypes(); ++i)
			{
				const FComposite::FContainedType* Contained = InFrom.GetType(i);
				const FChannelTypeFamily* ContainedFrom = GetChannelRegistry().FindChannel(Contained->Type);
				if (ensure(ContainedFrom))
				{
					Coders.Emplace(
						*Contained,
						FTranscoderResolver::Resolve(*ContainedFrom, InParams)
					);
				}
			}

			// Nothing would write the destination, so a scratch reused across inputs would keep the previous input's samples.
			if (Coders.IsEmpty())
			{
				return [](const FTranscodeParams& InTranscode)
					{
						for (FAudioBufferHandle* Destination : InTranscode.DestinationChannels)
						{
							InTranscode.Table.Release(*Destination);
						}
					};
			}

			if (Coders.Num() == 1)
			{
				return [Coder = Coders[0]](const FTranscodeParams& InTranscode)
					{
						Coder.Get<1>()({ InTranscode.SourceChannels.Slice(static_cast<int32>(Coder.Get<0>().Offset), static_cast<int32>(Coder.Get<0>().Count)), InTranscode.DestinationChannels, InTranscode.Table, InTranscode.NumFrames });
					};
			}

			return [Coders](const FTranscodeParams& InTranscode)
				{
					// Each coder writes the whole destination, so every one renders into scratch and the parts are summed in.
					// Scratch takes no readers and the destination is never forwarded into, so no source row is left with a
					// reader it doesn't have.
					const int32 NumDestinations = InTranscode.DestinationChannels.Num();
					TArray<FAudioBufferHandle, TInlineAllocator<MaxStackMultiMonoChannels>> Scratch;
					TArray<FAudioBufferHandle*, TInlineAllocator<MaxStackMultiMonoChannels>> ScratchPointers;
					Scratch.Reserve(NumDestinations);
					for (int32 Index = 0; Index < NumDestinations; ++Index)
					{
						ScratchPointers.Add(&Scratch.Emplace_GetRef(InTranscode.Table.CreateHandle(0)));
						InTranscode.Table.Release(*InTranscode.DestinationChannels[Index]);
					}

					for (const FCoderInfo& Coder : Coders)
					{
						Coder.Get<1>()({ InTranscode.SourceChannels.Slice(static_cast<int32>(Coder.Get<0>().Offset), static_cast<int32>(Coder.Get<0>().Count)), ScratchPointers, InTranscode.Table, InTranscode.NumFrames });

						// An absent part adds nothing, and a destination no part reaches stays absent.
						for (int32 Index = 0; Index < NumDestinations; ++Index)
						{
							if (const TArrayView<const float> Part = InTranscode.Table.GetView(Scratch[Index]); !Part.IsEmpty())
							{
								ArrayAddInPlace(Part, InTranscode.Table.GetOrCreateView(*InTranscode.DestinationChannels[Index]));
							}
							InTranscode.Table.Release(Scratch[Index]);
						}
					}
				};
		}	
		
		// Composite to Soundfield
		FTranscoder GetTranscoder(const FComposite&	InFrom,	const FSoundfield&	InTo,	const FParams& InParams)
		{
			return GetCompositeToX(InFrom, InTo, InParams);
		}
		// Composite to Composite
		FTranscoder GetTranscoder(const FComposite&	InFrom,	const FComposite&	InTo,	const FParams& InParams)
		{
			return GetCompositeToX(InFrom, InTo, InParams);
		} 
		
		// Composite to Discrete
		FTranscoder GetTranscoder(const FComposite&	InFrom,	const FDiscrete&	InTo,	const FParams& InParams)
		{
			return GetCompositeToX(InFrom, InTo, InParams);			
		}
	
		static void TranslateGainMatrix(
			const TArrayView<float>& InGainMatrix,
			const int32 InNumInputChannels,
			const int32 InNumOutputChannels,
			const TArrayView<const ESpeakerShortNames>& InOldOrder,
			const TArrayView<const ESpeakerShortNames>& InNewOrder,
			TArray<float>& OutGains)
		{
			check(InOldOrder.Num() >= InNumInputChannels && InOldOrder.Num() >= InNumOutputChannels);
			// Channels not found in new order will be zeroed.
			OutGains.SetNumZeroed(InNumOutputChannels*InNumInputChannels);
		
			// Lookup (old->new).
			int32 Lookup[static_cast<int32>(ESpeakerShortNames::NumChannels)];
			for (int32& L : Lookup) 
			{ 
				L = INDEX_NONE; 
			}
			
			for (int32 i = 0; i < InOldOrder.Num(); ++i)
			{
				Lookup[static_cast<int32>(InOldOrder[i])] = InNewOrder.IndexOfByKey(InOldOrder[i]);
			}
		
			// Translate.
			for (int32 InputChannelIndex=0; InputChannelIndex < InNumInputChannels; ++InputChannelIndex)
			{
				// This input channel has a mapping in the new?
				const ESpeakerShortNames OldIn = InOldOrder[InputChannelIndex];
				if (const int32 NewIn = Lookup[static_cast<int32>(OldIn)]; NewIn != INDEX_NONE)
				{
					for (int32 OutputChannelIndex=0; OutputChannelIndex < InNumOutputChannels; ++OutputChannelIndex)
					{
						const ESpeakerShortNames OldOut = InOldOrder[OutputChannelIndex];
						if (const int32 NewOut = Lookup[static_cast<int32>(OldOut)]; NewOut != INDEX_NONE)
						{
							OutGains[(NewIn				* InNumOutputChannels)		+ NewOut] =
						InGainMatrix[(InputChannelIndex * InNumOutputChannels)		+ OutputChannelIndex];
						}
					}
				}
			}
		}
	
		static const IDiscretePanner* ChoosePanner(const FDiscreteChannelTypeFamily& InFrom, const FDiscreteChannelTypeFamily& InTo)
		{
			// Return To panner.
			// All using 2d vbap for now, so just return that.
			return InTo.GetPanner();
		}
	}
	
	// Static speakers can generate a matrix of speaker gains and cache that to avoid running the panner everytime.
	bool MakeGainMatrixFrom(const FDiscreteChannelTypeFamily& InSrc, const FDiscreteChannelTypeFamily& InDst, TArray<float>& OutMatrix)
	{
		using FSpeaker = FDiscreteChannelTypeFamily::FSpeaker;

		const int32 NumDstChannels = InDst.NumChannels();
		const int32 NumSrcChannels = InSrc.NumChannels();
		OutMatrix.SetNumZeroed(NumSrcChannels * NumDstChannels);
		const TArray<FSpeaker>& SrcOrder = InSrc.GetSpeakerOrder();
		const TArray<FSpeaker>& DstOrder = InDst.GetSpeakerOrder();
		const IDiscretePanner* Panner = ChannelAgnosticTranscoder::ChoosePanner(InSrc, InDst);

		bool bAnyRouted = false;
		for (int32 SrcIndex = 0; SrcIndex < NumSrcChannels; ++SrcIndex)
		{
			const FSpeaker& SrcSpeaker = SrcOrder[SrcIndex];
			const int32 RowOffset = SrcIndex * NumDstChannels;

			// Same ID is the same speaker, so it copies even into a reserved destination.
			if (const int32 DstIndex = InDst.FindSpeakerIndex(SrcSpeaker.ID); DstIndex != INDEX_NONE)
			{
				OutMatrix[RowOffset + DstIndex] = 1.0f;
				bAnyRouted = true;
				continue;
			}

			// Panning LFE would fold it into the mains. Dropped when the destination has no LFE. Unity into each LFE-role
			// speaker until converting between LFE counts gets its own downmix setting.
			if (SrcSpeaker.IsLFE())
			{
				for (int32 DstIndex = 0; DstIndex < NumDstChannels; ++DstIndex)
				{
					if (DstOrder[DstIndex].IsLFE())
					{
						OutMatrix[RowOffset + DstIndex] = 1.0f;
						bAnyRouted = true;
					}
				}
				continue;
			}

			if (!SrcSpeaker.bIsSpatialized || !Panner)
			{
				continue;
			}

			const IDiscretePanner::FInputParams Params {
				.AzimuthDegrees = SrcSpeaker.AzimuthDegrees,
				.ElevationDegrees = SrcSpeaker.ElevationDegrees,
				.bAllowAzimuthMirroring = true
			};
			IDiscretePanner::FOutputParams Output;
			if (Panner->ComputeGains(Params, Output))
			{
				for (const IDiscretePanner::FPanResult& Result : Output.Results)
				{
					if (Result.ChannelIndex != INDEX_NONE)
					{
						OutMatrix[RowOffset + Result.ChannelIndex] = Result.Gain;
						bAnyRouted = true;
					}
				}
			}
		}

		// An all-zero matrix is still usable when every source speaker is one the rules drop on purpose (an LFE with nowhere
		// to go, a speaker with no direction and no match), so it resolves to silence rather than to no transcoder.
		auto IsDroppedByRule = [](const FSpeaker& InSpeaker) { return InSpeaker.IsLFE() || !InSpeaker.bIsSpatialized; };
		return bAnyRouted || (!SrcOrder.IsEmpty() && Algo::AllOf(SrcOrder, IsDroppedByRule));
	}
}
