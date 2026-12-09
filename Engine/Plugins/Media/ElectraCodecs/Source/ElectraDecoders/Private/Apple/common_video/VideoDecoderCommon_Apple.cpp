// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "common_video/VideoDecoderCommon_Apple.h"

#ifdef ELECTRA_DECODERS_ENABLE_APPLE

#include "DecoderErrors_Apple.h"
#include "ElectraDecodersUtils.h"
#include "Utils/MPEG/ElectraUtilsMPEGVideo_H264.h"
#include "Utils/MPEG/ElectraUtilsMPEGVideo_H265.h"
#include "Utils/Google/ElectraUtilsVPxVideo.h"
#include "Utils/AOMedia/ElectraUtilsAV1Video.h"
#include "Utils/MPEG/ElectraBitstreamProcessor_H264.h"
#include "Utils/MPEG/ElectraBitstreamProcessor_H265.h"
#include "Utils/Google/ElectraBitstreamProcessorVPx.h"
#include "Utils/AOMedia/ElectraBitstreamProcessor_AV1.h"
#include "Utils/ElectraBitstreamProcessorGenericVideo.h"

#include "IElectraDecoderFeaturesAndOptions.h"
#include "IElectraDecoderOutputVideo.h"

#include "ElectraDecodersModule.h"
#include "PixelFormat.h"

#include "Apple/AppleElectraDecoderPlatformOutputFormatTypes.h"

#include <CoreMedia/CoreMedia.h>
#include <VideoToolbox/VideoToolbox.h>

/*********************************************************************************************************************/

class FElectraVideoDecoderCommon_Apple;


class FElectraVideoDecoderOutputCommon_Apple : public IElectraDecoderVideoOutput, public IElectraDecoderVideoOutputImageBuffers
{
public:
	virtual ~FElectraVideoDecoderOutputCommon_Apple()
	{
		ReleaseOutputBuffer();
	}

	FTimespan GetPTS() const override
	{ return PTS; }
	uint64 GetUserValue() const override
	{ return UserValue; }

	EOutputType GetOutputType() const override
	{ return EOutputType::Output; }
	int32 GetWidth() const override
	{ return Width - Crop.Left - Crop.Right; }
	int32 GetHeight() const override
	{ return Height - Crop.Top - Crop.Bottom; }
	int32 GetDecodedWidth() const override
	{ return Width; }
	int32 GetDecodedHeight() const override
	{ return Height; }
	FElectraVideoDecoderOutputCropValues GetCropValues() const override
	{ return Crop; }
	int32 GetAspectRatioW() const override
	{ return AspectW; }
	int32 GetAspectRatioH() const override
	{ return AspectH; }
	int32 GetFrameRateNumerator() const override
	{ return FrameRateN; }
	int32 GetFrameRateDenominator() const override
	{ return FrameRateD; }
	int32 GetNumberOfBits() const override
	{ return NumBits; }
	void GetExtraValues(TMap<FString, FVariant>& OutExtraValues) const override
	{ OutExtraValues = ExtraValues; }
	void* GetPlatformOutputHandle(EElectraDecoderPlatformOutputHandleType InTypeOfHandle) const override
	{
		if (InTypeOfHandle == EElectraDecoderPlatformOutputHandleType::ImageBuffers)
		{
			return static_cast<IElectraDecoderVideoOutputImageBuffers*>(const_cast<FElectraVideoDecoderOutputCommon_Apple*>(this));
		}
		return nullptr;
	}
	IElectraDecoderVideoOutput::EImageCopyResult CopyPlatformImage(IElectraDecoderVideoOutputCopyResources* InCopyResources) const override
	{ return IElectraDecoderVideoOutput::EImageCopyResult::NotSupported; }

	// Methods from IElectraDecoderVideoOutputImageBuffers
	uint32 GetCodec4CC() const override
	{
		return Codec4CC;
	}
	int32 GetNumberOfBuffers() const override
	{
		return 1;
	}
	TSharedPtr<TArray64<uint8>, ESPMode::ThreadSafe> GetBufferDataByIndex(int32 InBufferIndex) const override
	{
		return nullptr;
	}
	void* GetBufferTextureByIndex(int32 InBufferIndex) const override
	{
		return InBufferIndex == 0 ? ImageBuffer : nullptr;
	}
	virtual bool GetBufferTextureSyncByIndex(int32 InBufferIndex, FElectraDecoderOutputSync& SyncObject) const override
	{
		return false;
	}
	EPixelFormat GetBufferFormatByIndex(int32 InBufferIndex) const override
	{
		return PixelFormat;
	}
	EElectraTextureSamplePixelEncoding GetBufferEncodingByIndex(int32 InBufferIndex) const override
	{
		return PixelEncoding;
	}
	int32 GetBufferPitchByIndex(int32 InBufferIndex) const override
	{
		return Pitch;
	}

public:
	void ReleaseOutputBuffer()
	{
		if (ImageBuffer)
		{
			CFRelease(ImageBuffer);
			ImageBuffer = nullptr;
		}
	}

	FTimespan PTS;
	uint64 UserValue = 0;

	FElectraVideoDecoderOutputCropValues Crop;
	uint32 Codec4CC = 0;
	int32 Width = 0;
	int32 Height = 0;
	int32 Pitch = 0;
	int32 NumBits = 0;
	int32 AspectW = 1;
	int32 AspectH = 1;
	int32 FrameRateN = 0;
	int32 FrameRateD = 0;
	EPixelFormat PixelFormat = EPixelFormat::PF_Unknown;
	EElectraTextureSamplePixelEncoding PixelEncoding = EElectraTextureSamplePixelEncoding::Native;
	TMap<FString, FVariant> ExtraValues;

	CVImageBufferRef ImageBuffer = nullptr;
};



class FElectraVideoDecoderCommon_Apple : public IElectraVideoDecoderCommon_Apple
{
	// The decoder may not output frames in display order depending on the presence of B-frames.
	// We may need to hold back a number of frames and sort them by PTS to get them in display order.
	// This value can be configured using the "max_output_buffers" additional option.
	static constexpr int32 kDefaultNumReorderFrames = 5;
	
public:
	FElectraVideoDecoderCommon_Apple(const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions);
	virtual ~FElectraVideoDecoderCommon_Apple();

	IElectraDecoder::EType GetType() const override
	{ return IElectraDecoder::EType::Video; }

	void GetFeatures(TMap<FString, FVariant>& OutFeatures) const override;

	FError GetError() const override;

	void Close() override;
	IElectraDecoder::ECSDCompatibility IsCompatibleWith(const TMap<FString, FVariant>& CSDAndAdditionalOptions) override;
	bool ResetToCleanStart() override;

	EDecoderError DecodeAccessUnit(const FInputAccessUnit& InInputAccessUnit, const TMap<FString, FVariant>& InAdditionalOptions) override;
	EDecoderError SendEndOfData() override;
	EDecoderError Flush() override;
	EOutputStatus HaveOutput() override;
	TSharedPtr<IElectraDecoderOutput, ESPMode::ThreadSafe> GetOutput() override;

	TSharedPtr<IElectraDecoderBitstreamProcessor, ESPMode::ThreadSafe> CreateBitstreamProcessor() override
	{
		TMap<FString, FVariant> DecoderFeatures;
		GetFeatures(DecoderFeatures);
		switch(ActiveCodec)
		{
			case ECodec::AVC:
				return FElectraDecoderBitstreamProcessorH264::Create(DecoderFeatures, InitialCodecFormat, InitialCreationOptions);
			case ECodec::HEVC:
				return FElectraDecoderBitstreamProcessorH265::Create(DecoderFeatures, InitialCodecFormat, InitialCreationOptions);
			case ECodec::VP9:
				return FElectraDecoderBitstreamProcessorVPx::Create(DecoderFeatures, InitialCodecFormat, InitialCreationOptions);
			case ECodec::AV1:
				return FElectraDecoderBitstreamProcessorAV1::Create(DecoderFeatures, InitialCodecFormat, InitialCreationOptions);
			default:
				return FElectraDecoderBitstreamProcessorGenericVideo::Create(DecoderFeatures, InitialCodecFormat, InitialCreationOptions);
		}
	}

