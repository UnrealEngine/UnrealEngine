// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaHordeMetaClient.h"
#include "Horde.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "HttpServerConstants.h"

DEFINE_LOG_CATEGORY(LogUbaHorde);

bool FUbaHordeMetaClient::RefreshHttpClient()
{
	FString ServerUrlConfigSource;
	if (FHorde::GetServerUrl(ServerUrl, &ServerUrlConfigSource))
	{
		UE_LOG(LogUbaHorde, Display, TEXT("Getting Horde server URL succeeded [URL: %s, Source: %s]"), *ServerUrl, *ServerUrlConfigSource);
	}
	else
	{
		UE_LOG(LogUbaHorde, Warning, TEXT("Getting Horde server URL failed [Source: %s]"), *ServerUrlConfigSource);
		return false;
	}

	// Try to connect to Horde with HTTP and v2 API
	HttpClient = MakeUnique<FHordeHttpClient>(ServerUrl);

	if (!HttpClient->Login(FApp::IsUnattended()))
	{
		UE_LOG(LogUbaHorde, Warning, TEXT("Login to Horde server [URL: %s, Source: %s] failed"), *ServerUrl, *ServerUrlConfigSource);
		return false;
	}

	return true;
}

static const TCHAR* LexToString(EHordeTransportEncryption InTransportEncrypted)
{
	switch (InTransportEncrypted)
	{
	case EHordeTransportEncryption::None:	break;
	case EHordeTransportEncryption::AES:	return TEXT("aes");
	}
	return TEXT("");
}

static void BuildHordeRequestJsonBody(TStringBuilder<1024>& RequestJsonBody, const FString& InPoolId, EHordeTransportEncryption InTransportEncrypted)
{
	RequestJsonBody.AppendChar(TEXT('{'));

	// Append requirements: pool ID and whether it should be allocated exclusively for this request
	RequestJsonBody.Appendf(TEXT("\"requirements\":{\"pool\":\"%s\",\"exclusive\":true}"), *InPoolId);

	// Append connection information if encryption is enabled
	if (InTransportEncrypted != EHordeTransportEncryption::None)
	{
		RequestJsonBody.Appendf(TEXT(",\"connection\":{\"encryption\":\"%s\",\"modePreference\":\"Direct\"}"), LexToString(InTransportEncrypted));
	}

	RequestJsonBody.AppendChar(TEXT('}'));
}

