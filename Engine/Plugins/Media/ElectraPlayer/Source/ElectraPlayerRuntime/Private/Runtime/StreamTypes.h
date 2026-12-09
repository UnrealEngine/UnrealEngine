// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PlayerCore.h"
#include "PlayerTime.h"
#include "ParameterDictionary.h"
#include "MediaVideoDecoderOutput.h"
#include "MediaURLType.h"
#include "Utilities/BCP47-Helpers.h"
#include "CodecTypeFormat.h"

namespace Electra
{

	enum class EStreamType
	{
		Unsupported,
		Video,
		Audio,
		Subtitle,
	};

	static inline const TCHAR* GetStreamTypeName(EStreamType StreamType)
	{
		switch(StreamType)
		{
			case EStreamType::Video:
			{
				return TEXT("Video");
			}
			case EStreamType::Audio:
			{
				return TEXT("Audio");
			}
			case EStreamType::Subtitle:
			{
				return TEXT("Subtitle");
			}
			case EStreamType::Unsupported:
			{
				return TEXT("Unsupported");
			}
		}
		return TEXT("n/a");
	}

	static inline constexpr int32 StreamTypeToArrayIndex(EStreamType StreamType)
	{
		return StreamType == EStreamType::Video ? 0 :
			   StreamType == EStreamType::Audio ? 1 :
			   StreamType == EStreamType::Subtitle ? 2 : 3;
	}

	static inline constexpr int32 StreamTypeToArrayIndex0(EStreamType StreamType)
	{
		check(StreamType != EStreamType::Unsupported);
		return StreamType == EStreamType::Audio ? 1 : StreamType == EStreamType::Subtitle ? 2 : 0;
	}

	static inline constexpr EStreamType StreamArrayIndexToType(int32 InIndex)
	{
		return InIndex == 0 ? EStreamType::Video :
			   InIndex == 1 ? EStreamType::Audio :
			   InIndex == 2 ? EStreamType::Subtitle : EStreamType::Unsupported;
	}



	static inline FString MakePrintable4CC(uint32 InFourCC)
	{
		TCHAR tc[4];
		tc[0] = (TCHAR) ((InFourCC >> 24) & 255);
		tc[1] = (TCHAR) ((InFourCC >> 16) & 255);
		tc[2] = (TCHAR) ((InFourCC >>  8) & 255);
		tc[3] = (TCHAR) ((InFourCC >>  0) & 255);
		for(int32 i=0;i<4; ++i)
		{
			tc[i] = tc[i] >= 32 && tc[i] <= 127 ? tc[i] : TCHAR(' ');
		}
		return FString::ConstructFromPtrSize(tc, 4);
	}

	static inline EStreamType GetStreamType(const FCodecTypeFormat& InCodecTypeFormat)
	{
		return InCodecTypeFormat.Type == FCodecTypeFormat::EType::Video ? EStreamType::Video :
			   InCodecTypeFormat.Type == FCodecTypeFormat::EType::Audio ? EStreamType::Audio :
			   InCodecTypeFormat.Type == FCodecTypeFormat::EType::Subtitle ? EStreamType::Subtitle : EStreamType::Unsupported;
	}

	static inline FString GetMimeTypeWithCodec(const FCodecTypeFormat& InCodecTypeFormat)
	{
		FString mt(!InCodecTypeFormat.MimeType.IsEmpty() ? InCodecTypeFormat.MimeType : TEXT("application/mp4"));
		if (!InCodecTypeFormat.RFC6381.IsEmpty())
		{
			return mt + FString::Printf(TEXT("; codecs=\"%s\""), *InCodecTypeFormat.RFC6381);
		}
		return mt;
	}

	static inline FString GetMimeTypeWithCodecAndFeatures(const FCodecTypeFormat& InCodecTypeFormat)
	{
		if (InCodecTypeFormat.Properties.IsType<FCodecTypeFormat::FVideo>())
		{
			const FCodecTypeFormat::FVideo& vid(InCodecTypeFormat.Properties.Get<FCodecTypeFormat::FVideo>());
			if (vid.Width && vid.Height)
			{
				return GetMimeTypeWithCodec(InCodecTypeFormat) + FString::Printf(TEXT("; resolution=%ux%u"), vid.Width, vid.Height);
			}
		}
		return GetMimeTypeWithCodec(InCodecTypeFormat);
	}

