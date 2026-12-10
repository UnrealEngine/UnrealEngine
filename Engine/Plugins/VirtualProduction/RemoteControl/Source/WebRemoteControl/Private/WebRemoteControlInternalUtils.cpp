// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRemoteControlInternalUtils.h"

#include "HAL/PlatformProcess.h"
#include "HttpServerRequest.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Base64.h"
#include "Misc/Parse.h"
#include "Misc/WildcardString.h"
#include "PlatformHttp.h"
#include "RCAllowedRemoteFunctionCallUtilities.h"
#include "RemoteControlSettings.h"
#include "Serialization/JsonReader.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace RemotePayloadSerializer
{
FName NAME_Get = "GET";
FName NAME_Put = "PUT";
FName NAME_Post = "POST";
FName NAME_Patch = "PATCH";
FName NAME_Delete = "DELETE";
FName NAME_Options = "OPTIONS";

typedef WIDECHAR PayloadCharType;
const FName ReturnValuePropName(TEXT("ReturnValue"));

void ReplaceFirstOccurence(TConstArrayView<uint8> InPayload, const FString& From, const FString& To, TArray<uint8>& OutModifiedPayload)
{
	if (TCHAR* PropValuePtr = FCString::Stristr((TCHAR*)InPayload.GetData(), *From))
	{
		OutModifiedPayload.Reserve(InPayload.Num() + (To.Len() - (From.Len()) * sizeof(TCHAR)));

		int32 StartIndex = UE_PTRDIFF_TO_INT32(PropValuePtr - (TCHAR*)InPayload.GetData()) * sizeof(TCHAR);
		int32 EndIndex = StartIndex + From.Len() * sizeof(TCHAR);
		TConstArrayView<uint8> RestOfPayload = InPayload.Slice(EndIndex, InPayload.Num() - EndIndex);
		OutModifiedPayload.Append(InPayload.GetData(), StartIndex);
		OutModifiedPayload.Append((uint8*)*To, To.Len() * sizeof(TCHAR));
		OutModifiedPayload.Append(RestOfPayload.GetData(), RestOfPayload.Num());
	}
}

EHttpServerRequestVerbs ParseHttpVerb(FName InVerb)
{
	if (InVerb == NAME_Get)
	{
		return EHttpServerRequestVerbs::VERB_GET;
	}
	else if (InVerb == NAME_Post)
	{
		return EHttpServerRequestVerbs::VERB_POST;
	}
	else if (InVerb == NAME_Put)
	{
		return EHttpServerRequestVerbs::VERB_PUT;
	}
	else if (InVerb == NAME_Patch)
	{
		return EHttpServerRequestVerbs::VERB_PATCH;
	}
	else if (InVerb == NAME_Delete)
	{
		return EHttpServerRequestVerbs::VERB_DELETE;
	}
	else if (InVerb == NAME_Options)
	{
		return EHttpServerRequestVerbs::VERB_OPTIONS;
	}
	else
	{
		return EHttpServerRequestVerbs::VERB_NONE;
	}
}

TSharedRef<FHttpServerRequest> UnwrapHttpRequest(const FRCRequestWrapper& Wrapper, const FHttpServerRequest* TemplateRequest)
{
	TSharedRef<FHttpServerRequest> WrappedHttpRequest = MakeShared<FHttpServerRequest>();
	if (TemplateRequest)
	{
		WrappedHttpRequest->HttpVersion = TemplateRequest->HttpVersion;
		WrappedHttpRequest->Headers = TemplateRequest->Headers;
	}
	else
	{
		// Assign Request defaults.
		WrappedHttpRequest->HttpVersion = HttpVersion::EHttpServerHttpVersion::HTTP_VERSION_1_1;
		WrappedHttpRequest->Headers.Add(TEXT("Content-Type"), { TEXT("application/json") });
	}

	WebRemoteControlInternalUtils::AddWrappedRequestHeader(*WrappedHttpRequest);
	WrappedHttpRequest->Verb = ParseHttpVerb(Wrapper.Verb);
	WrappedHttpRequest->Body = Wrapper.TCHARBody;
	WrappedHttpRequest->Headers.Add(WebRemoteControlInternalUtils::PassphraseHeader, { Wrapper.Passphrase });

	// Parse query parameters from URL, if any
	int32 QueryParamsIndex = 0;
	if (Wrapper.URL.FindChar(TCHAR('?'), QueryParamsIndex))
	{
		FString PathWithoutParams = Wrapper.URL;

		FString QueryParamsStr = PathWithoutParams.Mid(QueryParamsIndex + 1);
		PathWithoutParams.MidInline(0, QueryParamsIndex, EAllowShrinking::No);

		// Split query params
		TArray<FString> QueryParamPairs;
		QueryParamsStr.ParseIntoArray(QueryParamPairs, TEXT("&"), true);
		for (const FString& QueryParamPair : QueryParamPairs)
		{
			int32 Equalsindex = 0;
			if (QueryParamPair.FindChar(TCHAR('='), Equalsindex))
			{
				FString QueryParamKey = FPlatformHttp::UrlDecode(QueryParamPair.Mid(0, Equalsindex));
				FString QueryParamValue = FPlatformHttp::UrlDecode(QueryParamPair.Mid(Equalsindex + 1));
				WrappedHttpRequest->QueryParams.Emplace(MoveTemp(QueryParamKey), MoveTemp(QueryParamValue));
			}
		}

		WrappedHttpRequest->RelativePath = PathWithoutParams;
	}
	else
	{
		WrappedHttpRequest->RelativePath = Wrapper.URL;
	}

	return WrappedHttpRequest;
}

void SerializeWrappedCallResponse(int32 RequestId, TUniquePtr<FHttpServerResponse> Response, FMemoryWriter& Writer)
{
	FRCJsonStructSerializerBackend Backend(Writer, FRCJsonStructSerializerBackend::DefaultSerializerFlags);
	const TSharedPtr<TJsonWriter<ANSICHAR>> JsonWriter = TJsonWriter<ANSICHAR>::Create(&Writer);
	const TArray<FString>* ContentTypeHeaders = Response->Headers.Find(TEXT("Content-Type"));
	const bool bIsBinaryData = ContentTypeHeaders && ContentTypeHeaders->ContainsByPredicate([](const FString& InHeader) { return InHeader.StartsWith(TEXT("image/"));}); 

	JsonWriter->WriteObjectStart();
	JsonWriter->WriteValue(TEXT("RequestId"), RequestId);
	JsonWriter->WriteValue(TEXT("ResponseCode"), static_cast<int32>(Response->Code));
	JsonWriter->WriteIdentifierPrefix(TEXT("ResponseBody"));

	if (Response->Body.Num())
	{
		if (!bIsBinaryData)
		{
			Writer.Serialize((void*)Response->Body.GetData(), Response->Body.Num());
		}
		else
		{
			FString Base64String = FString::Printf(TEXT("\"%s\""), *FBase64::Encode(Response->Body));
			TArray<uint8> WorkingBuffer;
			WebRemoteControlUtils::ConvertToUTF8(Base64String, WorkingBuffer);
			Writer.Serialize((void*)WorkingBuffer.GetData(), WorkingBuffer.Num());
		}
	}
	else
	{
		JsonWriter->WriteNull();
	}

	JsonWriter->WriteObjectEnd();
}

bool DeserializeCall(const FHttpServerRequest& InRequest, FRCCall& OutCall, const FHttpResultCallback& InCompleteCallback)
{
	// Create Json reader to read the payload, the payload will already be validated as being in TCHAR
	FRCCallRequest CallRequest;
	if (!WebRemoteControlInternalUtils::DeserializeRequest(InRequest, &InCompleteCallback, CallRequest))
	{
		return false;
	}

	FString ErrorText;
	bool bSuccess = true;
	if (IRemoteControlModule::Get().ResolveCall(CallRequest.ObjectPath, CallRequest.FunctionName, OutCall.CallRef, &ErrorText))
	{
		// Initialize the param struct with default parameters
		OutCall.TransactionMode = CallRequest.GenerateTransaction ? ERCTransactionMode::AUTOMATIC : ERCTransactionMode::NONE;
		OutCall.ParamStruct = FStructOnScope(OutCall.CallRef.Function.Get());

		// If some parameters were provided, deserialize them
		const FBlockDelimiters& ParametersDelimiters = CallRequest.GetStructParameters().FindChecked(FRCCallRequest::ParametersLabel());
		if (ParametersDelimiters.GetBlockSize() > 0
			&& CallRequest.TCHARBody.IsValidIndex(ParametersDelimiters.BlockStart)
			&& CallRequest.TCHARBody.IsValidIndex(ParametersDelimiters.BlockEnd - 1))
		{
			FMemoryReader Reader(CallRequest.TCHARBody);
			Reader.Seek(ParametersDelimiters.BlockStart);
			Reader.SetLimitSize(ParametersDelimiters.BlockEnd);

			FRCJsonStructDeserializerBackend Backend(Reader);
			if (!FStructDeserializer::Deserialize((void*)OutCall.ParamStruct.GetStructMemory(), *const_cast<UStruct*>(OutCall.ParamStruct.GetStruct()), Backend, FStructDeserializerPolicies()))
			{
				ErrorText = TEXT("Parameters object improperly formatted.");
				bSuccess = false;
			}
		}
	}
	else
	{
		bSuccess = false;
	}

	bSuccess = bSuccess && WebRemoteControlInternalUtils::ValidateFunctionCall(OutCall, &ErrorText);

	if (!bSuccess)
	{
		const FString FormattedMsg = FString::Printf(TEXT("Web Remote Call deserialization error: %s"), *ErrorText);
		UE_LOGF(LogRemoteControl, Error, "%ls", *FormattedMsg);
		IRemoteControlModule::BroadcastError(FormattedMsg);

		TUniquePtr<FHttpServerResponse> Response = WebRemoteControlInternalUtils::CreateHttpResponse();
		WebRemoteControlInternalUtils::CreateUTF8ErrorMessage(ErrorText, Response->Body);
		InCompleteCallback(MoveTemp(Response));
	}

	return bSuccess;
}

bool SerializeCall(const FRCCall& InCall, TArray<uint8>& OutPayload, bool bOnlyReturn)
{
	FMemoryWriter Writer(OutPayload);
	TSharedPtr<TJsonWriter<PayloadCharType>> JsonWriter;

	if (!bOnlyReturn)
	{
		// Create Json writer to write the payload, if we do not just write the return value back.
		JsonWriter = TJsonWriter<PayloadCharType>::Create(&Writer);

		JsonWriter->WriteObjectStart();
		JsonWriter->WriteValue(TEXT("ObjectPath"), InCall.CallRef.Object->GetPathName());
		JsonWriter->WriteValue(TEXT("FunctionName"), InCall.CallRef.Function->GetFName().ToString());
		JsonWriter->WriteIdentifierPrefix(TEXT("Parameters"));
	}

	// write the param struct
	FRCJsonStructSerializerBackend Backend(Writer, FRCJsonStructSerializerBackend::DefaultSerializerFlags);
	FStructSerializerPolicies Policies;

	if (bOnlyReturn)
	{
		Policies.PropertyFilter = [](const FProperty* CurrentProp, const FProperty* ParentProperty) -> bool
		{
			return CurrentProp->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm) || ParentProperty != nullptr;
		};
	}

	FStructSerializer::Serialize((void*)InCall.ParamStruct.GetStructMemory(), *const_cast<UStruct*>(InCall.ParamStruct.GetStruct()), Backend, Policies);

	if (!bOnlyReturn)
	{
		JsonWriter->WriteObjectEnd();
	}

	return true;
}