	void Suspend() override;
	void Resume() override;

private:
	struct FVideoInfo
	{
		int32 Width = 0;
		int32 Height = 0;
		int32 CropRight = 0;
		int32 CropBottom = 0;
		int32 AspectW = 1;
		int32 AspectH = 1;
		int32 FrameRateN = 0;
		int32 FrameRateD = 0;
	};

	struct FDecoderHandle
	{
		FDecoderHandle() = default;

		~FDecoderHandle()
		{
			Close();
		}

		void Close()
		{
			if (DecompressionSession)
			{
				// Note: Do not finish delayed frames here. We don't want them and have to destroy the session immediately!
				//VTDecompressionSessionFinishDelayedFrames(DecompressionSession);
				VTDecompressionSessionWaitForAsynchronousFrames(DecompressionSession);
				VTDecompressionSessionInvalidate(DecompressionSession);
				CFRelease(DecompressionSession);
				DecompressionSession = nullptr;
			}
			if (FormatDescription)
			{
				CFRelease(FormatDescription);
				FormatDescription = nullptr;
			}
		}

		void Drain()
		{
			if (DecompressionSession)
			{
				// This waits until all pending frames have been processed.
				VTDecompressionSessionWaitForAsynchronousFrames(DecompressionSession);
			}
		}

		bool IsCompatibleWith(CMFormatDescriptionRef NewFormatDescription)
		{
			if (DecompressionSession)
			{
				Boolean bIsCompatible = VTDecompressionSessionCanAcceptFormatDescription(DecompressionSession, NewFormatDescription);
				return bIsCompatible;
			}
			return false;
		}
		CMFormatDescriptionRef FormatDescription = nullptr;
		VTDecompressionSessionRef DecompressionSession = nullptr;
	};

	struct FDecoderInput
	{
		FInputAccessUnit AccessUnit;
		TMap<FString, FVariant> AdditionalOptions;
		FVideoInfo VideoInfo;
		bool bDropOutput = false;
	};

	struct FDecodedImage
	{
		FDecodedImage() = default;

		FDecodedImage(const FDecodedImage& rhs) : ImageBufferRef(nullptr)
		{
			InternalCopy(rhs);
		}

		FDecodedImage& operator=(const FDecodedImage& rhs)
		{
			if (this != &rhs)
			{
				InternalCopy(rhs);
			}
			return *this;
		}

		bool operator<(const FDecodedImage& rhs) const
		{
			return SourceInfo->AccessUnit.PTS < rhs.SourceInfo->AccessUnit.PTS;
		}

		void SetImageBufferRef(CVImageBufferRef InImageBufferRef)
		{
			if (ImageBufferRef)
			{
				CFRelease(ImageBufferRef);
				ImageBufferRef = nullptr;
			}
			if (InImageBufferRef)
			{
				CFRetain(InImageBufferRef);
				ImageBufferRef = InImageBufferRef;
			}
		}

		CVImageBufferRef ReleaseImageBufferRef()
		{
			CVImageBufferRef ref = ImageBufferRef;
			ImageBufferRef = nullptr;
			return ref;
		}

		~FDecodedImage()
		{
			if (ImageBufferRef)
			{
				CFRelease(ImageBufferRef);
			}
		}
		TSharedPtr<FDecoderInput, ESPMode::ThreadSafe>	SourceInfo;
	private:
		void InternalCopy(const FDecodedImage& rhs)
		{
			SourceInfo = rhs.SourceInfo;
			SetImageBufferRef(rhs.ImageBufferRef);
		}
		CVImageBufferRef ImageBufferRef = nullptr;
	};

	enum class EDecodeState
	{
		Decoding,
		Draining
	};

	void DecodeCallback(void* pSrcRef, OSStatus status, VTDecodeInfoFlags infoFlags, CVImageBufferRef imageBuffer, CMTime presentationTimeStamp, CMTime presentationDuration);
	static void _DecodeCallback(void* pUser, void* pSrcRef, OSStatus status, VTDecodeInfoFlags infoFlags, CVImageBufferRef imageBuffer, CMTime presentationTimeStamp, CMTime presentationDuration)
	{ static_cast<FElectraVideoDecoderCommon_Apple*>(pUser)->DecodeCallback(pSrcRef, status, infoFlags, imageBuffer, presentationTimeStamp, presentationDuration); }

	bool PostError(int32_t ApiReturnValue, FString Message, int32 Code);

	bool GetVideoInfoFromOptions(const FInputAccessUnit& InInputAccessUnit, const TMap<FString, FVariant>& InOptions);
	bool CreateFormatDescriptionFromOptions(CMFormatDescriptionRef& OutFormatDescription, const FInputAccessUnit* InInputAccessUnit, const TMap<FString, FVariant>& InOptions);

	bool InternalDecoderCreate(const FInputAccessUnit& InInputAccessUnit, const TMap<FString, FVariant>& InAdditionalOptions);
	void InternalDecoderDestroy();
	void InternalFlushAllInputAndOutput();

	bool CheckForAvailableOutput();
	enum class EConvertResult
	{
		Success,
		Failure,
		GotEOS
	};
	EConvertResult ConvertDecoderOutput();

	enum class ECodec
	{
		Undefined,
		AVC,
		HEVC,
		VP9,
		AV1
	};

	ECodec ActiveCodec = ECodec::Undefined;
	Electra::FCodecTypeFormat InitialCodecFormat;
	TMap<FString, FVariant> InitialCreationOptions;

	IElectraDecoder::FError LastError;

	FCriticalSection InDecoderInputLock;
	TArray<TSharedPtr<FDecoderInput, ESPMode::ThreadSafe>> InDecoderInput;

	TSharedPtr<FElectraVideoDecoderOutputCommon_Apple, ESPMode::ThreadSafe> CurrentOutput;
	FVideoInfo CurrentVideoInfo;

	TSharedPtr<FDecoderHandle, ESPMode::ThreadSafe> Decoder;

	FCriticalSection ReadyImageMutex;
	TArray<FDecodedImage> ReadyImages;

	EDecodeState DecodeState = EDecodeState::Decoding;
	bool bNewDecoderRequired = false;

	int32 NumReorderFrames = kDefaultNumReorderFrames;
};


void IElectraVideoDecoderCommon_Apple::PlatformGetSupportedConfigurations(TArray<FSupportedConfiguration>& OutSupportedConfigurations,  uint32 InCodec4CC)
{
	OutSupportedConfigurations.Empty();
	if (InCodec4CC == ElectraDecodersUtil::Make4CC('a','v','c','1') || InCodec4CC == ElectraDecodersUtil::Make4CC('a','v','c','3'))
	{
		OutSupportedConfigurations.Emplace(IElectraVideoDecoderCommon_Apple::FSupportedConfiguration(-1, 52 /*level 5.2*/, 120, 3840*2160));
	}
	else if (InCodec4CC == ElectraDecodersUtil::Make4CC('h','v','c','1') || InCodec4CC == ElectraDecodersUtil::Make4CC('h','e','v','1'))
	{
		OutSupportedConfigurations.Emplace(IElectraVideoDecoderCommon_Apple::FSupportedConfiguration(1, 156 /*level 5.2*/, 120, 4096*2160));
		OutSupportedConfigurations.Emplace(IElectraVideoDecoderCommon_Apple::FSupportedConfiguration(2, 156 /*level 5.2*/, 120, 4096*2160));
	}
}


