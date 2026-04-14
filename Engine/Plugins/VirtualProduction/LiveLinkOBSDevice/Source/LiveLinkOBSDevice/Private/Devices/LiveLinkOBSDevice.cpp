// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkOBSDevice.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "IWebSocket.h"

#if LLOBS_WITH_OPENSSL
#include <openssl/sha.h>
#endif
#include "LiveLinkHub/ILiveLinkRecordingSession.h"
#include "Logging/StructuredLog.h"
#include "Misc/Base64.h"
#include "NamingTokensEngineSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "WebSocketsModule.h"


DEFINE_LOG_CATEGORY(LogLiveLinkOBSDevice);

#define LOCTEXT_NAMESPACE "LiveLinkOBSDevice"


// -----------------------------------------------------------------------
// OBS WebSocket v5 op-codes
// https://github.com/obsproject/obs-websocket/blob/master/docs/generated/protocol.md
// -----------------------------------------------------------------------
namespace OBSWebSocketOpCode
{
    static constexpr int32 Hello      = 0;  // OBS → Client
    static constexpr int32 Identify   = 1;  // Client → OBS
    static constexpr int32 Identified = 2;  // OBS → Client
    static constexpr int32 Event      = 5;  // OBS → Client
    static constexpr int32 Request    = 6;  // Client → OBS
    static constexpr int32 Response   = 7;  // OBS → Client
}


// -----------------------------------------------------------------------
// ULiveLinkDevice interface
// -----------------------------------------------------------------------

FText ULiveLinkOBSDevice::GetDisplayName() const
{
    return FText::FromString(GetSettings()->DisplayName);
}

EDeviceHealth ULiveLinkOBSDevice::GetDeviceHealth() const
{
    if (bAuthFailed)
    {
        return EDeviceHealth::Error;
    }
    if (bPasswordRequired)
    {
        return EDeviceHealth::Warning;
    }

    switch (ConnectionStatus)
    {
        case ELiveLinkDeviceConnectionStatus::Connected:    return bIdentified ? EDeviceHealth::Good : EDeviceHealth::Info;
        case ELiveLinkDeviceConnectionStatus::Connecting:    return EDeviceHealth::Warning;
        case ELiveLinkDeviceConnectionStatus::Disconnecting: return EDeviceHealth::Warning;
        case ELiveLinkDeviceConnectionStatus::Disconnected: return EDeviceHealth::Warning;
        default:                                             return EDeviceHealth::Error;
    }
}

FText ULiveLinkOBSDevice::GetHealthText() const
{
    if (bAuthFailed)
    {
        return LOCTEXT("HealthText_AuthFailed", "Authentication failed. Check password.");
    }
    if (bPasswordRequired)
    {
        return LOCTEXT("HealthText_PasswordRequired", "OBS requires a password. Enter one in device settings.");
    }

    switch (ConnectionStatus)
    {
        case ELiveLinkDeviceConnectionStatus::Connected:
            return bIdentified
                ? FText::GetEmpty()
                : LOCTEXT("HealthText_Authenticating", "Authenticating...");
        case ELiveLinkDeviceConnectionStatus::Connecting:
            return LOCTEXT("HealthText_Connecting", "Connecting...");
        case ELiveLinkDeviceConnectionStatus::Disconnecting:
            return LOCTEXT("HealthText_Disconnecting", "Disconnecting...");
        default:
            return LOCTEXT("HealthText_Disconnected", "Not connected");
    }
}

void ULiveLinkOBSDevice::OnDeviceAdded()
{
    if (IModularFeatures::Get().IsModularFeatureAvailable(ILiveLinkRecordingSession::GetModularFeatureName()))
    {
        ILiveLinkRecordingSession& Session = ILiveLinkRecordingSession::Get();
        Session.OnSlateNameChanged().AddUObject(this, &ULiveLinkOBSDevice::HandleSlateNameChanged);
        Session.OnTakeNumberChanged().AddUObject(this, &ULiveLinkOBSDevice::HandleTakeNumberChanged);
    }
    Connect();
}

void ULiveLinkOBSDevice::OnDeviceRemoved()
{
    if (IModularFeatures::Get().IsModularFeatureAvailable(ILiveLinkRecordingSession::GetModularFeatureName()))
    {
        ILiveLinkRecordingSession& Session = ILiveLinkRecordingSession::Get();
        Session.OnSlateNameChanged().RemoveAll(this);
        Session.OnTakeNumberChanged().RemoveAll(this);
    }
    Disconnect();
}

void ULiveLinkOBSDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
    Super::OnSettingChanged(InPropertyChangedEvent);

    const FName Changed = InPropertyChangedEvent.GetPropertyName();

    static const FName HostName     = GET_MEMBER_NAME_CHECKED(ULiveLinkOBSDeviceSettings, Host);
    static const FName PortName     = GET_MEMBER_NAME_CHECKED(ULiveLinkOBSDeviceSettings, Port);
    static const FName PasswordName = GET_MEMBER_NAME_CHECKED(ULiveLinkOBSDeviceSettings, Password);
    static const FName FilenameFormatName = GET_MEMBER_NAME_CHECKED(ULiveLinkOBSDeviceSettings, FilenameFormat);

    if (Changed == HostName || Changed == PortName || Changed == PasswordName)
    {
        bReconnectAfterSettingsChange = true;
        Disconnect();
    }
    else if (Changed == FilenameFormatName)
    {
        SendFilenameToOBS();
    }
}


// -----------------------------------------------------------------------
// ILiveLinkDeviceCapability_Connection
// -----------------------------------------------------------------------

ELiveLinkDeviceConnectionStatus ULiveLinkOBSDevice::GetConnectionStatus_Implementation() const
{
    return ConnectionStatus;
}

FString ULiveLinkOBSDevice::GetHardwareId_Implementation() const
{
    const ULiveLinkOBSDeviceSettings* S = GetSettings();
    return FString::Printf(TEXT("%s:%d"), *S->Host, S->Port);
}

bool ULiveLinkOBSDevice::Connect_Implementation()
{
    if (ConnectionStatus == ELiveLinkDeviceConnectionStatus::Connected ||
        ConnectionStatus == ELiveLinkDeviceConnectionStatus::Connecting)
    {
        return false;
    }
    Connect();
    return true;
}

bool ULiveLinkOBSDevice::Disconnect_Implementation()
{
    if (ConnectionStatus == ELiveLinkDeviceConnectionStatus::Disconnected)
    {
        return false;
    }
    Disconnect();
    return true;
}

void ULiveLinkOBSDevice::SetConnectionStatus(ELiveLinkDeviceConnectionStatus InStatus)
{
    ConnectionStatus = InStatus;
    ILiveLinkDeviceCapability_Connection::SetConnectionStatus(InStatus);
}


// -----------------------------------------------------------------------
// ILiveLinkDeviceCapability_Recording
// -----------------------------------------------------------------------

bool ULiveLinkOBSDevice::StartRecording_Implementation()
{
    if (bIsRecording || !bIdentified)
    {
        return false;
    }

    SendFilenameToOBS();

    if (SendRequest(TEXT("StartRecord")).IsEmpty())
    {
        return false;
    }

    UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Sending StartRecord.", GetSettings()->DisplayName);

    return true;
}

bool ULiveLinkOBSDevice::StopRecording_Implementation()
{
    if (!bIsRecording || !bIdentified)
    {
        return false;
    }

    if (SendRequest(TEXT("StopRecord")).IsEmpty())
    {
        return false;
    }

    UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Sending StopRecord.", GetSettings()->DisplayName);

    return true;
}

bool ULiveLinkOBSDevice::IsRecording_Implementation() const
{
    return bIsRecording;
}


// -----------------------------------------------------------------------
// WebSocket lifecycle
// -----------------------------------------------------------------------

void ULiveLinkOBSDevice::Connect()
{
    if (ConnectionStatus != ELiveLinkDeviceConnectionStatus::Disconnected)
    {
        return;
    }

    bAuthFailed = false;
    bPasswordRequired = false;

    const ULiveLinkOBSDeviceSettings* S = GetSettings();
    const FString Url = FString::Printf(TEXT("ws://%s:%d"), *S->Host, S->Port);

    UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Connecting to {Url}.", S->DisplayName, Url);

    WebSocket = FWebSocketsModule::Get().CreateWebSocket(Url, TEXT("obswebsocket.v5"));
    WebSocket->OnConnected()      .AddUObject(this, &ULiveLinkOBSDevice::HandleConnected);
    WebSocket->OnMessage()        .AddUObject(this, &ULiveLinkOBSDevice::HandleMessage);
    WebSocket->OnClosed()         .AddUObject(this, &ULiveLinkOBSDevice::HandleClosed);
    WebSocket->OnConnectionError().AddUObject(this, &ULiveLinkOBSDevice::HandleError);

    SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connecting);
    WebSocket->Connect();
}