bool DeserializeObjectRef(const FHttpServerRequest& InRequest, FRCObjectReference& OutObjectRef, FRCObjectRequest& OutDeserializedRequest, const FHttpResultCallback& InCompleteCallback)
{
	if (!WebRemoteControlInternalUtils::DeserializeRequest(InRequest, &InCompleteCallback, OutDeserializedRequest))
	{
		return false;
	}

	FString ErrorText;

	// If we properly identified the object path, property name and access type as well as identified the starting / end position for property value
	// resolve the object reference
	const bool bResolved = IRemoteControlModule::Get().ResolveObject(OutDeserializedRequest.GetAccessValue(), OutDeserializedRequest.ObjectPath, OutDeserializedRequest.PropertyName, OutObjectRef, &ErrorText);

	if (bResolved && OutObjectRef.IsValid() && !WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(OutObjectRef, &ErrorText))
	{
		OutObjectRef = FRCObjectReference();
	}

	if (!ErrorText.IsEmpty())
	{
		const FString FormattedMsg = FString::Printf(TEXT("Web Remote Object Access error: %s"), *ErrorText);
		UE_LOGF(LogRemoteControl, Error, "%ls", *FormattedMsg);
		IRemoteControlModule::BroadcastError(FormattedMsg);

		TUniquePtr<FHttpServerResponse> Response = WebRemoteControlInternalUtils::CreateHttpResponse();
		WebRemoteControlInternalUtils::CreateUTF8ErrorMessage(ErrorText, Response->Body);
		InCompleteCallback(MoveTemp(Response));
		return false;
	}

	return true;
}
}