void IElectraVideoDecoderCommon_Apple::GetConfigurationOptions(TMap<FString, FVariant>& OutOptions)
{
	OutOptions.Emplace(IElectraDecoderFeature::MinimumNumberOfOutputFrames, FVariant((int32)8));
	OutOptions.Emplace(IElectraDecoderFeature::IsAdaptive, FVariant(false));
	// We do not want the length of the NAL unit to be replaced with a startcode!
	OutOptions.Emplace(IElectraDecoderFeature::StartcodeToLength, FVariant(int32(0)));

	OutOptions.Emplace(IElectraDecoderFeature::NeedReplayDataOnDecoderLoss, FVariant(true));
	OutOptions.Emplace(IElectraDecoderFeature::MustBeSuspendedInBackground, FVariant(true));
	OutOptions.Emplace(IElectraDecoderFeature::SupportsDroppingOutput, FVariant(true));
}

TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe> IElectraVideoDecoderCommon_Apple::Create(const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions)
{
	TSharedPtr<FElectraVideoDecoderCommon_Apple, ESPMode::ThreadSafe> New = MakeShared<FElectraVideoDecoderCommon_Apple>(InCodecFormat, InAdditionalOptions);
	return New;
}

FElectraVideoDecoderCommon_Apple::FElectraVideoDecoderCommon_Apple(const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions)
	: InitialCodecFormat(InCodecFormat)
	, InitialCreationOptions(InAdditionalOptions)
{
	const int32 MaxOutputBuffers = static_cast<int32>(ElectraDecodersUtil::GetVariantValueSafeU64(InitialCreationOptions, TEXT("max_output_buffers"), kDefaultNumReorderFrames));
	NumReorderFrames = FMath::Max(MaxOutputBuffers, 1);
	switch(InCodecFormat.FourCC)
	{
		case ElectraDecodersUtil::Make4CC('a','v','c','1'):
		case ElectraDecodersUtil::Make4CC('a','v','c','3'):
		{
			ActiveCodec = ECodec::AVC;
			break;
		}
		case ElectraDecodersUtil::Make4CC('h','v','c','1'):
		case ElectraDecodersUtil::Make4CC('h','e','v','1'):
		{
			ActiveCodec = ECodec::HEVC;
			break;
		}
		case ElectraDecodersUtil::Make4CC('v','p','0','9'):
		{
			ActiveCodec = ECodec::VP9;
			break;
		}
		case ElectraDecodersUtil::Make4CC('a','v','0','1'):
		{
			ActiveCodec = ECodec::AV1;
			break;
		}
		default:
		{
			ActiveCodec = ECodec::Undefined;
			break;
		}
	}
}

FElectraVideoDecoderCommon_Apple::~FElectraVideoDecoderCommon_Apple()
{
	// Close() must have been called already!
	check(LastError.Code == ERRCODE_INTERNAL_ALREADY_CLOSED);
	// We do it nonetheless...
	Close();
}

bool FElectraVideoDecoderCommon_Apple::GetVideoInfoFromOptions(const FInputAccessUnit& InInputAccessUnit, const TMap<FString, FVariant>& InOptions)
{
	if (ActiveCodec == ECodec::AVC)
	{
		TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("csd"));
		if (SidebandData.Num())
		{
			TArray<ElectraDecodersUtil::MPEG::H264::FNaluInfo> NALUs;
			ElectraDecodersUtil::MPEG::H264::ParseBitstreamForNALUs(NALUs, SidebandData.GetData(), SidebandData.Num());
			for(int32 i=0; i<NALUs.Num(); ++i)
			{
				if (NALUs[i].Type == 7)
				{
					TSharedPtr<ElectraDecodersUtil::MPEG::H264::FSequenceParameterSet, ESPMode::ThreadSafe> NewSPS = MakeShared<ElectraDecodersUtil::MPEG::H264::FSequenceParameterSet, ESPMode::ThreadSafe>();
					if (ElectraDecodersUtil::MPEG::H264::ParseSequenceParameterSet(*NewSPS, ElectraDecodersUtil::AdvancePointer(SidebandData.GetData(), NALUs[i].Offset + NALUs[i].UnitLength), NALUs[i].Size))
					{
						NewSPS->GetDisplaySize(CurrentVideoInfo.Width, CurrentVideoInfo.Height);
						CurrentVideoInfo.CropRight = NewSPS->GetWidth() - CurrentVideoInfo.Width;
						CurrentVideoInfo.CropBottom = NewSPS->GetHeight() - CurrentVideoInfo.Height;
						NewSPS->GetAspect(CurrentVideoInfo.AspectW, CurrentVideoInfo.AspectH);
						auto fr = NewSPS->GetTiming();
						CurrentVideoInfo.FrameRateN = static_cast<int32>(fr.Num);
						CurrentVideoInfo.FrameRateD = static_cast<int32>(fr.Denom);
						return true;
					}
					else
					{
						break;
					}
				}
			}
			PostError(0, TEXT("Failed to parse codec specific data"), ERRCODE_INTERNAL_FAILED_TO_PARSE_CSD);
		}
	}
	else if (ActiveCodec == ECodec::HEVC)
	{
		TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("csd"));
		if (SidebandData.Num())
		{
			TArray<ElectraDecodersUtil::MPEG::H265::FNaluInfo> NALUs;
			ElectraDecodersUtil::MPEG::H265::ParseBitstreamForNALUs(NALUs, SidebandData.GetData(), SidebandData.Num());
			for(int32 i=0; i<NALUs.Num(); ++i)
			{
				if (NALUs[i].Type == 33)
				{
					TSharedPtr<ElectraDecodersUtil::MPEG::H265::FSequenceParameterSet, ESPMode::ThreadSafe> NewSPS = MakeShared<ElectraDecodersUtil::MPEG::H265::FSequenceParameterSet, ESPMode::ThreadSafe>();
					if (ElectraDecodersUtil::MPEG::H265::ParseSequenceParameterSet(*NewSPS, ElectraDecodersUtil::AdvancePointer(SidebandData.GetData(), NALUs[i].Offset + NALUs[i].UnitLength), NALUs[i].Size))
					{
						NewSPS->GetDisplaySize(CurrentVideoInfo.Width, CurrentVideoInfo.Height);
						CurrentVideoInfo.CropRight = NewSPS->GetWidth() - CurrentVideoInfo.Width;
						CurrentVideoInfo.CropBottom = NewSPS->GetHeight() - CurrentVideoInfo.Height;
						NewSPS->GetAspect(CurrentVideoInfo.AspectW, CurrentVideoInfo.AspectH);
						auto fr = NewSPS->GetTiming();
						CurrentVideoInfo.FrameRateN = static_cast<int32>(fr.Num);
						CurrentVideoInfo.FrameRateD = static_cast<int32>(fr.Denom);
						return true;
					}
					else
					{
						break;
					}
				}
			}
			PostError(0, TEXT("Failed to parse codec specific data"), ERRCODE_INTERNAL_FAILED_TO_PARSE_CSD);
		}
	}
	else if (ActiveCodec == ECodec::VP9)
	{
		ElectraDecodersUtil::VPxVideo::FVP9UncompressedHeader Header;
		if (ElectraDecodersUtil::VPxVideo::ParseVP9UncompressedHeader(Header, InInputAccessUnit.Data, InInputAccessUnit.DataSize))
		{
			CurrentVideoInfo = {};
			CurrentVideoInfo.Width = Header.frame_width;
			CurrentVideoInfo.Height = Header.frame_height;
			return true;
		}
	}
	else if (ActiveCodec == ECodec::AV1)
	{
		// A sync sample is required to carry a sequence header OBU. If it does not, fall back to the one in the av1C configOBUs.
		ElectraDecodersUtil::AV1Video::FSequenceHeader SequenceHeader;
		bool bHaveSequenceHeader = ElectraDecodersUtil::AV1Video::FindAndParseSequenceHeader(SequenceHeader, nullptr, (const uint8*)InInputAccessUnit.Data, InInputAccessUnit.DataSize);
		if (!bHaveSequenceHeader)
		{
			TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("dcr"));
			ElectraDecodersUtil::AV1Video::FAV1CodecConfigurationRecord dcr;
			if (SidebandData.Num() > 4 && dcr.Parse(SidebandData))
			{
				const TArray<uint8>& ConfigOBUs = dcr.GetCodecSpecificData();
				bHaveSequenceHeader = ElectraDecodersUtil::AV1Video::FindAndParseSequenceHeader(SequenceHeader, nullptr, ConfigOBUs.GetData(), ConfigOBUs.Num());
			}
		}
		if (bHaveSequenceHeader)
		{
			CurrentVideoInfo = {};
			CurrentVideoInfo.Width = (int32)SequenceHeader.max_frame_width_minus_1 + 1;
			CurrentVideoInfo.Height = (int32)SequenceHeader.max_frame_height_minus_1 + 1;
			if (SequenceHeader.timing_info_present_flag && SequenceHeader.timing_info.equal_picture_interval)
			{
				const uint64 Num = SequenceHeader.timing_info.time_scale;
				const uint64 Denom = (uint64)SequenceHeader.timing_info.num_units_in_display_tick * ((uint64)SequenceHeader.timing_info.num_ticks_per_picture_minus_1 + 1);
				if (Num && Denom && Num <= TNumericLimits<int32>::Max() && Denom <= TNumericLimits<int32>::Max())
				{
					CurrentVideoInfo.FrameRateN = (int32)Num;
					CurrentVideoInfo.FrameRateD = (int32)Denom;
				}
			}
			return true;
		}
	}
	return false;
}