void ULiveLinkOBSDevice::Disconnect()
{
    bIntentionalDisconnect = true;

    if (WebSocket && WebSocket->IsConnected())
    {
        SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnecting);
        WebSocket->Close();
    }
    else
    {
        OnDisconnect();
    }
}

void ULiveLinkOBSDevice::OnDisconnect()
{
    bIdentified    = false;
    bIsRecording   = false;
    RequestCounter = 0;

    if (WebSocket)
    {
        WebSocket->OnConnected()      .RemoveAll(this);
        WebSocket->OnMessage()        .RemoveAll(this);
        WebSocket->OnClosed()         .RemoveAll(this);
        WebSocket->OnConnectionError().RemoveAll(this);
        WebSocket.Reset();
    }

    SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);

    // Cancel any previously scheduled reconnect.
    if (ReconnectTickerHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(ReconnectTickerHandle);
        ReconnectTickerHandle.Reset();
    }

    if (!bIntentionalDisconnect)
    {
        UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Unexpected disconnect, reconnecting in {Delay}s.",
            GetSettings()->DisplayName, ReconnectDelay);

        ReconnectTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
            FTickerDelegate::CreateWeakLambda(this, [this](float) -> bool
            {
                ReconnectTickerHandle.Reset();
                Connect();
                return false; // one-shot
            }),
            ReconnectDelay
        );
    }

    bIntentionalDisconnect = false;

    if (bReconnectAfterSettingsChange)
    {
        bReconnectAfterSettingsChange = false;
        Connect();
    }
}


// -----------------------------------------------------------------------
// WebSocket event handlers
// -----------------------------------------------------------------------

void ULiveLinkOBSDevice::HandleConnected()
{
    // OBS sends Hello (op 0) immediately after connection; wait for it before doing anything.
    UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: WebSocket connected; waiting for Hello.", GetSettings()->DisplayName);
    SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
}

void ULiveLinkOBSDevice::HandleMessage(const FString& InMessage)
{
    TSharedPtr<FJsonObject> Root;
    TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(InMessage);
    if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
    {
        UE_LOGFMT(LogLiveLinkOBSDevice, Warning, "{DeviceName}: Failed to parse JSON: {Msg}",
            GetSettings()->DisplayName, InMessage);
        return;
    }

    int32 OpCode = 0;
    if (!Root->TryGetNumberField(TEXT("op"), OpCode))
    {
        UE_LOGFMT(LogLiveLinkOBSDevice, Warning, "{DeviceName}: Message missing 'op' field.", GetSettings()->DisplayName);
        return;
    }

    const TSharedPtr<FJsonObject>* DataObj = nullptr;
    Root->TryGetObjectField(TEXT("d"), DataObj);
    TSharedRef<FJsonObject> Data = DataObj ? DataObj->ToSharedRef() : MakeShared<FJsonObject>();

    switch (OpCode)
    {
        case OBSWebSocketOpCode::Hello:
            HandleHello(Data);
            break;

        case OBSWebSocketOpCode::Identified:
            UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Identified. Device ready.", GetSettings()->DisplayName);
            bIdentified = true;
            SendFilenameToOBS();
            break;

        case OBSWebSocketOpCode::Event:
            HandleEvent(Data);
            break;

        case OBSWebSocketOpCode::Response:
        {
            // Fire-and-forget requests: just log failures.
            const TSharedPtr<FJsonObject>* StatusObj = nullptr;
            if (Data->TryGetObjectField(TEXT("requestStatus"), StatusObj))
            {
                bool bResult = false;
                if ((*StatusObj)->TryGetBoolField(TEXT("result"), bResult) && !bResult)
                {
                    FString RequestType;
                    int32   StatusCode = 0;
                    Data->TryGetStringField(TEXT("requestType"), RequestType);
                    (*StatusObj)->TryGetNumberField(TEXT("code"), StatusCode);
                    UE_LOGFMT(LogLiveLinkOBSDevice, Warning,
                        "{DeviceName}: Request '{RequestType}' failed with OBS status code {StatusCode}.",
                        GetSettings()->DisplayName, RequestType, StatusCode);
                }
            }
            break;
        }

        default:
            break;
    }
}