TUniquePtr<FHttpServerResponse> WebRemoteControlInternalUtils::CreateHttpResponse(EHttpServerResponseCodes InResponseCode)
{
	TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
	AddCORSHeaders(Response.Get());
	AddContentTypeHeaders(Response.Get(), TEXT("application/json"));
	Response->Code = InResponseCode;
	return Response;
}

TUniquePtr<FHttpServerResponse> WebRemoteControlInternalUtils::CreatedInvalidPassphraseResponse()
{
	TUniquePtr<FHttpServerResponse> Response = CreateHttpResponse(EHttpServerResponseCodes::Denied);
	CreateUTF8ErrorMessage(InvalidPassphraseError, Response->Body);
	return Response;
}

void WebRemoteControlInternalUtils::CreateUTF8ErrorMessage(const FString& InMessage, TArray<uint8>& OutUTF8Message)
{
	WebRemoteControlUtils::ConvertToUTF8(FString::Printf(TEXT("{ \"errorMessage\": \"%s\" }"), *InMessage), OutUTF8Message);
}

bool WebRemoteControlInternalUtils::GetStructParametersDelimiters(TConstArrayView<uint8> InTCHARPayload, TMap<FString, FBlockDelimiters>& InOutStructParameters, FString* OutErrorText)
{
	typedef WIDECHAR PayloadCharType;
	FMemoryReaderView Reader(InTCHARPayload);
	TSharedRef<TJsonReader<PayloadCharType>> JsonReader = TJsonReader<PayloadCharType>::Create(&Reader);

	EJsonNotation Notation;

	FString ErrorText;
	// The payload should be an object
	JsonReader->ReadNext(Notation);
	if (Notation != EJsonNotation::ObjectStart)
	{
		ErrorText = TEXT("Expected json object.");
	}

	// Mark the start/end of the param object in the payload
	while (JsonReader->ReadNext(Notation) && ErrorText.IsEmpty())
	{
		switch (Notation)
		{
			// this should mean we reached the parameters field, record the start and ending offset
		case EJsonNotation::ObjectStart:
		case EJsonNotation::ArrayStart:
			if (FBlockDelimiters* Delimiters = InOutStructParameters.Find(JsonReader->GetIdentifier()))
			{
				Delimiters->BlockStart = Reader.Tell() - sizeof(PayloadCharType);

				auto Skip = [&JsonReader, &Notation]() { return Notation == EJsonNotation::ObjectStart ? JsonReader->SkipObject() : JsonReader->SkipArray(); };
				if (Skip())
				{
					Delimiters->BlockEnd = Reader.Tell();
				}
				else
				{
					ErrorText = FString::Printf(TEXT("%s object improperly formatted."), *JsonReader->GetIdentifier());
				}
			}
			break;
		case EJsonNotation::Error:
			ErrorText = JsonReader->GetErrorMessage();
			break;
		default:
			// Ignore any other fields
			break;
		}
	}

	if (!ErrorText.IsEmpty())
	{
		const FString FormattedMsg = FString::Printf(TEXT("Web Remote Control deserialization error: %s"), *ErrorText);
		UE_LOGF(LogRemoteControl, Error, "%ls", *FormattedMsg);
		IRemoteControlModule::BroadcastError(FormattedMsg);

		if (OutErrorText)
		{
			*OutErrorText = MoveTemp(ErrorText);
		}
		return false;
	}

	return true;
}