bool FElectraVideoDecoderCommon_Apple::CreateFormatDescriptionFromOptions(CMFormatDescriptionRef& OutFormatDescription, const FInputAccessUnit* InInputAccessUnit, const TMap<FString, FVariant>& InOptions)
{
	auto GetColorPrimaries = [](uint8 InCP) -> CFStringRef
	{
		switch(InCP)
		{
			case 1:		return kCMFormatDescriptionColorPrimaries_ITU_R_709_2;
			case 5:		return kCMFormatDescriptionColorPrimaries_EBU_3213;                     // BT.47
			case 6:
			case 7:		return kCMFormatDescriptionColorPrimaries_SMPTE_C;                      // SMPTE
			case 9:		return kCMFormatDescriptionColorPrimaries_ITU_R_2020;
			case 11:	return kCMFormatDescriptionColorPrimaries_DCI_P3;                       // SMPTE
			case 12:	return kCMFormatDescriptionColorPrimaries_P3_D65;                       // SMPTE
			default:	return nullptr;
		}
	};

	auto GetYCbCrMatrix = [](uint8 InMC) -> CFStringRef
	{
		switch(InMC)
		{
			case 1:		return kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2;
			case 5:
			case 6:		return kCMFormatDescriptionYCbCrMatrix_ITU_R_601_4;                     // SMPTE
			case 7:		return kCMFormatDescriptionYCbCrMatrix_SMPTE_240M_1995;
			case 9:		return kCMFormatDescriptionYCbCrMatrix_ITU_R_2020;                      // non-c
			default:	return nullptr;
		}
	};

	// Returns the transfer function, and for the pure gamma code points also the gamma level to
	// be set alongside it. Returns nullptr when there is no CoreMedia equivalent.
	auto GetTransferFunction = [](uint8 InTC, double& OutGammaLevel) -> CFStringRef
	{
		OutGammaLevel = 0.0;
		switch(InTC)
		{
			case 1:
			case 6:
				return kCMFormatDescriptionTransferFunction_ITU_R_709_2;
			case 14:
			case 15:
				return kCMFormatDescriptionTransferFunction_ITU_R_2020;         // BT.2020 10 and 12 bit
			case 4:
				OutGammaLevel = 2.2;
				return kCMFormatDescriptionTransferFunction_UseGamma;
			case 5:
				OutGammaLevel = 2.8;
				return kCMFormatDescriptionTransferFunction_UseGamma;
			case 7:
				return kCMFormatDescriptionTransferFunction_SMPTE_240M_1995;
			case 8:
				return kCMFormatDescriptionTransferFunction_Linear;
			case 13:
				return kCMFormatDescriptionTransferFunction_sRGB;
			case 16:
				return kCMFormatDescriptionTransferFunction_SMPTE_ST_2084_PQ;
			case 17:
				return kCMFormatDescriptionTransferFunction_SMPTE_ST_428_1;
			case 18:
				return kCMFormatDescriptionTransferFunction_ITU_R_2100_HLG;
			default:
				return nullptr;
		}
	};

	OSStatus Result = -1;
	if (ActiveCodec == ECodec::AVC)
	{
		TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("csd"));
		if (SidebandData.Num())
		{
			TArray<ElectraDecodersUtil::MPEG::H264::FNaluInfo> NALUs;
			ElectraDecodersUtil::MPEG::H264::ParseBitstreamForNALUs(NALUs, SidebandData.GetData(), SidebandData.Num());
			int32 NumRecords = NALUs.Num();
			if (NumRecords)
			{
				uint8_t const* * DataPointers = new uint8_t const* [NumRecords];
				SIZE_T* DataSizes = new SIZE_T [NumRecords];
				for(int32 i=0; i<NumRecords; ++i)
				{
					DataPointers[i] = ElectraDecodersUtil::AdvancePointer(SidebandData.GetData(), NALUs[i].Offset + NALUs[i].UnitLength);
					DataSizes[i] = NALUs[i].Size;
				}
				Result = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, NumRecords, DataPointers, DataSizes, 4, &OutFormatDescription);
				delete [] DataPointers;
				delete [] DataSizes;
				if (Result == 0)
				{
					return true;
				}
				else if (OutFormatDescription)
				{
					CFRelease(OutFormatDescription);
					OutFormatDescription = nullptr;
				}
			}
		}
	}
	else if (ActiveCodec == ECodec::HEVC)
	{
		TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("csd"));
		if (SidebandData.Num())
		{
			TArray<ElectraDecodersUtil::MPEG::H265::FNaluInfo> NALUs;
			ElectraDecodersUtil::MPEG::H265::ParseBitstreamForNALUs(NALUs, SidebandData.GetData(), SidebandData.Num());
			int32 NumRecords = NALUs.Num();
			if (NumRecords)
			{
				uint8_t const* * DataPointers = new uint8_t const* [NumRecords];
				SIZE_T* DataSizes = new SIZE_T [NumRecords];
				CFDictionaryRef NoExtras = nullptr;
				for(int32 i=0; i<NumRecords; ++i)
				{
					DataPointers[i] = ElectraDecodersUtil::AdvancePointer(SidebandData.GetData(), NALUs[i].Offset + NALUs[i].UnitLength);
					DataSizes[i] = NALUs[i].Size;
				}
				Result = CMVideoFormatDescriptionCreateFromHEVCParameterSets(kCFAllocatorDefault, NumRecords, DataPointers, DataSizes, 4, NoExtras, &OutFormatDescription);
				delete [] DataPointers;
				delete [] DataSizes;
				if (Result == 0)
				{
					return true;
				}
				else if (OutFormatDescription)
				{
					CFRelease(OutFormatDescription);
					OutFormatDescription = nullptr;
				}
			}
		}
	}
	else if (ActiveCodec == ECodec::VP9 && InInputAccessUnit)
	{
		TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("dcr"));
		if (SidebandData.Num())
		{
			ElectraDecodersUtil::VPxVideo::FVPCodecConfigurationRecord dcr;
			ElectraDecodersUtil::VPxVideo::FVP9UncompressedHeader Header;
			if (dcr.Parse(9, SidebandData) && ElectraDecodersUtil::VPxVideo::ParseVP9UncompressedHeader(Header, InInputAccessUnit->Data, InInputAccessUnit->DataSize))
			{
				// We need the DCR to be the `vpcC` box as a full box, sp prepend the version and flags field.
				TArray<uint8> VpcCData {1,0,0,0};
				VpcCData.Append(SidebandData);

				CFDataRef VpcC = CFDataCreate(kCFAllocatorDefault, VpcCData.GetData(), (CFIndex)VpcCData.Num());
				if (VpcC)
				{
					const void* AtomKeys[]   = { CFSTR("vpcC") };
					const void* AtomValues[] = { VpcC };
					CFDictionaryRef Atoms = CFDictionaryCreate(kCFAllocatorDefault, AtomKeys, AtomValues, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
					CFRelease(VpcC);
					if (Atoms)
					{
						const void* ExtKeys[]   = { kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms };
						const void* ExtValues[] = { Atoms };

						CFMutableDictionaryRef Extensions = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
						CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, Atoms);
						CFRelease(Atoms);
						if (CFStringRef Primaries = GetColorPrimaries(dcr.GetColorInfo().colourPrimaries))
						{
							CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_ColorPrimaries, Primaries);
						}
						if (CFStringRef Matrix = GetYCbCrMatrix(dcr.GetColorInfo().matrixCoefficients))
						{
							CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_YCbCrMatrix, Matrix);
						}
						double GammaLevel = 0.0;
						if (CFStringRef Transfer = GetTransferFunction(dcr.GetColorInfo().transferCharacteristics, GammaLevel))
						{
							CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_TransferFunction, Transfer);
							if (GammaLevel != 0.0)
							{
								CFNumberRef Gamma = CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &GammaLevel);
								CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_GammaLevel, Gamma);
								CFRelease(Gamma);
							}
						}
						CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_FullRangeVideo, dcr.GetColorInfo().videoFullRangeFlag ? kCFBooleanTrue : kCFBooleanFalse);
						Result = CMVideoFormatDescriptionCreate(kCFAllocatorDefault, kCMVideoCodecType_VP9, Header.frame_width, Header.frame_height, Extensions, &OutFormatDescription);
						CFRelease(Extensions);
						if (Result == 0)
						{
							return true;
						}
						else if (OutFormatDescription)
						{
							CFRelease(OutFormatDescription);
							OutFormatDescription = nullptr;
						}
					}
				}
			}
		}
	}
	else if (ActiveCodec == ECodec::AV1 && InInputAccessUnit)
	{
		TArray<uint8> SidebandData = ElectraDecodersUtil::GetVariantValueUInt8Array(InOptions, TEXT("dcr"));
		if (SidebandData.Num())
		{
			ElectraDecodersUtil::AV1Video::FAV1CodecConfigurationRecord dcr;
			// Locate the sequence header. It should be in the av1C configOBUs, but these are optional,
			// so if absent take it from the access unit (a sync sample must carry it) and add it to the av1C.
			ElectraDecodersUtil::AV1Video::FSequenceHeader SequenceHeader;
			TArray<uint8> SequenceHeaderOBU;
			bool bHaveSequenceHeader = false;
			if (SidebandData.Num() >= 4 && dcr.Parse(SidebandData))
			{
				const TArray<uint8>& ConfigOBUs = dcr.GetCodecSpecificData();
				bHaveSequenceHeader = ElectraDecodersUtil::AV1Video::FindAndParseSequenceHeader(SequenceHeader, nullptr, ConfigOBUs.GetData(), ConfigOBUs.Num());
				if (!bHaveSequenceHeader && ElectraDecodersUtil::AV1Video::FindAndParseSequenceHeader(SequenceHeader, &SequenceHeaderOBU, (const uint8*)InInputAccessUnit->Data, InInputAccessUnit->DataSize))
				{
					// Keep the 4 byte av1C header and replace the configOBUs with the sequence header.
					SidebandData.SetNum(4);
					SidebandData.Append(SequenceHeaderOBU);
					bHaveSequenceHeader = true;
				}
			}
			if (bHaveSequenceHeader)
			{
				// The `av1C` box is a plain box (not a full box) whose payload starts with the marker and version byte (0x81).
				// This is exactly what the DCR holds, so it is passed unchanged.
				const ElectraDecodersUtil::AV1Video::FSequenceHeader::FColorConfig& ColorConfig = SequenceHeader.color_config;
				CFDataRef Av1C = CFDataCreate(kCFAllocatorDefault, SidebandData.GetData(), (CFIndex)SidebandData.Num());
				if (Av1C)
				{
					const void* AtomKeys[]   = { CFSTR("av1C") };
					const void* AtomValues[] = { Av1C };
					CFDictionaryRef Atoms = CFDictionaryCreate(kCFAllocatorDefault, AtomKeys, AtomValues, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
					CFRelease(Av1C);
					if (Atoms)
					{
						const void* ExtKeys[]   = { kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms };
						const void* ExtValues[] = { Atoms };

						CFMutableDictionaryRef Extensions = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
						CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, Atoms);
						CFRelease(Atoms);
						// The color information is taken from the sequence header since the av1C does not carry it.
						if (CFStringRef Primaries = GetColorPrimaries((uint8)ColorConfig.color_primaries))
						{
							CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_ColorPrimaries, Primaries);
						}
						if (CFStringRef Matrix = GetYCbCrMatrix((uint8)ColorConfig.matrix_coefficients))
						{
							CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_YCbCrMatrix, Matrix);
						}
						double GammaLevel = 0.0;
						if (CFStringRef Transfer = GetTransferFunction((uint8)ColorConfig.transfer_characteristics, GammaLevel))
						{
							CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_TransferFunction, Transfer);
							if (GammaLevel != 0.0)
							{
								CFNumberRef Gamma = CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &GammaLevel);
								CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_GammaLevel, Gamma);
								CFRelease(Gamma);
							}
						}
						CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_FullRangeVideo, ColorConfig.color_range ? kCFBooleanTrue : kCFBooleanFalse);
						// YCbCr without alpha
						const int32 Depth = 24;
						CFNumberRef DepthValue = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &Depth);
						CFDictionarySetValue(Extensions, kCMFormatDescriptionExtension_Depth, DepthValue);
						CFRelease(DepthValue);

						const int32 Width = (int32)SequenceHeader.max_frame_width_minus_1 + 1;
						const int32 Height = (int32)SequenceHeader.max_frame_height_minus_1 + 1;
						Result = CMVideoFormatDescriptionCreate(kCFAllocatorDefault, kCMVideoCodecType_AV1, Width, Height, Extensions, &OutFormatDescription);
						CFRelease(Extensions);
						if (Result == 0)
						{
							return true;
						}
						else if (OutFormatDescription)
						{
							CFRelease(OutFormatDescription);
							OutFormatDescription = nullptr;
						}
					}
				}
			}
		}
	}
	return false;
}