void ULiveLinkOBSDevice::HandleClosed(int32 StatusCode, const FString& Reason, bool bWasClean)
{
    UE_LOGFMT(LogLiveLinkOBSDevice, Log,
        "{DeviceName}: WebSocket closed (code={StatusCode}, reason='{Reason}', clean={WasClean}).",
        GetSettings()->DisplayName, StatusCode, Reason, bWasClean);

    // OBS close code 4009 means the server rejected our authentication hash.
    // Retrying with the same password would just loop forever, so treat this as
    // an intentional disconnect and surface a clear error instead.
    static constexpr int32 OBSCloseCode_AuthenticationFailed = 4009;
    if (StatusCode == OBSCloseCode_AuthenticationFailed)
    {
        bIntentionalDisconnect = true; // always suppress reconnect on auth failure

        if (bPasswordRequired)
        {
            // Blank password; bPasswordRequired was already set in HandleHello.
            // Leave it set so the Warning state persists; don't escalate to Error.
            UE_LOGFMT(LogLiveLinkOBSDevice, Warning,
                "{DeviceName}: OBS requires authentication, no password configured.",
                GetSettings()->DisplayName);
        }
        else
        {
            // Password was provided but OBS rejected it.
            UE_LOGFMT(LogLiveLinkOBSDevice, Error,
                "{DeviceName}: Authentication failed. Verify the password in device settings.",
                GetSettings()->DisplayName);
            bAuthFailed = true;
        }
    }

    OnDisconnect();
}

void ULiveLinkOBSDevice::HandleError(const FString& Error)
{
    UE_LOGFMT(LogLiveLinkOBSDevice, Error, "{DeviceName}: WebSocket error: {Error}",
        GetSettings()->DisplayName, Error);
    OnDisconnect();
}


// -----------------------------------------------------------------------
// OBS op handlers
// -----------------------------------------------------------------------

void ULiveLinkOBSDevice::HandleHello(const TSharedRef<FJsonObject>& InPayload)
{
    const TSharedPtr<FJsonObject>* AuthObj = nullptr;
    if (InPayload->TryGetObjectField(TEXT("authentication"), AuthObj))
    {
        FString Challenge, Salt;
        (*AuthObj)->TryGetStringField(TEXT("challenge"), Challenge);
        (*AuthObj)->TryGetStringField(TEXT("salt"), Salt);

        if (GetSettings()->Password.IsEmpty())
        {
            UE_LOGFMT(LogLiveLinkOBSDevice, Warning,
                "{DeviceName}: OBS requires authentication but no password is configured.",
                GetSettings()->DisplayName);
            bPasswordRequired = true;
        }

        SendIdentify(ComputeAuthResponse(GetSettings()->Password, Challenge, Salt));
    }
    else
    {
        SendIdentify(FString());
    }
}

void ULiveLinkOBSDevice::HandleEvent(const TSharedRef<FJsonObject>& InPayload)
{
    FString EventType;
    if (!InPayload->TryGetStringField(TEXT("eventType"), EventType))
    {
        return;
    }

    if (EventType == TEXT("RecordStateChanged"))
    {
        const TSharedPtr<FJsonObject>* EventData = nullptr;
        InPayload->TryGetObjectField(TEXT("eventData"), EventData);
        if (!EventData)
        {
            return;
        }

        FString OutputState;
        (*EventData)->TryGetStringField(TEXT("outputState"), OutputState);

        const bool bNowRecording = (OutputState == TEXT("OBS_WEBSOCKET_OUTPUT_STARTED"));
        if (bIsRecording != bNowRecording)
        {
            bIsRecording = bNowRecording;
            UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Recording state → {State}.",
                GetSettings()->DisplayName, bIsRecording ? TEXT("Recording") : TEXT("Stopped"));
        }
    }
}


// -----------------------------------------------------------------------
// Request helpers
// -----------------------------------------------------------------------

