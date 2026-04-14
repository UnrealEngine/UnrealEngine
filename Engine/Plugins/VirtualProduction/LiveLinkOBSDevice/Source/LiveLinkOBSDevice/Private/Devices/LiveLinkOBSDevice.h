// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "LiveLinkDevice.h"
#include "LiveLinkDeviceCapability_Connection.h"
#include "LiveLinkDeviceCapability_Recording.h"
#include "LiveLinkOBSDevice.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogLiveLinkOBSDevice, Log, All);

class IWebSocket;

// -----------------------------------------------------------------------
// Settings
// -----------------------------------------------------------------------

/** Persisted settings for an OBS device instance. */
UCLASS()
class ULiveLinkOBSDeviceSettings : public ULiveLinkDeviceSettings
{
    GENERATED_BODY()

public:
    /** User-visible name shown in the device table. */
    UPROPERTY(EditAnywhere, Category="OBS Device")
    FString DisplayName = TEXT("OBS Studio");

    /** Host running OBS WebSocket server (e.g. 127.0.0.1 or a remote IP). */
    UPROPERTY(EditAnywhere, Category="OBS Device")
    FString Host = TEXT("127.0.0.1");

    /** Port configured in OBS Tools > WebSocket Server Settings (default 4455). */
    UPROPERTY(EditAnywhere, Category="OBS Device")
    int32 Port = 4455;

    /** Password set in OBS WebSocket Server Settings. Leave empty if authentication is disabled. */
    UPROPERTY(EditAnywhere, Category="OBS Device", meta=(PasswordField=true))
    FString Password;

    /**
     * Format string for the OBS recording filename.
     * Uses NamingTokens syntax; wrap token names in curly braces.
     * LLH tokens (namespace "llh"): {slate}, {take}, {session}, {config}
     * Global tokens: {project}, {user}, {yyyy}, {mm}, {Ddd}, etc.
     */
    UPROPERTY(EditAnywhere, Category="OBS Device", meta=(NamingTokens))
    FString FilenameFormat = TEXT("{slate}-{take}");
};


// -----------------------------------------------------------------------
// Device
// -----------------------------------------------------------------------

/**
 * Live Link Hub device that controls OBS Studio recording via the OBS WebSocket v5 protocol.
 *
 * Supports:
 *   - Start / Stop recording (driven by the Live Link Hub recording session)
 *   - Setting the recording filename (driven by the Hub slate name)
 */
UCLASS(BlueprintType, meta=(DisplayName="OBS Studio"))
class ULiveLinkOBSDevice : public ULiveLinkDevice
    , public ILiveLinkDeviceCapability_Connection
    , public ILiveLinkDeviceCapability_Recording
{
    GENERATED_BODY()

public:
    ULiveLinkOBSDeviceSettings* GetSettings()             { return GetDeviceSettings<ULiveLinkOBSDeviceSettings>(); }
    const ULiveLinkOBSDeviceSettings* GetSettings() const { return GetDeviceSettings<ULiveLinkOBSDeviceSettings>(); }

    //~ Begin ULiveLinkDevice interface
    virtual TSubclassOf<ULiveLinkDeviceSettings> GetSettingsClass() const override { return ULiveLinkOBSDeviceSettings::StaticClass(); }
    virtual FText         GetDisplayName()  const override;
    virtual EDeviceHealth GetDeviceHealth() const override;
    virtual FText         GetHealthText()   const override;
    virtual void OnDeviceAdded()   override;
    virtual void OnDeviceRemoved() override;
    virtual void OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent) override;
    //~ End ULiveLinkDevice interface

    //~ Begin ILiveLinkDeviceCapability_Connection interface
    virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const override;
    virtual FString GetHardwareId_Implementation()                                    const override;
    virtual bool    SetHardwareId_Implementation(const FString& InHardwareID)               override { return false; }
    virtual bool    Connect_Implementation()                                                override;
    virtual bool    Disconnect_Implementation()                                             override;
protected:
    virtual void    SetConnectionStatus(ELiveLinkDeviceConnectionStatus InStatus)           override;
    //~ End ILiveLinkDeviceCapability_Connection interface

