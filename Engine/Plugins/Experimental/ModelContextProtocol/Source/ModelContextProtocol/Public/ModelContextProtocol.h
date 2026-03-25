// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

struct IModelContextProtocolResourceProvider;
struct IModelContextProtocolTool;

#define UE_API MODELCONTEXTPROTOCOL_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogModelContextProtocol, Log, All);

namespace UE::ModelContextProtocol
{
	static constexpr const TCHAR* JsonRpcVersion = TEXT("2.0");

	/** The latest protocol version supported by this server. */
	static constexpr const TCHAR* ProtocolVersion = TEXT("2025-11-25");

	/** All protocol versions this server supports, ordered newest-first. */
	inline const TArray<FString>& GetSupportedProtocolVersions()
	{
		static const TArray<FString> Versions = {
			TEXT("2025-11-25"),
			TEXT("2025-06-18"),
			TEXT("2024-11-05"),
		};
		return Versions;
	}

	/** Returns the negotiated protocol version: the client's version if supported, otherwise the server's latest. */
	inline FString NegotiateProtocolVersion(const FString& ClientRequestedVersion)
	{
		for (const FString& Version : GetSupportedProtocolVersions())
		{
			if (Version == ClientRequestedVersion)
			{
				return ClientRequestedVersion;
			}
		}
		return ProtocolVersion;
	}

	static constexpr const TCHAR* PODWrapperResultPropertyName = TEXT("result");

	static constexpr const TCHAR* ContentTypeEventStream = TEXT("text/event-stream");

	// CVars
	extern bool bWrapPODResultsInObject; 
	extern bool bAudioResultOggFormat;
	extern float ProgressIntervalSeconds;
	UE_API extern int32 PaginationPageSize;
}

#undef UE_API