bool WebRemoteControlInternalUtils::GetBatchRequestStructDelimiters(TConstArrayView<uint8> InTCHARPayload, TMap<int32, FBlockDelimiters>& OutStructParameters, FString* OutErrorText)
{
	typedef WIDECHAR PayloadCharType;
	FMemoryReaderView Reader(InTCHARPayload);
	TSharedRef<TJsonReader<PayloadCharType>> JsonReader = TJsonReader<PayloadCharType>::Create(&Reader);

	EJsonNotation Notation;

	FString ErrorText;
	// The payload should be an object
	JsonReader->ReadNext(Notation);
	if (Notation != EJsonNotation::ObjectStart)
	{
		ErrorText = TEXT("Expected json object.");
	}

	bool bHasEncounteredError = false;
	int32 LastEncounteredRequestId = -1;

	// Mark the start/end of the param object in the payload
	while (!bHasEncounteredError && JsonReader->ReadNext(Notation))
	{
		switch (Notation)
		{

		case EJsonNotation::Number:
			if (JsonReader->GetIdentifier() == TEXT("RequestId"))
			{
				LastEncounteredRequestId = JsonReader->GetValueAsNumber();
			}
			break;
		case EJsonNotation::ObjectStart:
			if (JsonReader->GetIdentifier() == TEXT("Body"))
			{
				FBlockDelimiters& Delimiters = OutStructParameters.Add(LastEncounteredRequestId, FBlockDelimiters{});
				Delimiters.BlockStart = Reader.Tell() - sizeof(PayloadCharType);
				if (JsonReader->SkipObject())
				{
					Delimiters.BlockEnd = Reader.Tell();
				}
				else
				{
					ErrorText = FString::Printf(TEXT("%s object improperly formatted."), *JsonReader->GetIdentifier());
				}
			}
			break;
		case EJsonNotation::Error:
			bHasEncounteredError = true;
			ErrorText = JsonReader->GetErrorMessage();
			break;
		default:
			// Ignore any other fields
			break;
		}
	}

	if (!ErrorText.IsEmpty())
	{
		const FString FormattedMsg = FString::Printf(TEXT("Web Remote Control deserialization error: %s"), *ErrorText);
		UE_LOGF(LogRemoteControl, Error, "%ls", *FormattedMsg);
		IRemoteControlModule::BroadcastError(FormattedMsg);

		if (OutErrorText)
		{
			*OutErrorText = MoveTemp(ErrorText);
		}
		return false;
	}

	return true;
}

bool WebRemoteControlInternalUtils::GetBatchWebSocketRequestStructDelimiters(TConstArrayView<uint8> InTCHARPayload, TArray<FBlockDelimiters>& OutStructParameters, FString* OutErrorText)
{
	typedef WIDECHAR PayloadCharType;
	FMemoryReaderView Reader(InTCHARPayload);
	TSharedRef<TJsonReader<PayloadCharType>> JsonReader = TJsonReader<PayloadCharType>::Create(&Reader);

	EJsonNotation Notation;

	FString ErrorText;
	// The payload should be an object
	JsonReader->ReadNext(Notation);
	if (Notation != EJsonNotation::ObjectStart)
	{
		ErrorText = TEXT("Expected json object.");
	}

	bool bHasEncounteredError = false;
	bool bIsInRequestsArray = false;
	bool bIsDoneRequestsArray = false;
	const TCHAR* const RequestsIdentifier = TEXT("Requests");

	// Mark the start/end of the param object in the payload
	while (!bHasEncounteredError && JsonReader->ReadNext(Notation) && !bIsDoneRequestsArray)
	{
		switch (Notation)
		{
		case EJsonNotation::ArrayStart:
			if (JsonReader->GetIdentifier() == RequestsIdentifier)
			{
				bIsInRequestsArray = true;
			}
			break;

		case EJsonNotation::ArrayEnd:
			if (JsonReader->GetIdentifier() == RequestsIdentifier)
			{
				bIsDoneRequestsArray = true;
			}
			break;

		case EJsonNotation::ObjectStart:
			if (bIsInRequestsArray && JsonReader->GetIdentifier() == TEXT("Parameters"))
			{
				FBlockDelimiters& Delimiters = OutStructParameters.Emplace_GetRef();
				Delimiters.BlockStart = Reader.Tell() - sizeof(PayloadCharType);
				if (JsonReader->SkipObject())
				{
					Delimiters.BlockEnd = Reader.Tell();
				}
				else
				{
					ErrorText = FString::Printf(TEXT("%s object improperly formatted."), *JsonReader->GetIdentifier());
				}
			}
			break;

		case EJsonNotation::Error:
			bHasEncounteredError = true;
			ErrorText = JsonReader->GetErrorMessage();
			break;

		default:
			// Ignore any other fields
			break;
		}
	}

	if (!ErrorText.IsEmpty())
	{
		const FString FormattedMsg = FString::Printf(TEXT("Web Remote Control deserialization error: %s"), *ErrorText);
		UE_LOGF(LogRemoteControl, Error, "%ls", *FormattedMsg);
		IRemoteControlModule::BroadcastError(FormattedMsg);
		
		if (OutErrorText)
		{
			*OutErrorText = MoveTemp(ErrorText);
		}
		return false;
	}

	return true;
}

