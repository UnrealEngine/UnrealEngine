// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EOSVoiceChat.h"
#include "EOSShared.h"
#include "Logging/LogMacros.h"

#if WITH_EOSVOICECHAT

DECLARE_LOG_CATEGORY_EXTERN(LogEOSVoiceChat, Log, All);

#define EOSVOICECHATUSER_LOGF(EOSVoiceChatLogLevel, EOSVoiceChatFormatStr, ...) \
{ \
	UE_LOGF(LogEOSVoiceChat, EOSVoiceChatLogLevel, "[%p] " EOSVoiceChatFormatStr, (void*)this, ##__VA_ARGS__); \
}

#define EOSVOICECHATUSER_LOG(EOSVoiceChatLogLevel, EOSVoiceChatFormatStr, ...) UE_DEPRECATED_MACRO(6.0, "EOSVOICECHATUSER_LOG has been deprecated, please use EOSVOICECHATUSER_LOGF instead.") \
{ \
	UE_LOG(LogEOSVoiceChat, EOSVoiceChatLogLevel, TEXT("[%p] ") EOSVoiceChatFormatStr, (void*)this, ##__VA_ARGS__); \
}

#define EOSVOICECHATUSER_CLOGF(Condition, EOSVoiceChatLogLevel, EOSVoiceChatFormatStr, ...) \
{ \
	UE_CLOGF(Condition, LogEOSVoiceChat, EOSVoiceChatLogLevel, "[%p] " EOSVoiceChatFormatStr, (void*)this, ##__VA_ARGS__); \
}

#define EOSVOICECHATUSER_CLOG(Condition, EOSVoiceChatLogLevel, EOSVoiceChatFormatStr, ...) UE_DEPRECATED_MACRO(6.0, "EOSVOICECHATUSER_CLOG has been deprecated, please use EOSVOICECHATUSER_CLOGF instead.") \
{ \
	UE_CLOG(Condition, LogEOSVoiceChat, EOSVoiceChatLogLevel, TEXT("[%p] ") EOSVoiceChatFormatStr, (void*)this, ##__VA_ARGS__); \
}

#endif // WITH_EOSVOICECHAT