void FElectraVideoDecoderCommon_Apple::GetFeatures(TMap<FString, FVariant>& OutFeatures) const
{
	GetConfigurationOptions(OutFeatures);
}

IElectraDecoder::FError FElectraVideoDecoderCommon_Apple::GetError() const
{
	return LastError;
}

void FElectraVideoDecoderCommon_Apple::Close()
{
	ResetToCleanStart();
	// Set the error state that all subsequent calls will fail.
	PostError(0, TEXT("Already closed"), ERRCODE_INTERNAL_ALREADY_CLOSED);
}

bool FElectraVideoDecoderCommon_Apple::ResetToCleanStart()
{
	InternalDecoderDestroy();
	InternalFlushAllInputAndOutput();
	DecodeState = EDecodeState::Decoding;
	return !LastError.IsSet();
}

void FElectraVideoDecoderCommon_Apple::InternalFlushAllInputAndOutput()
{
	InDecoderInputLock.Lock();
	InDecoderInput.Empty();
	InDecoderInputLock.Unlock();

	ReadyImageMutex.Lock();
	ReadyImages.Empty();
	ReadyImageMutex.Unlock();

	CurrentOutput.Reset();
}


IElectraDecoder::ECSDCompatibility FElectraVideoDecoderCommon_Apple::IsCompatibleWith(const TMap<FString, FVariant>& CSDAndAdditionalOptions)
{
	// When we have no decoder yet then we are compatible because we will be creating a decoder when needed.
	if (!Decoder.IsValid() || !Decoder->DecompressionSession || !Decoder->FormatDescription)
	{
		return IElectraDecoder::ECSDCompatibility::Compatible;
	}

	if (ActiveCodec == ECodec::AVC || ActiveCodec == ECodec::HEVC)
	{
		CMFormatDescriptionRef NewFormatDescr = nullptr;
		if (!CreateFormatDescriptionFromOptions(NewFormatDescr, nullptr, CSDAndAdditionalOptions))
		{
			UE_LOGF(LogElectraDecoders, Warning, "No CSD provided to IsCompatibleWith(), returning to drain and reset.");
			return IElectraDecoder::ECSDCompatibility::DrainAndReset;
		}

		Boolean bIsCompatible = VTDecompressionSessionCanAcceptFormatDescription(Decoder->DecompressionSession, NewFormatDescr);
		CFRelease(NewFormatDescr);
		// We are internally resetting the decoder after draining, so returning to drain is sufficient.
		return bIsCompatible ? IElectraDecoder::ECSDCompatibility::Compatible : IElectraDecoder::ECSDCompatibility::Drain;
	}
	return IElectraDecoder::ECSDCompatibility::DrainAndReset;
}