bool WebRemoteControlInternalUtils::ValidateContentType(const FHttpServerRequest& InRequest, FString InContentType, const FHttpResultCallback& InCompleteCallback)
{
	FString ErrorText;
	if (!IsRequestContentType(InRequest, MoveTemp(InContentType), &ErrorText))
	{
		TUniquePtr<FHttpServerResponse> Response = CreateHttpResponse();
		CreateUTF8ErrorMessage(ErrorText, Response->Body);
		InCompleteCallback(MoveTemp(Response));
		return false;
	}
	return true;
}

bool WebRemoteControlInternalUtils::ValidateFunctionCall(const FRCCall& InRCCall, FString* OutErrorText)
{
	using namespace UE::RemoteControl;

	if (!InRCCall.IsValid())
	{
		return false;
	}

	const URemoteControlSettings* const Settings = GetDefault<URemoteControlSettings>();
	check(Settings);

	if (!Settings->bAllowAnyRemoteFunctionCall)
	{
		const FRCRemoteFunctionCallParams RCCallParameters = MakeRemoteFunctionCallParams(InRCCall.CallRef.Object.Get(), InRCCall.CallRef.Function.Get());

		const bool bIsAllowed = IsRemoteFunctionCallAllowed(RCCallParameters, Settings->AllowedRemoteFunctionCalls)
			|| IsRemoteFunctionCallAllowed(RCCallParameters, Settings->CustomAllowedRemoteFunctionCalls);

		if (!bIsAllowed)
		{
			if (OutErrorText)
			{
				*OutErrorText = FString::Printf(TEXT("Executing function '%s %s' is not allowed by remote control settings. (see 'Custom Allowed Remote Function Calls' or 'Allow Any Remote Function Call')")
					, *GetNameSafe(RCCallParameters.ObjectClass)
					, *RCCallParameters.FunctionName);
			}
			return false;
		}
	}

	UFunction* ExecuteControlCommandMethod = UKismetSystemLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, ExecuteConsoleCommand));
	
	if (InRCCall.CallRef.Function == ExecuteControlCommandMethod)
	{
		if (!Settings->bAllowConsoleCommandRemoteExecution)
		{
			if (OutErrorText)
			{
				*OutErrorText = TEXT("Executing console commands remotely is not enabled in the remote control settings.");
			}

			return false;
		}

		// Make sure python is not called through KismetSystemLibrary.
		if (!Settings->bEnableRemotePythonExecution)
		{
			if (const FProperty* Property = InRCCall.CallRef.Function->FindPropertyByName("Command"))
			{
				FString FullCommand;
				Property->GetValue_InContainer(InRCCall.ParamStruct.GetStructMemory(), &FullCommand);

				TArray<FString> SplitCommands;
				FullCommand.ParseIntoArray(SplitCommands, TEXT("|"));

				for (FString& Command : SplitCommands)
				{
					Command.TrimStartAndEndInline();

					// Mirror FPythonScriptPlugin::Exec_Runtime's use of FParse::Command to determine if it's a Python script.
					const TCHAR* Cmd = *Command;
					if (FParse::Command(&Cmd, TEXT("py")) || FParse::Command(&Cmd, TEXT("python")))
					{
						if (OutErrorText)
						{
							*OutErrorText = TEXT("Executing Python remotely is not enabled in the remote control settings.");
						}
						return false;
					}
				}
			}
			else
			{
				if (OutErrorText)
				{
					*OutErrorText = TEXT("Could not find the Command parameter on ExecuteConsoleCommand");
				}

				return false;
			}
		}
	}

	return true;
}

bool WebRemoteControlInternalUtils::ValidateObjectPropertyAccess(const FRCObjectReference& InObjectRef, FString* OutErrorText)
{
	using namespace UE::RemoteControl;

	const UObject* const Object = InObjectRef.Object.Get();
	if (!Object)
	{
		if (OutErrorText)
		{
			*OutErrorText = TEXT("Invalid object.");
		}
		return false;
	}

	if (!IsRemotePropertyAccessRestricted(Object))
	{
		return true;
	}

	const URemoteControlSettings* const Settings = GetDefault<URemoteControlSettings>();
	check(Settings);

	if (Settings->bAllowRemotePropertyAccessOnDefaultAndSettingsObjects)
	{
		return true;
	}

	FRCRemotePropertyAccessParams AccessParams;
	AccessParams.ObjectClass = Object->GetClass();
	AccessParams.bWriteAccess = InObjectRef.Access != ERCAccess::READ_ACCESS;
	if (InObjectRef.PropertyPathInfo.GetSegmentCount() > 0)
	{
		AccessParams.PropertyName = InObjectRef.PropertyPathInfo.GetFieldSegment(0).Name.ToString();
	}

	if (IsRemotePropertyAccessAllowed(AccessParams, Settings->AllowedRemotePropertyAccess)
		|| IsRemotePropertyAccessAllowed(AccessParams, Settings->CustomAllowedRemotePropertyAccess))
	{
		return true;
	}

	if (OutErrorText)
	{
		*OutErrorText = FString::Printf(TEXT("Accessing property '%s' of default, archetype or settings object '%s' is not allowed by remote control settings. Expose it through a Remote Control Preset instead. (see 'Custom Allowed Remote Property Access' or 'Allow Remote Property Access On Default And Settings Objects')")
			, *AccessParams.PropertyName
			, *Object->GetPathName());
	}
	return false;
}