	static inline bool EqualCodecTypeFormats(const FCodecTypeFormat& a, const FCodecTypeFormat& b)
	{
		if (a.Type != b.Type || a.FourCC != b.FourCC || !a.RFC6381.Equals(b.RFC6381, ESearchCase::IgnoreCase) || !a.LanguageTag.Get(true, true, true, false, false, false).Equals(b.LanguageTag.Get(true, true, true, false, false, false)))
		{
			return false;
		}
		if (a.Type == FCodecTypeFormat::EType::Video && a.Properties.IsType<FCodecTypeFormat::FVideo>() && b.Properties.IsType<FCodecTypeFormat::FVideo>())
		{
			const FCodecTypeFormat::FVideo& v1(a.Properties.Get<FCodecTypeFormat::FVideo>());
			const FCodecTypeFormat::FVideo& v2(b.Properties.Get<FCodecTypeFormat::FVideo>());
			return v1.Width == v2.Width && v1.Height == v2.Height && v1.FrameRate == v2.FrameRate;
		}
		else if (a.Type == FCodecTypeFormat::EType::Audio && a.Properties.IsType<FCodecTypeFormat::FAudio>() && b.Properties.IsType<FCodecTypeFormat::FAudio>())
		{
			const FCodecTypeFormat::FAudio& a1(a.Properties.Get<FCodecTypeFormat::FAudio>());
			const FCodecTypeFormat::FAudio& a2(b.Properties.Get<FCodecTypeFormat::FAudio>());
			return a1.SampleRate == a2.SampleRate && a1.NumChannels == a2.NumChannels && a1.ChannelConfiguration == a2.ChannelConfiguration;
		}
		else if (a.Type == FCodecTypeFormat::EType::Subtitle)
		{
			// There are presently no subtitle details to compare.
			return true;
		}
		// What has managed to pass through here is probably equivalent.
		return true;
	}

	/**
	 * Metadata of an elementary stream as specified by the playlist/manifest.
	 * This is only as correct as the information in the manifest. If any part is not listed there
	 * the information in here will be incomplete.
	 */
	struct FStreamMetadata
	{
		FCodecTypeFormat CodecTypeFormat;			//!< Stream codec information
		FString ID;									//!< ID of this stream
		int32 Bandwidth;							//!< Bandwidth required for this stream in bits per second
		int32 QualityIndex = 0;
		bool Equals(const FStreamMetadata& Other) const
		{
			return ID == Other.ID && Bandwidth == Other.Bandwidth && QualityIndex == Other.QualityIndex && EqualCodecTypeFormats(CodecTypeFormat, Other.CodecTypeFormat);
		}
	};

	/**
	 * Metadata per track type.
	 *
	 * See: https://dev.w3.org/html5/html-sourcing-inband-tracks/
	 *
	 * While this may not represent every possible "role" the presentation format may offer this is a
	 * representation that covers most of the use cases and can be applied to a variety of formats.
	 */
	struct FTrackMetadata
	{
		BCP47::FLanguageTag LanguageTagRFC5646;
		FString ID;
		FString Kind;
		FString Label;
		TOptional<FTimespan> Duration;
		TArray<FStreamMetadata> StreamDetails;
		FCodecTypeFormat HighestBandwidthCodecTypeFormat;
		int32 HighestBandwidth = 0;

		bool Equals(const FTrackMetadata& Other) const
		{
			bool bEquals = ID.Equals(Other.ID) && Kind.Equals(Other.Kind) && LanguageTagRFC5646.Get(true, true, true, false, false, false).Equals(Other.LanguageTagRFC5646.Get(true, true, true, false, false, false));
			if (bEquals)
			{
				if (StreamDetails.Num() == Other.StreamDetails.Num())
				{
					for(int32 i=0; i<StreamDetails.Num(); ++i)
					{
						if (!StreamDetails[i].Equals(Other.StreamDetails[i]))
						{
							return false;
						}
					}
					return true;
				}
			}
			return false;
		}
	};


	/**
	 * Stream selection attributes.
	 * See FTrackMetadata comments.
	 */
	struct FStreamSelectionAttributes
	{
		// Used for video, audio and subtitles or captions. This is a comma separated string of RFC-4647 language ranges
		// to match the RFC-5646 language tag provided by the stream metadata.
		TOptional<FString> Language_RFC4647;

		// Primarily used for audio selection. Should typically be set to "main" or left unset.
		TOptional<FString> Kind;

		// Preferred codec. Typically set to ensure the same track remains selected after a seek in case the same content
		// is provided with different formats. See GetCodecName()
		TOptional<FString> Codec;

		// Rarely used. Unconditionally selects a track by its index where the index is a sequential numbering from [0..n)
		// of the tracks as they are found. If the index is invalid the selection rules for kind and language are applied.
		TOptional<int32> OverrideIndex;

		bool IsSet() const
		{
			return Kind.IsSet() || Language_RFC4647.IsSet() || Codec.IsSet() || OverrideIndex.IsSet();
		}

		bool IsCompatibleWith(const FStreamSelectionAttributes& Other)
		{
			if (OverrideIndex.IsSet() && Other.OverrideIndex.IsSet() && OverrideIndex.GetValue() >= 0 && Other.OverrideIndex.GetValue() >= 0 && OverrideIndex.GetValue() != Other.OverrideIndex.GetValue())
			{
				return false;
			}
			FString Kind1 = Kind.Get(FString());
			FString Kind2 = Other.Kind.Get(FString());

			FString Lang1 = Language_RFC4647.Get(FString());
			FString Lang2 = Other.Language_RFC4647.Get(FString());

			FString Codec1 = Codec.Get(FString());
			FString Codec2 = Other.Codec.Get(FString());

			if (Kind1.IsEmpty() || Kind2.IsEmpty() || Kind1.Equals(Kind2))
			{
				return Lang1.Equals(Lang2) && Codec1.Equals(Codec2);
			}
			return false;
		}