IElectraDecoder::EDecoderError FElectraVideoDecoderCommon_Apple::DecodeAccessUnit(const FInputAccessUnit& InInputAccessUnit, const TMap<FString, FVariant>& InAdditionalOptions)
{
	// If already in error do nothing!
	if (LastError.IsSet())
	{
		return IElectraDecoder::EDecoderError::Error;
	}

	// Can not feed new input until draining has finished.
	if (DecodeState == EDecodeState::Draining)
	{
		return IElectraDecoder::EDecoderError::EndOfData;
	}

	// CSD only buffer is not handled at the moment.
	check((InInputAccessUnit.Flags & EElectraDecoderFlags::InitCSDOnly) == EElectraDecoderFlags::None);

	// If this is discardable and won't be output we do not need to handle it at all.
	if ((InInputAccessUnit.Flags & (EElectraDecoderFlags::DoNotOutput | EElectraDecoderFlags::IsDiscardable)) == (EElectraDecoderFlags::DoNotOutput | EElectraDecoderFlags::IsDiscardable))
	{
		return IElectraDecoder::EDecoderError::None;
	}

	// If there is pending output it is very likely that decoding this access unit would also generate output.
	// Since that would result in loss of the pending output we return now.
	if (CurrentOutput.IsValid())
	{
		return IElectraDecoder::EDecoderError::NoBuffer;
	}

	// If a new decoder is needed, destroy the current one.
	if (bNewDecoderRequired)
	{
		InternalDecoderDestroy();
	}

	// Create decoder if necessary.
	if (!Decoder.IsValid() && !InternalDecoderCreate(InInputAccessUnit, InAdditionalOptions))
	{
		return IElectraDecoder::EDecoderError::Error;
	}

	// Decode the data if given.
	if (InInputAccessUnit.Data && InInputAccessUnit.DataSize)
	{
		if ((InInputAccessUnit.Flags & EElectraDecoderFlags::IsSyncSample) != EElectraDecoderFlags::None)
		{
			if (!GetVideoInfoFromOptions(InInputAccessUnit, InAdditionalOptions))
			{
				PostError(0, TEXT("Failed to parse video decoder configuration"), ERRCODE_INTERNAL_FAILED_TO_DECODE_INPUT);
				return IElectraDecoder::EDecoderError::Error;
			}
		}

		CMBlockBufferRef AUDataBlock = nullptr;
		SIZE_T AUDataSize = (SIZE_T ) InInputAccessUnit.DataSize;
		OSStatus Result = CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, AUDataSize, nullptr, nullptr, 0, AUDataSize, kCMBlockBufferAssureMemoryNowFlag, &AUDataBlock);
		if (Result != kCMBlockBufferNoErr)
		{
			PostError(Result, TEXT("Failed to create decoder input memory block"), ERRCODE_INTERNAL_FAILED_TO_DECODE_INPUT);
			return IElectraDecoder::EDecoderError::Error;
		}
		Result = CMBlockBufferReplaceDataBytes(InInputAccessUnit.Data, AUDataBlock, 0, InInputAccessUnit.DataSize);
		if (Result != kCMBlockBufferNoErr)
		{
			CFRelease(AUDataBlock);
			PostError(Result, TEXT("Failed to setup decoder input memory block"), ERRCODE_INTERNAL_FAILED_TO_DECODE_INPUT);
			return IElectraDecoder::EDecoderError::Error;
		}

		// Set up the timing info with DTS, PTS and duration.
		CMSampleTimingInfo TimingInfo;
		const int64_t HNS_PER_S = 10000000;
		TimingInfo.decodeTimeStamp = CMTimeMake(InInputAccessUnit.DTS.GetTicks(), HNS_PER_S);
		TimingInfo.presentationTimeStamp = CMTimeMake(InInputAccessUnit.PTS.GetTicks(), HNS_PER_S);
		TimingInfo.duration = CMTimeMake(InInputAccessUnit.Duration.GetTicks(), HNS_PER_S);

		CMSampleBufferRef SampleBufferRef = nullptr;
		Result = CMSampleBufferCreate(kCFAllocatorDefault, AUDataBlock, true, nullptr, nullptr, Decoder->FormatDescription, 1, 1, &TimingInfo, 0, nullptr, &SampleBufferRef);
		// The buffer is now held by the sample, so we release our ref count.
		CFRelease(AUDataBlock);
		if (Result)	// see CMSampleBuffer for kCMSampleBufferError_AllocationFailed and such.
		{
			PostError(Result, TEXT("Failed to create video sample buffer"), ERRCODE_INTERNAL_FAILED_TO_DECODE_INPUT);
			return IElectraDecoder::EDecoderError::Error;
		}

		// Add to the list of inputs passed to the decoder.
		TSharedPtr<FDecoderInput, ESPMode::ThreadSafe> In(new FDecoderInput);
		In->AdditionalOptions = InAdditionalOptions;
		In->AccessUnit = InInputAccessUnit;
		In->bDropOutput = (InInputAccessUnit.Flags & EElectraDecoderFlags::DoNotOutput) == EElectraDecoderFlags::DoNotOutput;
		In->VideoInfo = CurrentVideoInfo;
		// Zero the input pointer and size in the copy. That data is not owned by us and it's best not to have any
		// values here that would lead us to think that we do.
		In->AccessUnit.Data = nullptr;
		In->AccessUnit.DataSize = 0;
		InDecoderInputLock.Lock();
		InDecoderInput.Emplace(In);
		InDecoderInput.Sort([](const TSharedPtr<FDecoderInput, ESPMode::ThreadSafe>& e1, const TSharedPtr<FDecoderInput, ESPMode::ThreadSafe>& e2)
		{
			return e1->AccessUnit.PTS < e2->AccessUnit.PTS;
		});
		InDecoderInputLock.Unlock();

		// Decode
		VTDecodeFrameFlags DecodeFlags = kVTDecodeFrame_EnableAsynchronousDecompression | kVTDecodeFrame_EnableTemporalProcessing;
		if ((InInputAccessUnit.Flags & (EElectraDecoderFlags::DoNotOutput | EElectraDecoderFlags::IsReplaySample | EElectraDecoderFlags::IsLastReplaySample)) != EElectraDecoderFlags::None)
		{
			DecodeFlags |= kVTDecodeFrame_DoNotOutputFrame;
		}
		VTDecodeInfoFlags  InfoFlags = 0;
		Result = VTDecompressionSessionDecodeFrame(Decoder->DecompressionSession, SampleBufferRef, DecodeFlags, In.Get(), &InfoFlags);
		CFRelease(SampleBufferRef);
		if (Result)
		{
			InDecoderInputLock.Lock();
			InDecoderInput.Remove(In);
			InDecoderInputLock.Unlock();
			// Did we lose the session?
			if (Result == kVTInvalidSessionErr)
			{
				InternalFlushAllInputAndOutput();
				bNewDecoderRequired = true;
				return IElectraDecoder::EDecoderError::LostDecoder;
			}

			PostError(Result, TEXT("Failed to decode video sample buffer"), ERRCODE_INTERNAL_FAILED_TO_DECODE_INPUT);
			return IElectraDecoder::EDecoderError::Error;
		}
	}
	return IElectraDecoder::EDecoderError::None;
}