public:
    //~ Begin ILiveLinkDeviceCapability_Recording interface
    virtual bool StartRecording_Implementation() override;
    virtual bool StopRecording_Implementation()  override;
    virtual bool IsRecording_Implementation() const override;
    //~ End ILiveLinkDeviceCapability_Recording interface

private:
    // ----------------------------------------------------------------
    // WebSocket lifecycle
    // ----------------------------------------------------------------

    /** Open the WebSocket connection to OBS. */
    void Connect();

    /** Close the WebSocket connection gracefully. */
    void Disconnect();

    /** Reset transient state (called on any disconnect path). */
    void OnDisconnect();

    // ----------------------------------------------------------------
    // OBS WebSocket v5 protocol
    // ----------------------------------------------------------------

    /** Called when the WebSocket connects. OBS sends a Hello immediately after. */
    void HandleConnected();

    /** Called when the WebSocket receives a text message from OBS. */
    void HandleMessage(const FString& InMessage);

    /** Called when the WebSocket connection is lost. */
    void HandleClosed(int32 StatusCode, const FString& Reason, bool bWasClean);

    /** Called when the WebSocket encounters an error. */
    void HandleError(const FString& Error);

    // ----------------------------------------------------------------
    // OBS WebSocket op handlers
    // ----------------------------------------------------------------

    /** Op 0 (Hello): OBS announces its version and optional auth challenge. */
    void HandleHello(const TSharedRef<FJsonObject>& InPayload);

    /** Op 5 (Event): OBS pushed an event (e.g. RecordStateChanged). */
    void HandleEvent(const TSharedRef<FJsonObject>& InPayload);

    // ----------------------------------------------------------------
    // OBS WebSocket request helpers
    // ----------------------------------------------------------------

    /** Send an Identify (op 1) message. Pass the computed auth response, or empty string if auth is not required. */
    void SendIdentify(const FString& InAuthResponse);

    /** Send a request (op 6) to OBS. Returns the request ID used. */
    FString SendRequest(const FString& InRequestType, TSharedPtr<FJsonObject> InRequestData = nullptr);

    /** Build and send a raw JSON string over the WebSocket. */
    void SendRaw(const FString& InJson);

    // ----------------------------------------------------------------
    // Live Link Hub session callbacks
    // ----------------------------------------------------------------
    void HandleSlateNameChanged(FStringView InSlateName);
    void HandleTakeNumberChanged(int32 InTakeNumber);

    /** Evaluate the FilenameFormat naming-tokens template and push the result to OBS as the recording filename. */
    void SendFilenameToOBS();

    // ----------------------------------------------------------------
    // Auth helpers
    // ----------------------------------------------------------------

    /** Compute the OBS WebSocket v5 auth response string. */
    static FString ComputeAuthResponse(const FString& InPassword, const FString& InChallenge, const FString& InSalt);

    // ----------------------------------------------------------------
    // State
    // ----------------------------------------------------------------

    ELiveLinkDeviceConnectionStatus ConnectionStatus = ELiveLinkDeviceConnectionStatus::Disconnected;

    TSharedPtr<IWebSocket> WebSocket;

    /** True once OBS has accepted our Identify message (op 2 Identified received). */
    bool bIdentified = false;

    /** Current recording state as reported by OBS events. */
    bool bIsRecording = false;

    /** Counter for generating unique request IDs. */
    uint32 RequestCounter = 0;

    /** True when Disconnect() was called deliberately; suppresses the auto-reconnect. */
    bool bIntentionalDisconnect = false;

    /** True when OBS rejected our authentication (close code 4009); suppresses reconnect and shows an error. */
    bool bAuthFailed = false;

    /** True when OBS requires authentication but the password field is blank. */
    bool bPasswordRequired = false;

    /** True when a connection setting changed while connected; triggers a reconnect once the current disconnect completes. */
    bool bReconnectAfterSettingsChange = false;

    /** Handle for the pending reconnect ticker. Valid only while a reconnect is scheduled. */
    FTSTicker::FDelegateHandle ReconnectTickerHandle;

    /** Seconds to wait before attempting to reconnect after an unexpected disconnect. */
    static constexpr float ReconnectDelay = 5.f;
};