bool WebRemoteControlInternalUtils::ValidateEditConditionPropertyAccess(const FRCObjectReference& InObjectRef, FString* OutErrorText)
{
#if WITH_EDITOR
	const FProperty* const Property = InObjectRef.Property.Get();
	if (!Property || InObjectRef.PropertyPathInfo.GetSegmentCount() == 0)
	{
		return true;
	}

	// Mirrors how FRemoteControlProperty::EnableEditCondition finds the edit condition: a sibling of the exposed property.
	const FString& EditConditionPropertyName = Property->GetMetaData(TEXT("EditCondition"));
	if (EditConditionPropertyName.IsEmpty())
	{
		return true;
	}

	FRCObjectReference EditConditionRef = InObjectRef;
	EditConditionRef.Access = ERCAccess::WRITE_ACCESS;
	EditConditionRef.PropertyPathInfo.Segments.Pop();
	EditConditionRef.PropertyPathInfo.Segments.Emplace(EditConditionPropertyName);

	FString AccessErrorText;
	if (!ValidateObjectPropertyAccess(EditConditionRef, &AccessErrorText))
	{
		if (OutErrorText)
		{
			*OutErrorText = FString::Printf(TEXT("Exposing '%s' with its edit condition enabled also writes '%s'. %s Expose it with 'EnableEditCondition' set to false, or allow '%s' as well.")
				, *Property->GetName()
				, *EditConditionPropertyName
				, *AccessErrorText
				, *EditConditionPropertyName);
		}
		return false;
	}
#endif
	return true;
}

namespace UE::WebRemoteControl::Private
{
	/** Extract the host of an origin ("scheme://host[:port]"), lower-cased and without IPv6 brackets. Returns an empty string if it can't be parsed. */
	FString GetOriginHost(const FString& InOrigin)
	{
		const int32 SchemeEnd = InOrigin.Find(TEXT("://"), ESearchCase::CaseSensitive);
		if (SchemeEnd == INDEX_NONE)
		{
			return FString();
		}

		FString HostAndPort = InOrigin.Mid(SchemeEnd + 3);
		int32 PathStart = INDEX_NONE;
		if (HostAndPort.FindChar(TEXT('/'), PathStart))
		{
			HostAndPort.LeftInline(PathStart);
		}

		// Userinfo is not valid in an Origin header, refuse it rather than trying to interpret it.
		if (HostAndPort.Contains(TEXT("@")))
		{
			return FString();
		}

		FString Host;
		if (HostAndPort.StartsWith(TEXT("[")))
		{
			int32 BracketEnd = INDEX_NONE;
			if (!HostAndPort.FindChar(TEXT(']'), BracketEnd))
			{
				return FString();
			}
			Host = HostAndPort.Mid(1, BracketEnd - 1);
		}
		else
		{
			int32 PortStart = INDEX_NONE;
			Host = HostAndPort.FindChar(TEXT(':'), PortStart) ? HostAndPort.Left(PortStart) : HostAndPort;
		}

		return Host.ToLower();
	}

	/**
	 * Convert the hexadecimal tail of an IPv4-mapped IPv6 address (eg. "7f00:1") to dotted-quad IPv4 (eg. "127.0.0.1").
	 * Browsers serialize "[::ffff:127.0.0.1]" origin hosts as "[::ffff:7f00:1]".
	 */
	bool TryConvertMappedIPv4HexTail(const FString& InTail, FString& OutDottedQuad)
	{
		FString HighGroup;
		FString LowGroup;
		if (!InTail.Split(TEXT(":"), &HighGroup, &LowGroup))
		{
			return false;
		}

		for (const FString* Group : { &HighGroup, &LowGroup })
		{
			if (Group->IsEmpty() || Group->Len() > 4)
			{
				return false;
			}

			for (const TCHAR Character : *Group)
			{
				if (!FChar::IsHexDigit(Character))
				{
					return false;
				}
			}
		}

		const uint32 HighValue = FParse::HexNumber(*HighGroup);
		const uint32 LowValue = FParse::HexNumber(*LowGroup);
		OutDottedQuad = FString::Printf(TEXT("%u.%u.%u.%u"), (HighValue >> 8) & 0xFF, HighValue & 0xFF, (LowValue >> 8) & 0xFF, LowValue & 0xFF);
		return true;
	}

	/** Lower-case an IP string and unwrap IPv4-mapped IPv6 addresses so addresses can be compared textually. */
	FString NormalizeIPString(FString InAddress)
	{
		// Drop any IPv6 zone id (eg. "fe80::1%eth0").
		int32 ZoneStart = INDEX_NONE;
		if (InAddress.FindChar(TEXT('%'), ZoneStart))
		{
			InAddress.LeftInline(ZoneStart);
		}
		InAddress.ToLowerInline();
		if (InAddress.RemoveFromStart(TEXT("::ffff:")))
		{
			FString DottedQuad;
			if (TryConvertMappedIPv4HexTail(InAddress, DottedQuad))
			{
				InAddress = MoveTemp(DottedQuad);
			}
		}
		return InAddress;
	}

#if PLATFORM_WINDOWS
	/**
	 * Whether an IP literal is assigned to one of this machine's network interfaces, tested by binding a socket to it (the OS refuses addresses it doesn't own).
	 * Needed on Windows because GetLocalAdapterAddresses only reports Ethernet and Wi-Fi adapters, which leaves out eg. VPN and link-local addresses.
	 * Other platforms report every interface, and Linux can be configured to allow binding non-local addresses, so this is Windows only.
	 */
	bool IsAddressAssignedToThisMachine(ISocketSubsystem& InSocketSubsystem, const FString& InIPAddress)
	{
		// GetAddressFromString only parses numeric addresses, it never resolves names.
		const TSharedPtr<FInternetAddr> Address = InSocketSubsystem.GetAddressFromString(InIPAddress);
		if (!Address.IsValid())
		{
			return false;
		}

		// Binding the unspecified address always succeeds; it never identifies a page served by this machine.
		bool bIsUnspecified = true;
		for (const uint8 Byte : Address->GetRawIp())
		{
			if (Byte != 0)
			{
				bIsUnspecified = false;
				break;
			}
		}
		if (bIsUnspecified)
		{
			return false;
		}

		Address->SetPort(0);
		FSocket* const Socket = InSocketSubsystem.CreateSocket(NAME_DGram, TEXT("RemoteControlOriginCheck"), Address->GetProtocolType());
		if (!Socket)
		{
			return false;
		}

		const bool bBound = Socket->Bind(*Address);
		InSocketSubsystem.DestroySocket(Socket);
		return bBound;
	}
#endif