		void Reset()
		{
			Kind.Reset();
			Language_RFC4647.Reset();
			Codec.Reset();
			OverrideIndex.Reset();
		}
		void UpdateWith(const FString& InKind, const BCP47::FLanguageTag& InLanguageTag, const FString& InCodec, int32 InOverrideIndex)
		{
			Reset();
			if (!InKind.IsEmpty())
			{
				Kind = InKind;
			}
			FString Lang5646 = InLanguageTag.Get();
			if (!Lang5646.IsEmpty())
			{
				Language_RFC4647 = MoveTemp(Lang5646);
			}
			else
			{
				Language_RFC4647.Reset();
			}
			if (!InCodec.IsEmpty())
			{
				Codec = InCodec;
			}
			if (InOverrideIndex >= 0)
			{
				OverrideIndex = InOverrideIndex;
			}
		}
		void UpdateIfOverrideSet(const FString& InKind, const BCP47::FLanguageTag& InLanguageTag, const FString& InCodec)
		{
			if (OverrideIndex.IsSet())
			{
				ClearOverrideIndex();
				Kind = InKind;
				Language_RFC4647 = InLanguageTag.Get();
				Codec = InCodec;
			}
		}
		void ClearOverrideIndex()
		{
			OverrideIndex.Reset();
		}
	};



	class FCodecSelectionPriorities
	{
	public:
		/**
		 * Initializes this selector with a priority string in the following FORMAT:
		 *   FORMAT = CLASSPRIO 0*[COMMA CLASSPRIO]
		 *   COMMA = ,
		 *   EQ = =
		 *   PRIO = 1*DIGIT
		 *   PREFIX = 1*VCHAR    ; except , = { }
		 *   CLASS = PREFIX
		 *   CODECPRIO = CLASS EQ PRIO
		 *   CLASSWITHPRIO = CODECPRIO 0*[ { CODECPRIO 0*[ COMMA CODECPRIO ] } ]
		 *   CLASSWITHOUTPRIO = CLASS 1*[ { CODECPRIO 0*[ COMMA CODECPRIO ] } ]
		 *   CLASSPRIO = CLASSWITHPRIO / CLASSWITHOUTPRIO
		 *
		 * Examples: hvc=2,hev=2,avc=1
		 *           mp4a{mp4a.40.5=0,mp4a.40.2=1}
		 *
		 * First codec priorities are given for an entire codec class (eg. "hvc").
		 * Within each class, where it makes sense, individual streams can be prioritized.
		 * Say within a class "mp4a" there are two AAC streams. One LC and one HE.
		 * To use the LC over the HE stream the "mp4a" class gives more detailed codec
		 * prefixes and their priorities like the above example.
		 *
		 * If used with DASH streams the class priority can be thought of the priority
		 * of an AdaptationSet and the stream priority of that of a Representation.
		 * User defined priorities override the @selectionPriority attribute of a
		 * DASH AdaptationSet or Representation.
		 */
		bool Initialize(const FString& ConfigurationString);
		void Append(const FCodecSelectionPriorities& InOther);
		int32 GetClassPriority(const FString& CodecSpecifierRFC6381) const;
		int32 GetStreamPriority(const FString& CodecSpecifierRFC6381) const;
	private:
		bool ParseInternal(const FString& ConfigurationString);
		struct FStreamPriority
		{
			FString Prefix;
			int32 Priority = -1;
		};
		struct FClassPriority
		{
			FString Prefix;
			int32 Priority = -1;
			TArray<FStreamPriority> StreamPriorities;
		};
		TArray<FClassPriority> ClassPriorities;
	};



	struct FPlayerSequenceState
	{
		FPlayerSequenceState()
		{
			Reset();
		}
		void Reset()
		{
			PrimaryIndex = 0;
			SecondaryIndex = 0;
		}
		int64 GetSequenceIndex() const
		{
			return (int64(PrimaryIndex) << 32) + int64(SecondaryIndex);
		}
		void SetSequenceIndex(int64 SequenceIndex)
		{
			check(SequenceIndex >= 0);	// should be the case in Electra at all times
			PrimaryIndex = int32(SequenceIndex >> 32);
			SecondaryIndex = int32(SequenceIndex);
		}

		int32	PrimaryIndex;
		int32	SecondaryIndex;
	};


	namespace StreamCodecInformationOptions
	{
		static const FName PresentationTimeOffset(TEXT("PresentationTimeOffset"));
		static const FName EncryptionScheme(TEXT("EncryptionScheme"));
	}

} // namespace Electra