IElectraDecoder::EDecoderError FElectraVideoDecoderCommon_Apple::SendEndOfData()
{
	// If already in error do nothing!
	if (LastError.IsSet())
	{
		return IElectraDecoder::EDecoderError::Error;
	}

	// Already draining?
	if (DecodeState == EDecodeState::Draining)
	{
		return IElectraDecoder::EDecoderError::EndOfData;
	}

	// If there is a decoder send an end-of-stream and drain message.
	if (Decoder.IsValid())
	{
		DecodeState = EDecodeState::Draining;
		// Note: This call will block until all frames have been processed!
		Decoder->Drain();
	}
	return IElectraDecoder::EDecoderError::None;
}

IElectraDecoder::EDecoderError FElectraVideoDecoderCommon_Apple::Flush()
{
	// If already in error do nothing!
	if (LastError.IsSet())
	{
		return IElectraDecoder::EDecoderError::Error;
	}
	InternalDecoderDestroy();
	InternalFlushAllInputAndOutput();
	CurrentVideoInfo =  {};
	DecodeState = EDecodeState::Decoding;
	return IElectraDecoder::EDecoderError::None;
}

IElectraDecoder::EOutputStatus FElectraVideoDecoderCommon_Apple::HaveOutput()
{
	// If already in error do nothing!
	if (LastError.IsSet())
	{
		return IElectraDecoder::EOutputStatus::Error;
	}

	if (CurrentOutput.IsValid())
	{
		return IElectraDecoder::EOutputStatus::Available;
	}

	if (bNewDecoderRequired || !Decoder.IsValid())
	{
		return IElectraDecoder::EOutputStatus::NeedInput;
	}

	// See if there is new output.
	if (CheckForAvailableOutput())
	{
		EConvertResult CnvRes = ConvertDecoderOutput();
		if (CnvRes == EConvertResult::Success)
		{
			return IElectraDecoder::EOutputStatus::Available;
		}
		else if (CnvRes == EConvertResult::GotEOS)
		{
			// Clear out the internal state for neatness.
			DecodeState = EDecodeState::Decoding;
			InternalFlushAllInputAndOutput();
			// For now we always create a new decoder. This could maybe be skipped
			// if the next access unit is compatible with the current configuration, but we're not sure
			// if discontinuities may be an issue so we don't risk this.
			bNewDecoderRequired = true;
			return IElectraDecoder::EOutputStatus::EndOfData;
		}
		else
		{
			return IElectraDecoder::EOutputStatus::Error;
		}
	}

	// With no output available, if we sent an EOS then we don't need new input.
	return DecodeState == EDecodeState::Draining ? IElectraDecoder::EOutputStatus::TryAgainLater : IElectraDecoder::EOutputStatus::NeedInput;
}

TSharedPtr<IElectraDecoderOutput, ESPMode::ThreadSafe> FElectraVideoDecoderCommon_Apple::GetOutput()
{
	TSharedPtr<IElectraDecoderOutput, ESPMode::ThreadSafe> Out = CurrentOutput;
	CurrentOutput.Reset();
	return Out;
}

void FElectraVideoDecoderCommon_Apple::Suspend()
{
}

void FElectraVideoDecoderCommon_Apple::Resume()
{
}

bool FElectraVideoDecoderCommon_Apple::PostError(int32_t ApiReturnValue, FString Message, int32 Code)
{
	LastError.Code = Code;
	LastError.SdkCode = ApiReturnValue;
	LastError.Message = MoveTemp(Message);
	return false;
}

bool FElectraVideoDecoderCommon_Apple::InternalDecoderCreate(const FInputAccessUnit& InInputAccessUnit, const TMap<FString, FVariant>& InAdditionalOptions)
{
	CMFormatDescriptionRef NewFormatDescr = nullptr;
	if (!CreateFormatDescriptionFromOptions(NewFormatDescr, &InInputAccessUnit, InAdditionalOptions))
	{
		return PostError(0, TEXT("Have no CSD to create decoder with"), ERRCODE_INTERNAL_COULD_NOT_CREATE_DECODER);
	}

	Decoder = MakeShared<FDecoderHandle, ESPMode::ThreadSafe>();;
	Decoder->FormatDescription = NewFormatDescr;

	VTDecompressionOutputCallbackRecord CallbackRecord;
	CallbackRecord.decompressionOutputCallback = _DecodeCallback;
	CallbackRecord.decompressionOutputRefCon   = this;

	// Output image format configuration
	CFMutableDictionaryRef OutputImageFormat = CFDictionaryCreateMutable(nullptr, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

	// Allow for an array of output formats, so the decoder can deliver SDR and HDR content in suitable buffers
	constexpr int NumPixelFormats = 4;
	int PixelFormatTypes[NumPixelFormats] = {
		kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
		kCVPixelFormatType_420YpCbCr8BiPlanarFullRange,
		kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange,
		kCVPixelFormatType_420YpCbCr10BiPlanarFullRange
	};
	CFNumberRef PixelFormats[NumPixelFormats] = {
		CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &PixelFormatTypes[0]),
		CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &PixelFormatTypes[1]),
		CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &PixelFormatTypes[2]),
		CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &PixelFormatTypes[3])
	};
	CFArrayRef PixelFormatArray = CFArrayCreate(kCFAllocatorDefault, (const void**)PixelFormats, NumPixelFormats, &kCFTypeArrayCallBacks);

	CFDictionarySetValue(OutputImageFormat, kCVPixelBufferPixelFormatTypeKey, PixelFormatArray);

	// Choice of: kCVPixelBufferOpenGLCompatibilityKey (all)  kCVPixelBufferOpenGLESCompatibilityKey (iOS only)   kCVPixelBufferMetalCompatibilityKey (all)
	CFDictionarySetValue(OutputImageFormat, kCVPixelBufferMetalCompatibilityKey, kCFBooleanTrue);
#if UE_PLATFORM_IOS_ONLY || PLATFORM_TVOS
	CFDictionarySetValue(OutputImageFormat, kCVPixelBufferOpenGLESCompatibilityKey, kCFBooleanFalse);
#endif

	CFRelease(PixelFormatArray);
	for (int Idx = 0; Idx < NumPixelFormats; ++Idx)
	{
		CFRelease(PixelFormats[Idx]);
	}

	// Session configuration
	CFMutableDictionaryRef SessionConfiguration = CFDictionaryCreateMutable(nullptr, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	// Ask for hardware decoding
	//	CFDictionarySetValue(SessionConfiguration, kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder, kCFBooleanTrue);

	OSStatus Result = VTDecompressionSessionCreate(kCFAllocatorDefault, Decoder->FormatDescription, SessionConfiguration, OutputImageFormat, &CallbackRecord, &Decoder->DecompressionSession);
	CFRelease(SessionConfiguration);
	CFRelease(OutputImageFormat);
	if (Result != 0)
	{
		PostError(Result, TEXT("VTDecompressionSessionCreate() failed to create video decoder"), ERRCODE_INTERNAL_COULD_NOT_CREATE_DECODER);
		return false;
	}

	InternalFlushAllInputAndOutput();
	CurrentVideoInfo =  {};
	bNewDecoderRequired = false;
	return true;
}