TSharedPtr<FUbaHordeMetaClient::HordeMachinePromise, ESPMode::ThreadSafe> FUbaHordeMetaClient::RequestMachine(const FString& PoolId, const TCHAR* Machine, EHordeTransportEncryption Encryption)
{
	TSharedPtr<HordeMachinePromise> Promise = MakeShared<HordeMachinePromise, ESPMode::ThreadSafe>();

	const FString ResourcePath = FString::Format(TEXT("api/v2/compute/{0}"), { Machine != nullptr ? Machine : TEXT("default") });

	FHttpRequestRef Request = HttpClient->CreateRequest(TEXT("POST"), *ResourcePath);

	Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);

	// Post JSON document with constraints to acquire a Horde agent. Use pool of agents (e.g. "BoxLinux" or "BoxWin")
	// and require exclusive access or UbaStorage will fail to initialize the next time we connect to the same machine.
	TStringBuilder<1024> RequestJsonBody;
	BuildHordeRequestJsonBody(RequestJsonBody, PoolId, Encryption);

	Request->SetContentAsString(RequestJsonBody.ToString());
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));

	UE_LOG(LogUbaHorde, Log, TEXT("Requesting Horde agent with JSON descriptor: '%s'"), RequestJsonBody.ToString());

	Request->OnProcessRequestComplete().BindLambda(
		[this, Promise, Encryption](FHttpRequestPtr /*Request*/, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
		{
			FHordeRemoteMachineInfo Info;
			Info.Ip = TEXT("");
			Info.Port = 0xFFFF;
			Info.bRunsWindowOS = false;
			FMemory::Memset(Info.Nonce, 0, sizeof(Info.Nonce));

			if (!bConnectedSuccessfully || !HttpResponse.IsValid())
			{
				UE_LOG(LogUbaHorde, Display, TEXT("No response from Horde"));
				Promise->SetValue(MakeTuple(HttpResponse, Info));
				return;
			}

			const EHttpServerResponseCodes ResponseCode = (EHttpServerResponseCodes)HttpResponse->GetResponseCode();
			const FString ResponseStr = HttpResponse->GetContentAsString();

			if (ResponseCode == EHttpServerResponseCodes::ServiceUnavail ||
				ResponseCode == EHttpServerResponseCodes::TooManyRequests)
			{
				// Service Unavailable
				UE_LOG(LogUbaHorde, Display, TEXT("Horde agent request returned with HTTP/%d: %s"), ResponseCode, *ResponseStr);
				Promise->SetValue(MakeTuple(HttpResponse, Info));
				return;
			}

			TSharedPtr<FJsonValue> OutJson;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseStr);

			if (!FJsonSerializer::Deserialize(Reader, OutJson, FJsonSerializer::EFlags::None))
			{
				// Report invalid response body with Display verbosity only, since this should not fail a CIS job
				UE_LOG(LogUbaHorde, Display, TEXT("Invalid response body: %s"), *ResponseStr);
				Promise->SetValue(MakeTuple(HttpResponse, Info));
				return;
			}

			TSharedPtr<FJsonValue> NonceValue = OutJson->AsObject()->TryGetField(TEXT("nonce"));
			TSharedPtr<FJsonValue> IpValue = OutJson->AsObject()->TryGetField(TEXT("ip"));
			TSharedPtr<FJsonValue> PortValue = OutJson->AsObject()->TryGetField(TEXT("port"));

			if (!NonceValue.Get() || !IpValue.Get() || !PortValue.Get())
			{
				// Report invalid response body with Display verbosity only, since this should not fail a CIS job
				UE_LOG(LogUbaHorde, Display, TEXT("Invalid response body: %s"), *ResponseStr);
				Promise->SetValue(MakeTuple(HttpResponse, Info));
				return;
			}

			FString OsFamily(TEXT("UNKNOWN-OS"));

			uint16 LogicalCores = 0;
			uint16 PhysicalCores = 0;

			if (TSharedPtr<FJsonValue> PropertiesValue = OutJson->AsObject()->TryGetField(TEXT("properties")))
			{
				for (const TSharedPtr<FJsonValue>& PropertyEntryValue : PropertiesValue->AsArray())
				{
					checkf(PropertyEntryValue.Get(), TEXT("null pointer in JSON array object of node \"properties\""));
					const FString PropertyElementString = PropertyEntryValue->AsString();
					if (PropertyElementString.StartsWith(TEXT("OSFamily=")))
					{
						OsFamily = *PropertyElementString + 9;
						if (OsFamily == TEXT("Windows"))
						{
							Info.bRunsWindowOS = true;
						}
					}
					if (PropertyElementString.StartsWith(TEXT("LogicalCores=")))
					{
						LogicalCores = (uint16)FCString::Atoi(*PropertyElementString + 13);
					}
					if (PropertyElementString.StartsWith(TEXT("PhysicalCores=")))
					{
						PhysicalCores = (uint16)FCString::Atoi(*PropertyElementString + 14);
					}
				}
			}

			if (LogicalCores)
			{
				Info.LogicalCores = LogicalCores;
			}
			else if (PhysicalCores)
			{
				Info.LogicalCores = PhysicalCores * 2;
			}
			else
			{
				Info.LogicalCores = 16; // Wild guess
			}

			// Log summary of assigned Horde machine
			FString NonceString = NonceValue->AsString();
			FString IpString = IpValue->AsString();
			uint16 PortNumber = (uint16)PortValue->AsNumber();

			FString HordeMachineSummary = FString::Printf(TEXT("UBA Horde machine assigned (%s) [%s:%u]"), *OsFamily, *IpString, (uint32)PortNumber);

#if WITH_SSL
			if (Encryption == EHordeTransportEncryption::AES)
			{
				TSharedPtr<FJsonValue> KeyValue = OutJson->AsObject()->TryGetField(TEXT("key"));
				FString KeyString = KeyValue ? KeyValue->AsString() : FString();
				if (KeyString.IsEmpty())
				{
					HordeMachineSummary += TEXT(" [AES key missing]");
				}
				else if (KeyString.Len() != sizeof(Info.Key) * 2)
				{
					HordeMachineSummary += TEXT(" [AES key corrupted]");
				}
				else
				{
					FString::ToHexBlob(KeyString, Info.Key, sizeof(Info.Key));
					HordeMachineSummary += TEXT(" [AES key received]");
				}
			}

			Info.Encryption = Encryption;
#endif

			if (TSharedPtr<FJsonValue> LeaseIdValue = OutJson->AsObject()->TryGetField(TEXT("leaseId")))
			{
				HordeMachineSummary += FString::Format(TEXT(": {0}lease/{1}"), { this->ServerUrl, LeaseIdValue->AsString() });
			}

			UE_LOG(LogUbaHorde, Display, TEXT("%s"), *HordeMachineSummary);

			// Return final response information
			Info.Ip = IpString;
			Info.Port = PortNumber;
			FString::ToHexBlob(NonceString, Info.Nonce, HORDE_NONCE_SIZE);

			Promise->SetValue(MakeTuple(HttpResponse, Info));
		});

	Request->ProcessRequest();

	return Promise;
}