void ULiveLinkOBSDevice::SendIdentify(const FString& InAuthResponse)
{
    TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetNumberField(TEXT("rpcVersion"), 1);
    if (!InAuthResponse.IsEmpty())
    {
        Data->SetStringField(TEXT("authentication"), InAuthResponse);
    }
    Data->SetNumberField(TEXT("eventSubscriptions"), 1 << 6); // Outputs category; includes RecordStateChanged

    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("op"), OBSWebSocketOpCode::Identify);
    Root->SetObjectField(TEXT("d"), Data);

    FString Out;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
    FJsonSerializer::Serialize(Root, Writer);
    SendRaw(Out);
}

FString ULiveLinkOBSDevice::SendRequest(const FString& InRequestType, TSharedPtr<FJsonObject> InRequestData)
{
    if (!WebSocket || !WebSocket->IsConnected())
    {
        return FString();
    }

    const FString RequestId = FString::Printf(TEXT("llhub-%u"), ++RequestCounter);

    TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("requestType"), InRequestType);
    Data->SetStringField(TEXT("requestId"),   RequestId);
    if (InRequestData.IsValid())
    {
        Data->SetObjectField(TEXT("requestData"), InRequestData.ToSharedRef());
    }

    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("op"), OBSWebSocketOpCode::Request);
    Root->SetObjectField(TEXT("d"), Data);

    FString Out;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
    FJsonSerializer::Serialize(Root, Writer);
    SendRaw(Out);

    return RequestId;
}

void ULiveLinkOBSDevice::SendRaw(const FString& InJson)
{
    if (WebSocket && WebSocket->IsConnected())
    {
        WebSocket->Send(InJson);
    }
}


// -----------------------------------------------------------------------
// Hub session callbacks
// -----------------------------------------------------------------------

void ULiveLinkOBSDevice::HandleSlateNameChanged(FStringView InSlateName)
{
    (void)InSlateName;
    SendFilenameToOBS();
}

void ULiveLinkOBSDevice::HandleTakeNumberChanged(int32 InTakeNumber)
{
    (void)InTakeNumber;
    SendFilenameToOBS();
}

void ULiveLinkOBSDevice::SendFilenameToOBS()
{
    if (!bIdentified)
    {
        return;
    }

    UNamingTokensEngineSubsystem* TokenSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();

    FNamingTokenFilterArgs FilterArgs;
    FilterArgs.AdditionalNamespacesToInclude.Add(TEXT("llh"));

    FNamingTokenResultData Result = TokenSubsystem->EvaluateTokenText(
        FText::FromString(GetSettings()->FilenameFormat),
        FilterArgs
    );

    const FString Filename = Result.EvaluatedText.ToString();

    UE_LOGFMT(LogLiveLinkOBSDevice, Log, "{DeviceName}: Setting OBS recording filename to '{Filename}'.",
        GetSettings()->DisplayName, Filename);

    // Update the "FilenameFormatting" key in the current OBS profile's [Output] section.
    // OBS applies this when the next recording starts.
    TSharedRef<FJsonObject> RequestData = MakeShared<FJsonObject>();
    RequestData->SetStringField(TEXT("parameterCategory"), TEXT("Output"));
    RequestData->SetStringField(TEXT("parameterName"),     TEXT("FilenameFormatting"));
    RequestData->SetStringField(TEXT("parameterValue"),    Filename);

    SendRequest(TEXT("SetProfileParameter"), RequestData);
}


// -----------------------------------------------------------------------
// Auth
// -----------------------------------------------------------------------

FString ULiveLinkOBSDevice::ComputeAuthResponse(const FString& InPassword, const FString& InChallenge, const FString& InSalt)
{
    // OBS WebSocket v5 auth:
    //   base64( SHA256( base64( SHA256( password + salt ) ) + challenge ) )

    auto SHA256AndBase64 = [](const FString& InStr) -> FString
    {
        const FTCHARToUTF8 Utf8(*InStr);
        uint8 Digest[32];
#if LLOBS_WITH_OPENSSL
        SHA256_CTX Ctx;
        SHA256_Init(&Ctx);
        SHA256_Update(&Ctx, Utf8.Get(), Utf8.Length());
        SHA256_Final(Digest, &Ctx);
#else
        FMemory::Memzero(Digest);
#endif
        return FBase64::Encode(Digest, sizeof(Digest));
    };

    return SHA256AndBase64(SHA256AndBase64(InPassword + InSalt) + InChallenge);
}


#undef LOCTEXT_NAMESPACE
