// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlResponse.h"
#include "Misc/Optional.h"

#define UE_API METAHUMANCAPTUREPROTOCOLSTACK_API

class FControlRequest
{
public:

    UE_API FControlRequest(FString InAddressPath);
    virtual ~FControlRequest() = default;

    UE_API const FString& GetAddressPath() const;
    UE_API virtual TSharedPtr<FJsonObject> GetBody() const;

private:

    FString AddressPath;
};

class FKeepAliveRequest final : public FControlRequest
{
public:

    using ResponseType = FKeepAliveResponse;

    UE_API FKeepAliveRequest();
};

class FStartSessionRequest final : public FControlRequest
{
public:

    using ResponseType = FStartSessionResponse;

    UE_API FStartSessionRequest();
};

class FStopSessionRequest final : public FControlRequest
{
public:

    using ResponseType = FStopSessionResponse;

    UE_API FStopSessionRequest();
};


class FGetServerInformationRequest final : public FControlRequest
{
public:

    using ResponseType = FGetServerInformationResponse;

    UE_API FGetServerInformationRequest();
};

class FSubscribeRequest final : public FControlRequest
{
public:

    using ResponseType = FSubscribeResponse;

    UE_API FSubscribeRequest();
};

class FUnsubscribeRequest final : public FControlRequest
{
public:

    using ResponseType = FUnsubscribeResponse;

    UE_API FUnsubscribeRequest();
};

class FGetStateRequest final : public FControlRequest
{
public:

    using ResponseType = FGetStateResponse;

    UE_API FGetStateRequest();
};

class FStartRecordingTakeRequest final : public FControlRequest
{
public:

    using ResponseType = FStartRecordingTakeResponse;

    UE_API FStartRecordingTakeRequest(FString InSlateName, 
                               uint16 InTakeNumber, 
                               TOptional<FString> InSubject = TOptional<FString>(),
							   TOptional<FString> InScenario = TOptional<FString>(),
                               TOptional<TArray<FString>> InTags = TOptional<TArray<FString>>());

    UE_API virtual TSharedPtr<FJsonObject> GetBody() const override;

private:

    FString SlateName;
    uint16 TakeNumber;
	TOptional<FString> Subject;
	TOptional<FString> Scenario;
	TOptional<TArray<FString>> Tags;
};

class FStopRecordingTakeRequest final : public FControlRequest
{
public:

    using ResponseType = FStopRecordingTakeResponse;

    UE_API FStopRecordingTakeRequest();
};

class FAbortRecordingTakeRequest final : public FControlRequest
{
public:

	using ResponseType = FAbortRecordingTakeResponse;

	UE_API FAbortRecordingTakeRequest();
};

class FGetTakeListRequest final : public FControlRequest
{
public:

    using ResponseType = FGetTakeListResponse;

    UE_API FGetTakeListRequest();
};

class FGetTakeMetadataRequest final : public FControlRequest
{
public:

    using ResponseType = FGetTakeMetadataResponse;

    UE_API FGetTakeMetadataRequest(TArray<FString> InNames);

    UE_API virtual TSharedPtr<FJsonObject> GetBody() const override;

private:

    TArray<FString> Names;
};

#undef UE_API