	/** Strictly parse a canonical dotted-quad IPv4 literal (browsers canonicalize origin hosts). Rejects hostnames such as "127.0.0.evil". */
	bool TryParseStrictIPv4(const FString& InHost, uint8& OutFirstOctet)
	{
		TArray<FString> Tokens;
		if (InHost.ParseIntoArray(Tokens, TEXT("."), /*bCullEmpty*/false) != 4)
		{
			return false;
		}

		for (int32 TokenIndex = 0; TokenIndex < Tokens.Num(); ++TokenIndex)
		{
			const FString& Token = Tokens[TokenIndex];
			if (Token.IsEmpty() || Token.Len() > 3)
			{
				return false;
			}

			for (const TCHAR Character : Token)
			{
				if (!FChar::IsDigit(Character))
				{
					return false;
				}
			}

			const int32 Value = FCString::Atoi(*Token);
			if (Value > MAX_uint8)
			{
				return false;
			}

			if (TokenIndex == 0)
			{
				OutFirstOctet = static_cast<uint8>(Value);
			}
		}

		return true;
	}

	/** Whether an origin host is a name rather than an IPv4 or IPv6 literal. */
	bool IsHostNameOriginHost(const FString& InHost)
	{
		uint8 FirstOctet = 0;
		return !InHost.IsEmpty() && !InHost.Contains(TEXT(":")) && !TryParseStrictIPv4(InHost, FirstOctet);
	}

	/**
	 * Whether an origin host name is exactly this machine's own name (case-insensitive).
	 * DNS rebinding can't produce such an origin: a rebound page keeps the attacker's host name in its origin.
	 * This does trust the browser's name resolution: an attacker who answers this machine's name on the browser's network (eg. LLMNR/mDNS
	 * spoofing on the network of a laptop connected over VPN) can serve a page with this origin.
	 * Other names (DNS aliases, fully qualified names) aren't derived, eg. by suffix matching, since "<name>.attacker.example" can be rebound.
	 */
	bool IsThisMachineHostName(ISocketSubsystem* InSocketSubsystem, const FString& InHost)
	{
		if (InHost.IsEmpty())
		{
			return false;
		}

		if (InHost.Equals(FPlatformProcess::ComputerName(), ESearchCase::IgnoreCase))
		{
			return true;
		}

		FString HostName;
		return InSocketSubsystem && InSocketSubsystem->GetHostName(HostName) && !HostName.IsEmpty() && InHost.Equals(HostName, ESearchCase::IgnoreCase);
	}

	/**
	 * Whether an origin host is this machine: localhost, a loopback IP, one of the local adapter IPs or this machine's own host name.
	 * Any other host name is refused since it could be rebound by DNS to this machine.
	 */
	bool IsLocalOriginHost(const FString& InHost)
	{
		if (InHost.IsEmpty())
		{
			return false;
		}

		FString Host = NormalizeIPString(InHost);
		// A trailing dot only marks the name as fully qualified ("localhost." is "localhost").
		Host.RemoveFromEnd(TEXT("."));
		if (Host == TEXT("localhost") || Host == TEXT("::1"))
		{
			return true;
		}

		uint8 FirstOctet = 0;
		const bool bIsIPv4 = TryParseStrictIPv4(Host, FirstOctet);
		if (bIsIPv4 && FirstOctet == 127)
		{
			return true;
		}

		ISocketSubsystem* const SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

		if (!bIsIPv4 && !Host.Contains(TEXT(":")))
		{
			return IsThisMachineHostName(SocketSubsystem, Host);
		}

		if (!SocketSubsystem)
		{
			return false;
		}

		TArray<TSharedPtr<FInternetAddr>> LocalAddresses;
		if (SocketSubsystem->GetLocalAdapterAddresses(LocalAddresses))
		{
			constexpr bool bAppendPort = false;
			for (const TSharedPtr<FInternetAddr>& LocalAddress : LocalAddresses)
			{
				if (LocalAddress.IsValid() && NormalizeIPString(LocalAddress->ToString(bAppendPort)) == Host)
				{
					return true;
				}
			}
		}

#if PLATFORM_WINDOWS
		return IsAddressAssignedToThisMachine(*SocketSubsystem, Host);
#else
		return false;
#endif
	}

	FString SimplifyOriginAddress(FString Address)
	{
		Address.RemoveFromStart(TEXT("https://www."));
		Address.RemoveFromStart(TEXT("http://www."));
		Address.RemoveFromStart(TEXT("https://"));
		Address.RemoveFromStart(TEXT("http://"));
		Address.RemoveFromEnd(TEXT("/"));
		return Address;
	}
}

