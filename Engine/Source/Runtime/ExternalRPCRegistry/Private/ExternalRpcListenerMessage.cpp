// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ExternalRpcListenerMessage.h"

#if WITH_RPC_REGISTRY
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonWriter.h"
#include "Misc/SecureHash.h"

const TCHAR* FExternalRpcListenerMessage::SendMessageRoute = TEXT("sendmessage");

FString FExternalRpcListenerMessage::GetUri(const FString& ListenerAddress, const FString& Route)
{
	return FString::Printf(TEXT("http://%s/%s"), *ListenerAddress, *Route);
}

FString FExternalRpcListenerMessage::BuildBody(const FString& SenderId, const FString& Category, const FString& Payload, const FString& Key,
	const FString& Token, int64 Sequence)
{
	FString Body;
	TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&Body);
	JsonWriter->WriteObjectStart();
	JsonWriter->WriteValue(TEXT("senderid"), SenderId);
	JsonWriter->WriteValue(TEXT("category"), Category);
	JsonWriter->WriteValue(TEXT("payload"), Payload);
	if (!Key.IsEmpty())
	{
		// UnrealStartupProgress.IsSigned recomputes this over the same fields with the key and the token it issued
		JsonWriter->WriteValue(TEXT("sequence"), Sequence);
		const FTCHARToUTF8 KeyUtf8(*Key);
		const FTCHARToUTF8 SignedUtf8(*FString::Printf(TEXT("%s\n%s\n%s\n%s\n%lld"), *SenderId, *Category, *Payload, *Token, Sequence));
		uint8 Hash[FSHA1::DigestSize];
		FSHA1::HMACBuffer(KeyUtf8.Get(), KeyUtf8.Length(), SignedUtf8.Get(), SignedUtf8.Length(), Hash);
		JsonWriter->WriteValue(TEXT("signature"), BytesToHex(Hash, FSHA1::DigestSize));
	}
	JsonWriter->WriteObjectEnd();
	JsonWriter->Close();
	return Body;
}

FHttpRequestPtr FExternalRpcListenerMessage::PostTo(const FString& ListenerAddress, const FString& Route, const FString& Body, float TimeoutSeconds,
	TFunction<void(int32, const FString&)> OnAnswered, bool bCompleteOnHttpThread)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(GetUri(ListenerAddress, Route));
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetContentAsString(Body);
	if (TimeoutSeconds > 0.0f)
	{
		Request->SetTimeout(TimeoutSeconds);
	}
	if (bCompleteOnHttpThread)
	{
		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
	}
	if (OnAnswered)
	{
		Request->OnProcessRequestComplete().BindLambda([OnAnswered](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			const bool bAnswered = bConnectedSuccessfully && Response.IsValid();
			OnAnswered(bAnswered ? Response->GetResponseCode() : 0, bAnswered ? Response->GetContentAsString() : FString());
		});
	}
	return Request->ProcessRequest() ? FHttpRequestPtr(Request) : nullptr;
}
#endif // WITH_RPC_REGISTRY