void FElectraVideoDecoderCommon_Apple::InternalDecoderDestroy()
{
	if (Decoder.IsValid())
	{
		Decoder->Close();
		Decoder.Reset();
	}
	CurrentVideoInfo =  {};
	InternalFlushAllInputAndOutput();
}

bool FElectraVideoDecoderCommon_Apple::CheckForAvailableOutput()
{
	// No decoder?
	if (!Decoder.IsValid())
	{
		return false;
	}

	FScopeLock lock(&ReadyImageMutex);
	bool bHaveEnough = ReadyImages.Num() >= NumReorderFrames || DecodeState == EDecodeState::Draining;
	return bHaveEnough;
}

FElectraVideoDecoderCommon_Apple::EConvertResult FElectraVideoDecoderCommon_Apple::ConvertDecoderOutput()
{
	FScopeLock lock(&ReadyImageMutex);
	if (!ReadyImages.Num())
	{
		return DecodeState == EDecodeState::Draining ? EConvertResult::GotEOS : EConvertResult::Success;
	}
	FDecodedImage NextImage(ReadyImages[0]);
	ReadyImages.RemoveAt(0);
	lock.Unlock();

	TSharedPtr<FDecoderInput, ESPMode::ThreadSafe> In = NextImage.SourceInfo;

	TSharedPtr<FElectraVideoDecoderOutputCommon_Apple, ESPMode::ThreadSafe> NewOutput = MakeShared<FElectraVideoDecoderOutputCommon_Apple>();
	NewOutput->PTS = In->AccessUnit.PTS;
	NewOutput->UserValue = In->AccessUnit.UserValue;

	NewOutput->Width = In->VideoInfo.Width;
	NewOutput->Height = In->VideoInfo.Height;
	NewOutput->Pitch = NewOutput->Width;

	NewOutput->ImageBuffer = NextImage.ReleaseImageBufferRef();
	int pixelFormat = CVPixelBufferGetPixelFormatType(NewOutput->ImageBuffer);

	switch(pixelFormat)
	{
		case kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange:
		case kCVPixelFormatType_420YpCbCr8BiPlanarFullRange:
		{
			NewOutput->PixelFormat = EPixelFormat::PF_NV12;
			NewOutput->PixelEncoding = EElectraTextureSamplePixelEncoding::Native;
			break;
		}
		case kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange:
		case kCVPixelFormatType_420YpCbCr10BiPlanarFullRange:
		{
			NewOutput->PixelFormat = EPixelFormat::PF_P010;
			NewOutput->PixelEncoding = EElectraTextureSamplePixelEncoding::Native;
			break;
		}
		default:
		{
			check(!"Unexpected output format!");
			NewOutput->PixelFormat = EPixelFormat::PF_Unknown;
			NewOutput->PixelEncoding = EElectraTextureSamplePixelEncoding::Native;
		}
	}

	NewOutput->NumBits = ElectraVideoDecoderFormatTypesApple::GetNumComponentBitsForPixelFormat(pixelFormat);
	if (NewOutput->NumBits < 0)
	{
		PostError(0, TEXT("Unrecognized CVPixelBuffer format (number of bits)"), ERRCODE_INTERNAL_FAILED_TO_CONVERT_OUTPUT_SAMPLE);
		return EConvertResult::Failure;
	}

	NewOutput->Crop.Top = NewOutput->Crop.Left = 0;
	NewOutput->Crop.Right = In->VideoInfo.CropRight;
	NewOutput->Crop.Bottom = In->VideoInfo.CropBottom;
	NewOutput->AspectW = In->VideoInfo.AspectW;
	NewOutput->AspectH = In->VideoInfo.AspectH;
	if (NewOutput->AspectW == 0 || NewOutput->AspectH == 0)
	{
		NewOutput->AspectW = 1;
		NewOutput->AspectH = 1;
	}
	NewOutput->FrameRateN = In->VideoInfo.FrameRateN;
	NewOutput->FrameRateD = In->VideoInfo.FrameRateD;
	NewOutput->Codec4CC = InitialCodecFormat.FourCC;

	NewOutput->ExtraValues.Emplace(TEXT("platform"), FVariant(TEXT("apple")));
	if (ActiveCodec == ECodec::AVC)
	{
		NewOutput->ExtraValues.Emplace(TEXT("codec"), FVariant(TEXT("avc")));
	}
	else if (ActiveCodec == ECodec::HEVC)
	{
		NewOutput->ExtraValues.Emplace(TEXT("codec"), FVariant(TEXT("hevc")));
	}
	else if (ActiveCodec == ECodec::VP9)
	{
		NewOutput->ExtraValues.Emplace(TEXT("codec"), FVariant(TEXT("vp9")));
	}
	else if (ActiveCodec == ECodec::AV1)
	{
		NewOutput->ExtraValues.Emplace(TEXT("codec"), FVariant(TEXT("av1")));
	}
	else
	{
		NewOutput->ExtraValues.Emplace(TEXT("codec"), FVariant(TEXT("undefined")));
	}

	CurrentOutput = MoveTemp(NewOutput);

	return EConvertResult::Success;
}


//-----------------------------------------------------------------------------
/**
 * Callback from the video decoder when a new decoded image is ready.
 *
 * @param pSrcRef
 * @param Result
 * @param infoFlags
 * @param imageBuffer
 * @param presentationTimeStamp
 * @param presentationDuration
 */
void FElectraVideoDecoderCommon_Apple::DecodeCallback(void* pSrcRef, OSStatus Result, VTDecodeInfoFlags infoFlags, CVImageBufferRef imageBuffer, CMTime presentationTimeStamp, CMTime presentationDuration)
{
	// Remove the source info even if there ultimately was a decode error or if the frame was dropped.
	TSharedPtr<FDecoderInput, ESPMode::ThreadSafe> MatchingInput;
	InDecoderInputLock.Lock();
	int32 NumCurrentDecodeInputs = InDecoderInput.Num();
	for(int32 i=0; i<NumCurrentDecodeInputs; ++i)
	{
		if (InDecoderInput[i].Get() == pSrcRef)
		{
			MatchingInput = InDecoderInput[i];
			InDecoderInput.RemoveSingle(MatchingInput);
			break;
		}
	}
	InDecoderInputLock.Unlock();

	if (!MatchingInput.IsValid())
	{
		PostError(0, TEXT("There is no pending decoder input for the decoded output!"), ERRCODE_INTERNAL_FAILED_TO_CONVERT_OUTPUT_SAMPLE);
		return;
	}

	if (Result == 0)
	{
		if (imageBuffer != nullptr && (infoFlags & kVTDecodeInfo_FrameDropped) == 0 && !MatchingInput->bDropOutput)
		{
			FDecodedImage NextImage;
			NextImage.SourceInfo = MatchingInput;
			NextImage.SetImageBufferRef(imageBuffer);
			// Recall decoded frame for later processing. All output processing happens on the decoder thread.
 			ReadyImageMutex.Lock();
			ReadyImages.Add(NextImage);
			ReadyImages.Sort();
			ReadyImageMutex.Unlock();
		}
	}
	else if (Result == kVTVideoDecoderReferenceMissingErr)
	{
		// Ignore this.
	}
	else
	{
		FString Msg = FString::Printf(TEXT("Failed to decode video: DecodeCallback() returned Result 0x%x; flags 0x%x"), Result, infoFlags);
		PostError(Result, Msg, ERRCODE_INTERNAL_FAILED_TO_CONVERT_OUTPUT_SAMPLE);
	}
}

#endif
