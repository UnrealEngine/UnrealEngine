// Copyright Epic Games, Inc. All Rights Reserved.

#include "Control/Messages/ControlResponse.h"
#include "Control/Messages/Constants.h"

#include "Control/Messages/ControlJsonUtilities.h"

FControlResponse::FControlResponse(FString InAddressPath)
    : AddressPath(MoveTemp(InAddressPath))
{
}

TProtocolResult<void> FControlResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
    if (InBody.IsValid() && !InBody->Values.IsEmpty())
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError("Response must NOT have a body");
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FControlResponse::GetAddressPath() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return AddressPath;
}

FKeepAliveResponse::FKeepAliveResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GKeepAlive)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FStartSessionResponse::FStartSessionResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GStartSession)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FStartSessionResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GSessionId, SessionId));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FStartSessionResponse::GetSessionId() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return SessionId;
}

FStopSessionResponse::FStopSessionResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GStopSession)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FGetServerInformationResponse::FGetServerInformationResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GGetServerInformation)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FGetServerInformationResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GId, Id));
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GName, Name));
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GModel, Model));
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GPlatformName, PlatformName));
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GPlatformVersion, PlatformVersion));
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GSoftwareName, SoftwareName));
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GSoftwareVersion, SoftwareVersion));
	CHECK_PARSE(FJsonUtility::ParseNumber(InBody, UE::CPS::Properties::GExportPort, ExportPort));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetId() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return Id;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetName() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return Name;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetModel() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return Model;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetPlatformName() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return PlatformName;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetPlatformVersion() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return PlatformVersion;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetSoftwareName() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return SoftwareName;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FGetServerInformationResponse::GetSoftwareVersion() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return SoftwareVersion;
}

uint16 FGetServerInformationResponse::GetExportPort() const
{
	return ExportPort;
}

FSubscribeResponse::FSubscribeResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GSubscribe)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FUnsubscribeResponse::FUnsubscribeResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GUnsubscribe)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FGetStateResponse::FGetStateResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GGetState)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FGetStateResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseBool(InBody, UE::CPS::Properties::GIsRecording, bIsRecording));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	
    // Optional
    const TSharedPtr<FJsonObject>* PlatformStatePtr;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    TProtocolResult<void> Result = FJsonUtility::ParseObject(InBody, UE::CPS::Properties::GPlatformState, PlatformStatePtr);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	if (Result.IsValid())
	{
		PlatformState = *PlatformStatePtr;
	}

    return ResultOk;
}

bool FGetStateResponse::IsRecording() const
{
    return bIsRecording;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const TSharedPtr<FJsonObject>& FGetStateResponse::GetPlatformState() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return PlatformState;
}

FStartRecordingTakeResponse::FStartRecordingTakeResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GStartRecordingTake)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FStopRecordingTakeResponse::FStopRecordingTakeResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GStopRecordingTake)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FAbortRecordingTakeResponse::FAbortRecordingTakeResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FControlResponse(UE::CPS::AddressPaths::GAbortRecordingTake)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FStopRecordingTakeResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GName, TakeName));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FStopRecordingTakeResponse::GetTakeName() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
	return TakeName;
}

FGetTakeListResponse::FGetTakeListResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GGetTakeList)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FGetTakeListResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
    const TArray<TSharedPtr<FJsonValue>>* NamesJson;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseArray(InBody, UE::CPS::Properties::GNames, NamesJson));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    for (const TSharedPtr<FJsonValue>& NameJson : *NamesJson)
    {
        Names.Add(NameJson->AsString());
    }

    return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const TArray<FString>& FGetTakeListResponse::GetNames() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return Names;
}

FGetTakeMetadataResponse::FGetTakeMetadataResponse()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlResponse(UE::CPS::AddressPaths::GGetTakeMetadata)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FGetTakeMetadataResponse::Parse(TSharedPtr<FJsonObject> InBody)
{
    const TArray<TSharedPtr<FJsonValue>>* TakesJson;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseArray(InBody, UE::CPS::Properties::GTakes, TakesJson));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    for (const TSharedPtr<FJsonValue>& TakeJson : *TakesJson)
    {
        const TSharedPtr<FJsonObject>& TakeJsonObject = TakeJson->AsObject();

        FTakeObject Take;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        CHECK_PARSE(CreateTakeObject(TakeJsonObject, Take));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
        Takes.Add(MoveTemp(Take));
    }

    return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const TArray<FGetTakeMetadataResponse::FTakeObject>& FGetTakeMetadataResponse::GetTakes() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return Takes;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
