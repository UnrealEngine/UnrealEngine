// Copyright Epic Games, Inc. All Rights Reserved.

#include "MP4Helpers.h"
#include "MP4Utilities.h"
#include "Utilities/URLParser.h"
#include "Utilities/BCP47-Helpers.h"
#include "Features/IModularFeatures.h"
#include "IElectraCodecFactoryModule.h"
#include "IElectraCodecFactory.h"
#include "IElectraCodecFormatUtils.h"
#include "IElectraDecoderFeaturesAndOptions.h"
#include "ElectraDecodersUtils.h"

namespace Electra
{

FMP4DataLoader::~FMP4DataLoader()
{
	Close();
}

void FMP4DataLoader::Open(const FString& InURL, const FHttpParams& InHttpParams)
{
	URL = InURL;
	// Check if this is a local file.
	if (URL.StartsWith(TEXT("file://")))
	{
		FString Filename;
		FURL_RFC3986::UrlDecode(Filename, InURL);
		Filename.RightChopInline(7);
		ConnectionInfo.bIsConnected = true;
		ConnectionInfo.bHaveResponseHeaders = true;
		ConnectionInfo.ContentType = TEXT("application/octet-stream");
		ConnectionInfo.EffectiveURL = InURL;
		ConnectionInfo.HTTPVersionReceived = 11;
		ConnectionInfo.bIsChunked = false;

		Archive = IFileManager::Get().CreateFileReader(*Filename, 0);
		if (Archive)
		{
			FileSize = Archive->TotalSize();
			ConnectionInfo.ContentLength = FileSize;
			ConnectionInfo.StatusInfo.HTTPStatus = 200;
			ConnectionInfo.ContentLengthHeader = FString::Printf(TEXT("Content-Length: %lld"), (long long int)FileSize);
		}
		else
		{
			bHasErrored = true;
			LastError = FString::Printf(TEXT("Failed to open file \"%s\""), *URL);
			ConnectionInfo.StatusInfo.HTTPStatus = 404;	// File not found
			ConnectionInfo.StatusInfo.ErrorDetail.SetMessage(FString::Printf(TEXT("HTTP returned status 404")));
			ConnectionInfo.StatusInfo.ErrorCode = HTTP::EStatusErrorCode::ERRCODE_HTTP_RETURNED_ERROR;
		}
	}
	else
	{
		HttpParams = InHttpParams;
		ProgressListener = MakeShared<IElectraHttpManager::FProgressListener, ESPMode::ThreadSafe>();
		ProgressListener->CompletionDelegate = IElectraHttpManager::FProgressListener::FCompletionDelegate::CreateThreadSafeSP(AsShared(), &FMP4DataLoader::HTTPCompletionHandle);
	}
}

void FMP4DataLoader::Close()
{
	if (Archive)
	{
		Archive->Close();
		delete Archive;
		Archive = nullptr;
	}
	HttpParams.HTTPManager.Reset();
	HttpParams.HTTPResponseCache.Reset();
	ProgressListener.Reset();
}

void FMP4DataLoader::HTTPCompletionHandle(const IElectraHttpManager::FRequest* InRequest)
{
	bool bFailed = InRequest->ConnectionInfo.StatusInfo.ErrorDetail.IsError();
	ConnectionInfo = InRequest->ConnectionInfo;
	if (!bFailed)
	{
		// Set the size of the resource if we don't have it yet.
		if (FileSize < 0)
		{
			ElectraHTTPStream::FHttpRange crh;
			if (crh.ParseFromContentRangeResponse(InRequest->ConnectionInfo.ContentRangeHeader))
			{
				FileSize = crh.GetDocumentSize();
			}
		}
		if (ConnectionInfo.EffectiveURL.Len())
		{
			URL = ConnectionInfo.EffectiveURL;
		}
	}
	bHasErrored = bFailed;
	ReadCompleted.Signal();
}


int64 FMP4DataLoader::ReadData(void* InOutBuffer, int64 InNumBytes, int64 InFromOffset, FCancellationCheckDelegate InCheckCancellationDelegate)
{
	if (bHasErrored)
	{
		return EResult::ReadError;
	}
	if (InNumBytes <= 0)
	{
		return 0;
	}
	if (Archive)
	{
		if (CurrentOffset != InFromOffset)
		{
			CurrentOffset = InFromOffset >= 0 ? InFromOffset <= FileSize ? InFromOffset : FileSize : 0;
			Archive->Seek(CurrentOffset);
		}
		if (InNumBytes + CurrentOffset > FileSize)
		{
			InNumBytes = FileSize - CurrentOffset;
		}
		if (InOutBuffer)
		{
			Archive->Serialize(InOutBuffer, InNumBytes);
		}
		else
		{
			Archive->Seek(CurrentOffset + InNumBytes);
		}
		CurrentOffset += InNumBytes;
		return InNumBytes;
	}
	else
	{
		// Skip data?
		if (!InOutBuffer)
		{
			CurrentOffset = InFromOffset + InNumBytes;
			return InNumBytes;
		}

		ProgressListener->ProgressDelegate = IElectraHttpManager::FProgressListener::FProgressDelegate::CreateLambda([&](const IElectraHttpManager::FRequest* InRequest)->int32
		{
			bWasAborted = InCheckCancellationDelegate.Execute();
			return bWasAborted ? 1 : 0;
		});


		constexpr int32 kSmallReadChunkSize = 4096;
		// Loop the read attempt in case the first request fails with a "416 - Range Not Satisfiable"
		bool bForceFirstReadAsSmall = false;
		while(1)
		{
			TSharedPtr<FWaitableBuffer, ESPMode::ThreadSafe> TargetBuffer = MakeShared<FWaitableBuffer, ESPMode::ThreadSafe>();
			bool bIsSmallRead = !bForceFirstReadAsSmall && InNumBytes < kSmallReadChunkSize;
			bool bReadViaTempBuffer = false;
			int64 NumBytesToRead = InNumBytes;
			if (bIsSmallRead)
			{
				// Did we read past what we have to read now from an earlier read?
				if (InFromOffset + InNumBytes <= CurrentEndOffsetIncluding)
				{
					TargetBuffer->SetExternalBuffer(static_cast<uint8*>(InOutBuffer), NumBytesToRead);
				}
				else
				{
					NumBytesToRead = kSmallReadChunkSize;
					TargetBuffer->Reserve(NumBytesToRead);
					bReadViaTempBuffer = true;
				}
			}
			else
			{
				TargetBuffer->SetExternalBuffer(static_cast<uint8*>(InOutBuffer), NumBytesToRead);
			}

			TSharedPtr<IElectraHttpManager::FRequest, ESPMode::ThreadSafe> Request = MakeShared<IElectraHttpManager::FRequest, ESPMode::ThreadSafe>();
			Request->Parameters.URL = URL;
			Request->Parameters.Range.SetStart(InFromOffset);
			int64 LastByte = InFromOffset + NumBytesToRead - 1;
			if (FileSize >= 0 && LastByte > FileSize-1)
			{
				LastByte = FileSize - 1;
			}
			CurrentEndOffsetIncluding = LastByte > CurrentEndOffsetIncluding ? LastByte : CurrentEndOffsetIncluding;
			Request->Parameters.Range.SetEndIncluding(LastByte);
			Request->Parameters.ConnectTimeout = FTimeValue().SetFromMilliseconds(HttpParams.ConnectTimeoutMillis);
			Request->Parameters.NoDataTimeout = FTimeValue().SetFromMilliseconds(HttpParams.NoDataTimeoutMillis);
			Request->Parameters.AcceptEncoding.Set(TEXT("identity"));
			Request->Parameters.RequestHeaders = HttpParams.RequestHeaders;
			Request->ProgressListener = ProgressListener;
			Request->ResponseCache = HttpParams.HTTPResponseCache;
			Request->ReceiveBuffer = TargetBuffer;

			HttpParams.HTTPManager->AddRequest(Request, false);
			ReadCompleted.WaitAndReset();
			HttpParams.HTTPManager->RemoveRequest(Request, false);
			LastError = Request->ConnectionInfo.StatusInfo.ErrorDetail.GetMessage();
			Request.Reset();

			// Check if this is the first attempt for which we may have requested additional data to be read
			// and the server returned an error because of that.
			if (bIsFirstRead && bHasErrored && ConnectionInfo.StatusInfo.HTTPStatus == 416)
			{
				bIsFirstRead = false;
				bForceFirstReadAsSmall = true;
				CurrentEndOffsetIncluding = -1;
				bHasErrored = false;
				ConnectionInfo = HTTP::FConnectionInfo();
				continue;
			}

			if (bHasErrored)
			{
				return EResult::ReadError;
			}
			else if (bWasAborted)
			{
				return EResult::Canceled;
			}

			if (TargetBuffer->Num() < InNumBytes)
			{
				LastError = FString::Printf(TEXT("Got only %d bytes instead of %lld"), TargetBuffer->Num(), (long long int)InNumBytes);
				return EResult::ReadError;
			}
			if (bReadViaTempBuffer)
			{
				FMemory::Memcpy(InOutBuffer, TargetBuffer->GetLinearReadData(), InNumBytes);
			}
			break;
		}
		CurrentOffset = InFromOffset + InNumBytes;
		return InNumBytes;
	}
}

bool FMP4DataLoader::HasReachedEOF()
{
	bool bEOS = FileSize >= 0 && CurrentOffset >= FileSize;
	return bEOS;
}




bool GetTrackFormatInfo(FString& OutMessage, FCodecTypeFormat& OutCodecInfo, FDRMTypeFormat& OutDRMInfo, FDecoderInformation& OutDecoderInfo, const TSharedPtr<MP4Boxes::FMP4BoxTRAK, ESPMode::ThreadSafe>& InTrack, uint32 InTrackID, bool bInCheckIfDecodable)
{
	IElectraCodecFormatUtilsModularFeature* CodecFormatUtils = nullptr;
	{
		IModularFeatures::FScopedLockModularFeatureList ScopedLockModularFeatureList;
		TArray<IElectraCodecFormatUtilsModularFeature*> FormatUtils = IModularFeatures::Get().GetModularFeatureImplementations<IElectraCodecFormatUtilsModularFeature>(IElectraCodecFormatUtilsModularFeature::GetModularFeatureName());
		CodecFormatUtils = !FormatUtils.IsEmpty() ? FormatUtils[0] : nullptr;
	}

	if (!CodecFormatUtils)
	{
		OutMessage = TEXT("No registered IElectraCodecFormatUtilsModularFeature found. Unable to determine codecs, ignoring track.");
		return false;
	}

	IElectraCodecFactoryModule* CodecFactoryModule = nullptr;
	if (bInCheckIfDecodable)
	{
		CodecFactoryModule = static_cast<IElectraCodecFactoryModule*>(FModuleManager::Get().GetModule(TEXT("ElectraCodecFactory")));
		if (!CodecFactoryModule)
		{
			OutMessage = FString::Printf(TEXT("Electra decoder factory not found. Unable to use any track."));
			return false;
		}
	}
	auto CheckIfDecodable = [&]() -> void
	{
		// Shall we determine if there is a decoder able to decode this track?
		if (CodecFactoryModule)
		{
			TMap<FString, FVariant> FormatInfo;
			auto Factory = CodecFactoryModule->GetBestDecoderFactoryForFormat(FormatInfo, OutCodecInfo, TMap<FString, FVariant>());
			if (Factory.IsValid())
			{
				OutDecoderInfo.bIsDecodable = true;
				// Is there missing information the decoder factory could provide?
				TMap<FString, FVariant> ConfigOptions;
				Factory->GetConfigurationOptions(ConfigOptions);
				if (OutCodecInfo.KeyframeMode == FCodecTypeFormat::EKeyframeMode::Unknown && ConfigOptions.Find(IElectraDecoderFormatInfo::IsEveryFrameKeyframe))
				{
					OutCodecInfo.KeyframeMode = !!ElectraDecodersUtil::GetVariantValueSafeI64(FormatInfo, IElectraDecoderFormatInfo::IsEveryFrameKeyframe, 0)
												? FCodecTypeFormat::EKeyframeMode::OnlyKeyframes : FCodecTypeFormat::EKeyframeMode::DeltaFrames;
				}
				if (OutCodecInfo.HumanReadableFormatInfo.IsEmpty() && ConfigOptions.Find(IElectraDecoderFormatInfo::HumanReadableFormatName))
				{
					OutCodecInfo.HumanReadableFormatInfo = ElectraDecodersUtil::GetVariantValueFString(FormatInfo, IElectraDecoderFormatInfo::HumanReadableFormatName);
				}
				OutDecoderInfo.ProviderInfo.Name = Factory->GetProviderInformation().GetName();
				OutDecoderInfo.ProviderInfo.Version = Factory->GetProviderInformation().GetVersion();
				OutDecoderInfo.ProviderInfo.Implementation = Factory->GetProviderInformation().GetImplementation();
				OutDecoderInfo.ProviderInfo.Vendor = Factory->GetProviderInformation().GetVendor();
			}
			else
			{
				OutDecoderInfo.bIsDecodable = false;
			}
		}
	};

	// There needs to be an `stsd` box in this track. We do not try the expected path of `trak`->`mdia`->`minf`->`stbl`->`stsd` as
	// this is not that much faster and if the file is somewhat ill-formed we may not find it if it's grouped under elsewhere.
	auto Stsd = InTrack->FindBoxRecursive<MP4Boxes::FMP4BoxSTSD>(MP4Utilities::MakeBoxAtom('s','t','s','d'), 6);
	if (!Stsd)
	{
		// If not found we just ignore the track. That's a warning but not an error.
		OutMessage = FString::Printf(TEXT("No `stsd` box found, ignoring track #%u."), InTrackID);
		return false;
	}

	// Get language code
	auto Mdhd = InTrack->FindBoxRecursive<MP4Boxes::FMP4BoxMDHD>(MP4Utilities::MakeBoxAtom('m','d','h','d'), 2);
	if (Mdhd)
	{
		Electra::BCP47::ParseRFC5646Tag(OutCodecInfo.LanguageTag, Mdhd->GetLanguageCode639_2T());
	}
	auto Elng = InTrack->FindBoxRecursive<MP4Boxes::FMP4BoxELNG>(MP4Utilities::MakeBoxAtom('e','l','n','g'), 6);
	if (Elng)
	{
		Electra::BCP47::ParseRFC5646Tag(OutCodecInfo.LanguageTag, Elng->GetLanguageTag());
	}

	auto AddChildren = [&OutCodecInfo](const TSharedPtr<MP4Boxes::FMP4BoxBase, ESPMode::ThreadSafe>& InSample) -> void
	{
		for(auto& Ch : InSample->GetChildren())
		{
			OutCodecInfo.ExtraBoxes.Emplace(Ch->GetType(), Ch->GetBoxData());
		}
	};

	auto SetupEncryption = [&](uint32& InOutSampleType, const TSharedPtr<MP4Boxes::FMP4BoxBase, ESPMode::ThreadSafe>& InSample) -> bool
	{
		// Locate the encryption related boxes
		auto Frma = InSample->FindBoxRecursive<MP4Boxes::FMP4BoxFRMA>(MP4Utilities::MakeBoxAtom('f','r','m','a'), 2);
		if (!Frma)
		{
			OutMessage = FString::Printf(TEXT("Encrypted track #%u is missing mandatory `frma` box, ignoring this track."), InTrackID);
			return false;
		}
		InOutSampleType = Frma->GetOriginalFormat();

		OutDRMInfo.EncryptionInfo.Emplace<FDRMTypeFormat::FISOEncryptionInfo>();
		FDRMTypeFormat::FISOEncryptionInfo& iso = OutDRMInfo.EncryptionInfo.Get<FDRMTypeFormat::FISOEncryptionInfo>();
		// Optional `schm` box.
		if (auto Schm = InSample->FindBoxRecursive<MP4Boxes::FMP4BoxSCHM>(MP4Utilities::MakeBoxAtom('s','c','h','m'), 2))
		{
			iso.Scheme = Schm->GetSchemeType();
			iso.SchemeVersion = Schm->GetSchemeVersion();
		}
		// Optional `tenc` box.
		if (auto Tenc = InSample->FindBoxRecursive<MP4Boxes::FMP4BoxTENC>(MP4Utilities::MakeBoxAtom('t','e','n','c'), 3))
		{
			if (Tenc->HasDefaultCryptBlockValues())
			{
				FDRMTypeFormat::FISOEncryptionInfo::FBlockPattern ptn;
				ptn.CryptByteBlock = Tenc->GetDefaultCryptByteBlock();
				ptn.SkipByteBlock = Tenc->GetDefaultSkipByteBlock();
				iso.BlockPattern = MoveTemp(ptn);
			}
			iso.DefaultKID = Tenc->GetDefaultKID();
			iso.DefaultIV = Tenc->GetDefaultConstantIV();
			iso.DefaultIVSize = Tenc->GetDefaultPerSampleIVSize();
		}
		// Optional `pssh` boxes.
		if (auto Moov = InSample->FindParentBox<MP4Boxes::FMP4BoxMOOV>(MP4Utilities::MakeBoxAtom('m','o','o','v')))
		{
			TArray<TSharedPtr<MP4Boxes::FMP4BoxPSSH, ESPMode::ThreadSafe>> PsshBoxes;
			Moov->GetAllBoxInstances<MP4Boxes::FMP4BoxPSSH>(PsshBoxes, MP4Utilities::MakeBoxAtom('p','s','s','h'));
			for(auto &pssh : PsshBoxes)
			{
				FDRMTypeFormat::FISOEncryptionInfo::FCDMInfo& cdm = iso.CDMInfos.Emplace_GetRef();
				cdm.SystemID = pssh->GetSystemID();
				cdm.Data = pssh->GetData();
				for(auto &kid : pssh->GetKIDs())
				{
					cdm.KIDs.Emplace(kid);
				}
			}
		}
		return true;
	};

	// Get the sample type of this track. This call is necessary to trigger parsing of child nodes.
	MP4Boxes::FMP4BoxSampleEntry::ESampleType SampleType = Stsd->GetSampleType();
	// If already knows to not be supported, skip it.
	if (SampleType == MP4Boxes::FMP4BoxSampleEntry::ESampleType::Unsupported)
	{
		OutMessage = FString::Printf(TEXT("Unsupported sample type, ignoring track #%u."), InTrackID);
		return false;
	}
	// Several entries are permitted, but we need this to be unambiguous.
	if (Stsd->GetChildren().Num() > 1)
	{
		OutMessage = FString::Printf(TEXT("Multiple sample descriptions found in `stsd` box, ignoring track #%u."), InTrackID);
		return false;
	}
	else if (Stsd->GetChildren().Num() == 0)
	{
		OutMessage = FString::Printf(TEXT("No sample description found in `stsd` box, ignoring track #%u."), InTrackID);
		return false;
	}

	OutDecoderInfo.bIsDecodable = true;
	// Based on the sample type, get it and see if it is using codec we support.
	if (SampleType == MP4Boxes::FMP4BoxSampleEntry::ESampleType::Video)
	{
		TArray<TSharedPtr<MP4Boxes::FMP4BoxVisualSampleEntry, ESPMode::ThreadSafe>> Visuals;
		Stsd->GetSampleDescriptions(Visuals);
		if (Visuals.Num() != 1)
		{
			if (Visuals.IsEmpty())
			{
				OutMessage = FString::Printf(TEXT("No visual sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			else
			{
				OutMessage = FString::Printf(TEXT("More than one visual sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			return false;
		}

		uint32 VisualType = Visuals[0]->GetType();
		// Encrypted?
		if (VisualType == MP4Utilities::MakeBoxAtom('e','n','c','v'))
		{
			if (!SetupEncryption(VisualType, Visuals[0]))
			{
				return false;
			}
		}
		if (Visuals[0]->GetFrameCount() == 1)
		{
			OutCodecInfo.Type = Electra::FCodecTypeFormat::EType::Video;
			OutCodecInfo.FourCC = VisualType;
			OutCodecInfo.Properties.Emplace<Electra::FCodecTypeFormat::FVideo>();
			Electra::FCodecTypeFormat::FVideo& cvid = OutCodecInfo.Properties.Get<Electra::FCodecTypeFormat::FVideo>();
			cvid.Width = Visuals[0]->GetWidth();
			cvid.Height = Visuals[0]->GetHeight();
			auto Stts = InTrack->FindBoxRecursive<MP4Boxes::FMP4BoxSTTS>(MP4Utilities::MakeBoxAtom('s','t','t','s'), 5);
			if (Mdhd.IsValid() && Stts.IsValid() && Stts->GetEntries().Num())
			{
				cvid.FrameRate = FFrameRate(Mdhd->GetTimescale(), Stts->GetEntries()[0].sample_delta);
			}
			for(auto& Ch : Visuals[0]->GetChildren())
			{
				OutCodecInfo.ExtraBoxes.Emplace(Ch->GetType(), Ch->GetBoxData());
			}
			if (!CodecFormatUtils->PrepareCodecTypeFormat(OutCodecInfo, IElectraCodecFormatUtilsModularFeature::FCodecTypeFormatParams()))
			{
				OutMessage = FString::Printf(TEXT("Failed to prepare the codec format type, ignoring track #%u."), InTrackID);
				return false;
			}
			// Check if this video is decodable.
			CheckIfDecodable();
		}
		else
		{
			OutMessage = FString::Printf(TEXT("Track #%u has a frame count other than 1 in the VisualSampleEntry, ignoring this track."), InTrackID);
			return false;
		}
	}
	else if (SampleType == MP4Boxes::FMP4BoxSampleEntry::ESampleType::Audio)
	{
		TArray<TSharedPtr<MP4Boxes::FMP4BoxAudioSampleEntry, ESPMode::ThreadSafe>> Audios;
		Stsd->GetSampleDescriptions(Audios);
		if (Audios.Num() != 1)
		{
			if (Audios.IsEmpty())
			{
				OutMessage = FString::Printf(TEXT("No audio sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			else
			{
				OutMessage = FString::Printf(TEXT("More than one audio sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			return false;
		}

		uint32 AudioType = Audios[0]->GetType();
		// Encrypted?
		if (AudioType == MP4Utilities::MakeBoxAtom('e','n','c','a'))
		{
			if (!SetupEncryption(AudioType, Audios[0]))
			{
				return false;
			}
		}
		OutCodecInfo.Type = Electra::FCodecTypeFormat::EType::Audio;
		OutCodecInfo.FourCC = AudioType;
		OutCodecInfo.Properties.Emplace<Electra::FCodecTypeFormat::FAudio>();
		Electra::FCodecTypeFormat::FAudio& caud = OutCodecInfo.Properties.Get<Electra::FCodecTypeFormat::FAudio>();
		caud.NumChannels = Audios[0]->GetChannelCount();
		caud.SampleRate = Audios[0]->GetSampleRate();
		for(auto& Ch : Audios[0]->GetChildren())
		{
			OutCodecInfo.ExtraBoxes.Emplace(Ch->GetType(), Ch->GetBoxData());
		}
		if (!CodecFormatUtils->PrepareCodecTypeFormat(OutCodecInfo, IElectraCodecFormatUtilsModularFeature::FCodecTypeFormatParams()))
		{
			OutMessage = FString::Printf(TEXT("Failed to prepare the codec format type, ignoring track #%u."), InTrackID);
			return false;
		}
		// Check if this audio is decodable.
		CheckIfDecodable();
	}
	else if (SampleType == MP4Boxes::FMP4BoxSampleEntry::ESampleType::Subtitles || SampleType == MP4Boxes::FMP4BoxSampleEntry::ESampleType::TimedText)
	{
		TArray<TSharedPtr<MP4Boxes::FMP4BoxSampleEntry, ESPMode::ThreadSafe>> Subtitles;
		Stsd->GetSampleDescriptions(Subtitles);
		if (Subtitles.Num() != 1)
		{
			if (Subtitles.IsEmpty())
			{
				OutMessage = FString::Printf(TEXT("No subtitle sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			else
			{
				OutMessage = FString::Printf(TEXT("More than one subtitle sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			return false;
		}

		uint32 SubtitleType = Subtitles[0]->GetType();
		// Encrypted?
		if (SubtitleType == MP4Utilities::MakeBoxAtom('e','n','c','t') || SubtitleType == MP4Utilities::MakeBoxAtom('e','n','c','u'))
		{
			if (!SetupEncryption(SubtitleType, Subtitles[0]))
			{
				return false;
			}
		}
		OutCodecInfo.Type = Electra::FCodecTypeFormat::EType::Subtitle;
		OutCodecInfo.FourCC = SubtitleType;
		OutCodecInfo.Properties.Emplace<Electra::FCodecTypeFormat::FSubtitle>();
		//Electra::FCodecTypeFormat::FSubtitle& csub = OutCodecInfo.Properties.Get<Electra::FCodecTypeFormat::FSubtitle>();
		// Add the sample box itself as an extra box.
		OutCodecInfo.ExtraBoxes.Emplace(SubtitleType, Subtitles[0]->GetBoxData());
		for(auto& Ch : Subtitles[0]->GetChildren())
		{
			OutCodecInfo.ExtraBoxes.Emplace(Ch->GetType(), Ch->GetBoxData());
		}
		if (!CodecFormatUtils->PrepareCodecTypeFormat(OutCodecInfo, IElectraCodecFormatUtilsModularFeature::FCodecTypeFormatParams()))
		{
			OutMessage = FString::Printf( TEXT("Failed to prepare the codec format type, ignoring track #%u."), InTrackID);
			return false;
		}
	}
	else if (SampleType == MP4Boxes::FMP4BoxSampleEntry::ESampleType::QTFFTimecode)
	{
		TArray<TSharedPtr<MP4Boxes::FMP4BoxQTFFTimecodeSampleEntry, ESPMode::ThreadSafe>> Timecodes;
		Stsd->GetSampleDescriptions(Timecodes);
		if (Timecodes.Num() != 1)
		{
			if (Timecodes.IsEmpty())
			{
				OutMessage = FString::Printf(TEXT("No timecode sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			else
			{
				OutMessage = FString::Printf(TEXT("More than one timecode sample entry found in `stsd` box, ignoring track #%u."), InTrackID);
			}
			return false;
		}

		switch(Timecodes[0]->GetType())
		{
			case MP4Utilities::MakeBoxAtom('t','m','c','d'):
			{
				Electra::FCodecTypeFormat::FTMCDTimecode Timecode;

				Timecode.Flags = Timecodes[0]->GetFlags();
				Timecode.Timescale = Timecodes[0]->GetTimescale();
				Timecode.FrameDuration = Timecodes[0]->GetFrameDuration();
				Timecode.NumberOfFrames = Timecodes[0]->GetNumberOfFrames();
				OutCodecInfo.Properties.Emplace<Electra::FCodecTypeFormat::FTMCDTimecode>(MoveTemp(Timecode));
				OutCodecInfo.RFC6381 = MP4Utilities::GetPrintableBoxAtom(Timecodes[0]->GetType());
				OutCodecInfo.FourCC = Timecodes[0]->GetType();
				OutCodecInfo.DCR = Timecodes[0]->GetBoxData();
				OutCodecInfo.Type = Electra::FCodecTypeFormat::EType::Timecode;
				AddChildren(Timecodes[0]);
				break;
			}
		}
	}

	// If the track has not been identified as usable so far, remove it.
	if (OutCodecInfo.Type == Electra::FCodecTypeFormat::EType::Invalid)
	{
		TArray<TSharedPtr<MP4Boxes::FMP4BoxSampleEntry, ESPMode::ThreadSafe>> Entries;
		Stsd->GetSampleDescriptions(Entries);
		check(Entries.Num() == 1);
		OutMessage = FString::Printf(TEXT("Track of sample type \"%s\" is not supported, ignoring track #%u."), *MP4Utilities::GetPrintableBoxAtom(Entries[0]->GetType()), InTrackID);
		return false;
	}
	return true;
}


} // namespace Electra
