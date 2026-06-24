// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/EnumAsByte.h"
#include "Delegates/DelegateCombinations.h"
#include "LocalizableMessage.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/DateTime.h"

#include "ScriptDiagnosticMessage.generated.h"

#define UE_API UNREALENGINEEXPERIMENTAL_API

UENUM()
namespace EScriptDiagnosticMessageType
{
	enum Type : int
	{
		Debug = 0,
		Verbose = 1,
		Normal = 2,
		Warning = 3,
		Error = 4,
	};
}

struct FScriptDiagnosticMessage;
struct FScriptScreenLogMessageWithLocalization;

DECLARE_MULTICAST_DELEGATE_OneParam(FScriptDiagnosticMessageDelegate, const FScriptDiagnosticMessage& /* Message */);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnVerseRuntimeMessageDelegate, const FText& /* LogMessage */);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnUnrecoverableErrorMessageDelegate, const FOnUnrecoverableErrorMessage& /* Message */);
DECLARE_MULTICAST_DELEGATE_OneParam(FScriptScreenLogMessageDelegate, const FScriptScreenLogMessage& /* Message */);
DECLARE_MULTICAST_DELEGATE_OneParam(FScriptScreenLogMessageWithLocalizationDelegate, const FScriptScreenLogMessageWithLocalization& /* Message */);

USTRUCT()
struct FScriptDiagnosticSourceLocation
{
	GENERATED_BODY()

	FScriptDiagnosticSourceLocation()
		: FilePath()
		, RowSpan(FIntPoint::ZeroValue)
		, ColSpan(FIntPoint::ZeroValue)
	{}

	FScriptDiagnosticSourceLocation(FString const& InFilePath, FIntPoint InRowSpan, FIntPoint InColSpan)
		: FilePath(InFilePath)
		, RowSpan(InRowSpan)
		, ColSpan(InColSpan)
	{}

	UPROPERTY()
	FString FilePath;

	UPROPERTY()
	FIntPoint RowSpan;

	UPROPERTY()
	FIntPoint ColSpan;

	UNREALENGINEEXPERIMENTAL_API FString ToString() const;
};

USTRUCT()
struct FOnVerseRuntimeErrorMessage
{
	GENERATED_BODY()

	FOnVerseRuntimeErrorMessage() : Timestamp(0), MessageStr() {}
	FOnVerseRuntimeErrorMessage(const FText& InMessage, const FDateTime InTimestamp = FDateTime::UtcNow()) : Timestamp(InTimestamp), MessageStr(InMessage) {}

	UPROPERTY()
	FDateTime Timestamp;

	UPROPERTY()
	FText MessageStr;

	static UE_API FOnVerseRuntimeMessageDelegate MessageDelegate;
};

USTRUCT()
struct FOnVerseRuntimeWarningMessage
{
	GENERATED_BODY()

	FOnVerseRuntimeWarningMessage() : Timestamp(0), MessageStr() {}
	FOnVerseRuntimeWarningMessage(const FText& InMessage, const FDateTime InTimestamp = FDateTime::UtcNow()) : Timestamp(InTimestamp), MessageStr(InMessage) {}

	UPROPERTY()
	FDateTime Timestamp;

	UPROPERTY()
	FText MessageStr;

	static UE_API FOnVerseRuntimeMessageDelegate MessageDelegate;
};

USTRUCT()
struct FOnUnrecoverableErrorMessage
{
	GENERATED_BODY()

	FOnUnrecoverableErrorMessage() : Timestamp(0), TitleStr(), MessageStr() {}
	FOnUnrecoverableErrorMessage(const FText& InTitle, const FText& InMessage, const FDateTime InTimestamp = FDateTime::UtcNow()) : Timestamp(InTimestamp), TitleStr(InTitle), MessageStr(InMessage) {}

	UPROPERTY()
	FDateTime Timestamp;

	UPROPERTY()
	FText TitleStr;

	UPROPERTY()
	FText MessageStr;

	static UE_API FOnUnrecoverableErrorMessageDelegate MessageDelegate;
};

// Temporary struct used to carry diagnostics messages between the server and the editor
USTRUCT() struct FScriptDiagnosticMessage
{
	GENERATED_BODY()

	FScriptDiagnosticMessage()
		: MessageType(EScriptDiagnosticMessageType::Type::Normal)
		, Timestamp(0)
		, Channel()
		, MessageStr()
		, SourceLocation()
	{}

	FScriptDiagnosticMessage(EScriptDiagnosticMessageType::Type InMessageType, FString const& InChannel, FText const& InMessage, FScriptDiagnosticSourceLocation InSourceLocation = FScriptDiagnosticSourceLocation(), FDateTime InTimestamp = FDateTime::UtcNow())
		: MessageType(InMessageType)
		, Timestamp(InTimestamp)
		, Channel(InChannel)
		, MessageStr(InMessage)
		, SourceLocation(InSourceLocation)
	{}

	UE_API TSharedRef<FTokenizedMessage> ToTokenizedMessage();

	UPROPERTY()
	TEnumAsByte<EScriptDiagnosticMessageType::Type> MessageType;

	UPROPERTY()
	FDateTime Timestamp;

	UPROPERTY()
	FString Channel;

	UPROPERTY()
	FText MessageStr;

	UPROPERTY()
	FScriptDiagnosticSourceLocation SourceLocation;

	static UE_API FScriptDiagnosticMessageDelegate MessageDelegate;
};

USTRUCT()
struct FScriptScreenLogMessage : public FScriptDiagnosticMessage
{
	GENERATED_BODY()

	FScriptScreenLogMessage()
		: FScriptDiagnosticMessage()
	{}

	FScriptScreenLogMessage(EScriptDiagnosticMessageType::Type InMessageType, FString const& InChannel, FText const& InMessage, FScriptDiagnosticSourceLocation InSourceLocation = FScriptDiagnosticSourceLocation(), float InDisplayDuration = 5.0f, FColor InScreenColor = FColor::White, FDateTime InTimestamp = FDateTime::UtcNow())
		: FScriptDiagnosticMessage(InMessageType, InChannel, InMessage, InSourceLocation, InTimestamp)
		, ScreenColor(InScreenColor)
		, DisplayDuration(InDisplayDuration)
	{}

	UPROPERTY()
	FColor ScreenColor = FColor::White;

	UPROPERTY()
	float DisplayDuration = 5.0f;

	static UE_API FScriptScreenLogMessageDelegate MessageDelegate;
};

USTRUCT()
struct FScriptScreenLogMessageWithLocalization
{
	GENERATED_BODY()

	FScriptScreenLogMessageWithLocalization()
	{}

	FScriptScreenLogMessageWithLocalization(FLocalizableMessage const& InMessage, FScriptDiagnosticSourceLocation InSourceLocation = FScriptDiagnosticSourceLocation(), float InDisplayDuration = 5.0f, FColor InScreenColor = FColor::White, FDateTime InTimestamp = FDateTime::UtcNow())
		: Timestamp(InTimestamp)
		, Message(InMessage)
		, ScreenColor(InScreenColor)
		, DisplayDuration(InDisplayDuration)
	{}

	UPROPERTY()
	FDateTime Timestamp;

	UPROPERTY()
	FLocalizableMessage Message;

	UPROPERTY()
	FString Prefix;

	UPROPERTY()
	FColor ScreenColor = FColor::White;

	UPROPERTY()
	float DisplayDuration = 5.0f;

	static UE_API FScriptScreenLogMessageWithLocalizationDelegate MessageDelegate;
};

#undef UE_API