TProtocolResult<void> FGetTakeMetadataResponse::CreateTakeObject(const TSharedPtr<FJsonObject>& InTakeObject, FTakeObject& OutTake) const
{
    CHECK_PARSE(FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GName, OutTake.Name));
    CHECK_PARSE(FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GSlateName, OutTake.Slate));
    CHECK_PARSE(FJsonUtility::ParseNumber(InTakeObject, UE::CPS::Properties::GTakeNumber, OutTake.TakeNumber));
    CHECK_PARSE(FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GDateTime, OutTake.DateTime));
    CHECK_PARSE(FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GAppVersion, OutTake.AppVersion));
    CHECK_PARSE(FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GModel, OutTake.Model));

    // Optional
    FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GSubject, OutTake.Subject);
    FJsonUtility::ParseString(InTakeObject, UE::CPS::Properties::GScenario, OutTake.Scenario);

    const TArray<TSharedPtr<FJsonValue>>* TagsJson;
    TProtocolResult<void> ParseArrayResult = FJsonUtility::ParseArray(InTakeObject, UE::CPS::Properties::GTags, TagsJson);

    if (ParseArrayResult.IsValid())
    {
        for (const TSharedPtr<FJsonValue>& TagJson : *TagsJson)
        {
            OutTake.Tags.Add(TagJson->AsString());
        }
    }

    const TArray<TSharedPtr<FJsonValue>>* FilesJson;
    CHECK_PARSE(FJsonUtility::ParseArray(InTakeObject, UE::CPS::Properties::GFiles, FilesJson));

    for (const TSharedPtr<FJsonValue>& FileJson : *FilesJson)
    {
        const TSharedPtr<FJsonObject>& FileJsonObject = FileJson->AsObject();
        FFileObject File;
        CHECK_PARSE(CreateFileObject(FileJsonObject, File));
        OutTake.Files.Add(MoveTemp(File));
    }

    const TSharedPtr<FJsonObject>* VideoMetadata;
    TProtocolResult<void> ParseVideoObject = FJsonUtility::ParseObject(InTakeObject, UE::CPS::Properties::GVideo, VideoMetadata);
    if (ParseVideoObject.IsValid())
    {
		CHECK_PARSE(FJsonUtility::ParseNumber(*VideoMetadata, UE::CPS::Properties::GFrames, OutTake.Video.Frames));
        CHECK_PARSE(FJsonUtility::ParseNumber(*VideoMetadata, UE::CPS::Properties::GFrameRate, OutTake.Video.FrameRate));
        CHECK_PARSE(FJsonUtility::ParseNumber(*VideoMetadata, UE::CPS::Properties::GHeight, OutTake.Video.Height));
        CHECK_PARSE(FJsonUtility::ParseNumber(*VideoMetadata, UE::CPS::Properties::GWidth, OutTake.Video.Width));
    }

    const TSharedPtr<FJsonObject>* AudioMetadata;
    TProtocolResult<void> ParseAudioObject = FJsonUtility::ParseObject(InTakeObject, UE::CPS::Properties::GAudio, AudioMetadata);
    if (ParseAudioObject.IsValid())
    {
        CHECK_PARSE(FJsonUtility::ParseNumber(*AudioMetadata, UE::CPS::Properties::GChannels, OutTake.Audio.Channels));
        CHECK_PARSE(FJsonUtility::ParseNumber(*AudioMetadata, UE::CPS::Properties::GSampleRate, OutTake.Audio.SampleRate));
        CHECK_PARSE(FJsonUtility::ParseNumber(*AudioMetadata, UE::CPS::Properties::GBitsPerChannel, OutTake.Audio.BitsPerChannel));
    }

    return ResultOk;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

TProtocolResult<void> FGetTakeMetadataResponse::CreateFileObject(const TSharedPtr<FJsonObject>& InFileObject, FFileObject& OutFile) const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseString(InFileObject, UE::CPS::Properties::GName, OutFile.Name));
    CHECK_PARSE(FJsonUtility::ParseNumber(InFileObject, UE::CPS::Properties::GLength, OutFile.Length));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    return ResultOk;
}