bool WebRemoteControlInternalUtils::IsOriginAllowed(const FString& InOrigin, FString* OutErrorText)
{
	using namespace UE::WebRemoteControl::Private;

	// Most non-browser clients don't send an Origin header. Some (eg. libwebsockets, used by the engine's WebSockets module) send the server
	// address they connected to as "http://<address>", which passes when that address is this machine's IP or computer name.
	// Refusing an empty Origin would break every native client, so this check only covers browsers talking to these servers directly. A client
	// that relays browser traffic without forwarding its Origin must apply its own origin policy; the Remote Control Web Interface server
	// (RemoteControlWebInterface/WebApp/Server) is such a relay and currently accepts any origin.
	if (InOrigin.IsEmpty())
	{
		return true;
	}

	const URemoteControlSettings* const Settings = GetDefault<URemoteControlSettings>();
	check(Settings);

	const FString OriginHost = GetOriginHost(InOrigin);

	// An explicitly configured allowed origin takes precedence. Pages served by this machine stay allowed so that allowing an extra origin
	// doesn't break the Web App opened locally.
	if (Settings->bRestrictServerAccess && Settings->AllowedOrigin != TEXT("*"))
	{
		const FWildcardString SimplifiedAllowedOrigin = SimplifyOriginAddress(Settings->AllowedOrigin);
		if (SimplifiedAllowedOrigin.IsMatch(SimplifyOriginAddress(InOrigin)) || IsLocalOriginHost(OriginHost))
		{
			return true;
		}

		if (OutErrorText)
		{
			*OutErrorText = FString::Printf(TEXT("Client origin %s does not respect the allowed origin set in Remote Control Settings (Security > 'Allowed Origin': '%s'). Update 'Allowed Origin' to allow it; the port must match and wildcards are supported (eg. *.yourdomain.com:30000)."), *InOrigin, *Settings->AllowedOrigin);
		}
		return false;
	}

	if (Settings->bAllowBrowserRequestsFromAnyOrigin || IsLocalOriginHost(OriginHost))
	{
		return true;
	}

	if (OutErrorText)
	{
		const FString HostNameHint = IsHostNameOriginHost(OriginHost)
			? FString::Printf(TEXT(" '%s' is not this machine's IP address or exact computer name; opening the page through this machine's IP address works without changing settings."), *OriginHost)
			: FString();
		*OutErrorText = FString::Printf(TEXT("Client origin %s is not allowed. Browser requests are only accepted from this machine by default.%s To allow this origin, in Remote Control Settings (Security) either set 'Allowed Origin' to %s (requires 'Restrict Server Access', which also enforces passphrases and the IP allowlist for remote clients), or enable 'Allow Browser Requests From Any Origin' (lets any web page reach the remote control servers)."), *InOrigin, *HostNameHint, *InOrigin);
	}
	return false;
}

void WebRemoteControlInternalUtils::AddContentTypeHeaders(FHttpServerResponse* InOutResponse, FString InContentType)
{
	InOutResponse->Headers.Add(TEXT("content-type"), { MoveTemp(InContentType) });
}

void WebRemoteControlInternalUtils::AddWrappedRequestHeader(FHttpServerRequest& Request)
{
	Request.Headers.Add(WrappedRequestHeader, {});
}

bool WebRemoteControlInternalUtils::IsWrappedRequest(const FHttpServerRequest& Request)
{
	return Request.Headers.Contains(WrappedRequestHeader);
}

void WebRemoteControlInternalUtils::AddCORSHeaders(FHttpServerResponse* InOutResponse)
{
	check(InOutResponse != nullptr);
	if (GetDefault<URemoteControlSettings>()->bRestrictServerAccess)
	{
		InOutResponse->Headers.Add(TEXT("Access-Control-Allow-Origin"), { GetDefault<URemoteControlSettings>()->AllowedOrigin });
	}
	else
	{
		InOutResponse->Headers.Add(TEXT("Access-Control-Allow-Origin"), { TEXT("*") });
	}
	
	InOutResponse->Headers.Add(TEXT("Access-Control-Allow-Methods"), { TEXT("PUT, POST, GET, OPTIONS") });
	InOutResponse->Headers.Add(TEXT("Access-Control-Allow-Headers"), { TEXT("Origin, X-Requested-With, Content-Type, Accept") });
	InOutResponse->Headers.Add(TEXT("Access-Control-Max-Age"), { TEXT("600") });
}

bool WebRemoteControlInternalUtils::IsRequestContentType(const FHttpServerRequest& InRequest, const FString& InContentType, FString* OutErrorText)
{
	if (const TArray<FString>* ContentTypeHeaders = InRequest.Headers.Find(TEXT("Content-Type")))
	{
		if (ContentTypeHeaders->Num() > 0)
		{
			return (*ContentTypeHeaders)[0].StartsWith(InContentType);
		}
	}

	const FString ErrorText = FString::Printf(TEXT("Request content type must be %s"), *InContentType);
	IRemoteControlModule::Get().BroadcastError(ErrorText);

	if (OutErrorText)
	{
		*OutErrorText = ErrorText;
	}
	
	return false;
}

bool WebRemoteControlInternalUtils::CheckPassphrase(const FString& HashedPassphrase)
{
	bool bOutResult = !(GetDefault<URemoteControlSettings>()->bEnforcePassphraseForRemoteClients) || !(GetDefault<URemoteControlSettings>()->bRestrictServerAccess);

	if (bOutResult)
	{
		return true;
	}

	TArray<FString> HashedPassphrases = GetDefault<URemoteControlSettings>()->GetHashedPassphrases();
	if (HashedPassphrases.IsEmpty())
	{
		return true;
	}

	for (const FString& InPassphrase : HashedPassphrases)
	{
		bOutResult = bOutResult || InPassphrase == HashedPassphrase;

		if (bOutResult)
		{
			break;
		}
	}

	return bOutResult;
}
