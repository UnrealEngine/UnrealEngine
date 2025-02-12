// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/AnsiString.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "IO/Http/Client.h"
#include "IO/IoBuffer.h"
#include "IO/IoOffsetLength.h"
#include "IO/IoStatus.h"
#include "IO/OnDemandHostGroup.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

namespace UE::IoStore
{

FIoStatus LoadDefaultHttpCertificates(bool& bWasLoaded); 

enum class EHttpRedirects
{
	/** Redirects will be rejected and handled as failed requests. */
	Disabled,
	/** Follow redirects automatically. */
	Follow
};

struct FMultiEndpointHttpClientConfig
{
	int32				MaxConnectionCount = 4;
	int32				ReceiveBufferSize = -1;
	uint32				MaxRetryCount = 0;
	int32				TimeoutMs = 0;
	EHttpRedirects		Redirects = EHttpRedirects::Follow;
	bool				bEnableThreadSafetyChecks = false;
	bool				bAllowChunkedTransfer = true;

#if !NO_LOGGING
	/** When not set (the default) this will disable logging, it is up to the system creating the client to assign a LogCategory */
	FLogCategoryName	LogCategoryName;
	ELogVerbosity::Type	LogVerbosity = ELogVerbosity::Log;
#endif //!NO_LOGGING
};

struct FMultiEndpointHttpClientResponse
{
	const bool	IsOk() const { return StatusCode > 199 && StatusCode < 299; }

	FIoBuffer	Body;
	FString		Reason;
	uint64		DurationMilliseconds = 0;
	uint32		StatusCode = 0;
	uint32		RetryCount = 0;
	int32		HostIndex = INDEX_NONE;
};

/**
 * Todo - More documentation on the client behavior.
 * 
 * Retry policy:
 * If a request fails then the client will retry it up to FMultiEndpointHttpClientConfig::MaxRetryCount
 * times. The first retry attempt will use the primary host with each subsequent attempt cycling to the
 * next host in the FOnDemandHostGroup. If the end of the group is reached with retries remaining then
 * the cycle will begin again at the start of the group.
 * @see FOnDemandHostGroup for more info on how the host cycling works.
 */
class FMultiEndpointHttpClient
{
public:
	UE_NONCOPYABLE(FMultiEndpointHttpClient);

	using FOnHttpResponse = TFunction<void(FMultiEndpointHttpClientResponse&&)>;

	[[nodiscard]] static TUniquePtr<FMultiEndpointHttpClient> Create(const FMultiEndpointHttpClientConfig& Config);

	/** Blocking method */
	[[nodiscard]] static TIoStatusOr<FMultiEndpointHttpClientResponse> Get(FAnsiStringView Url, const FMultiEndpointHttpClientConfig& Config);

	void Get(const FOnDemandHostGroup& HostGroup, FAnsiStringView RelativeUrl, FOnHttpResponse&& OnResponse);
	void Get(const FOnDemandHostGroup& HostGroup, FAnsiStringView RelativeUrl, const FIoOffsetAndLength& ChunkRange, FOnHttpResponse&& OnResponse);

	bool Tick(int32 WaitTimeMs, uint32 MaxKiBPerSecond);
	bool Tick() { return Tick(-1, 0); }

	void UpdateConnections();

private:
	using FHttpConnectionPools = TArray<TUniquePtr<HTTP::FConnectionPool>, TInlineAllocator<4>>;

	struct FConnection
	{
		FOnDemandHostGroup		HostGroup;
		FHttpConnectionPools	Pools;
		int32					CurrentHost = INDEX_NONE;
	};

	struct FRequest
	{
		FOnHttpResponse		OnResponse;
		FAnsiString			RelativeUrl;
		FIoOffsetAndLength	Range;
		FConnection&		Connection;
		FIoBuffer			Body;
		uint64				StartTime = 0;
		uint32				RetryCount = 0;
		uint32				StatusCode = 0;
		int32				Host = INDEX_NONE;
	};

										FMultiEndpointHttpClient(const FMultiEndpointHttpClientConfig& Config);
	void								IssueRequest(FRequest&& Request);
	void								RetryRequest(FRequest&& Request);

	TUniquePtr<HTTP::FConnectionPool>	CreateConnection(FAnsiStringView HostUrl) const;
	FConnection&						GetConnection(const FOnDemandHostGroup& HostGroup);
	FConnection*						FindConnection(const FOnDemandHostGroup& HostGroup);

	void								Log(const FRequest& Request) const;

	FMultiEndpointHttpClientConfig		Config;
	TArray<TUniquePtr<FConnection>>		Connections;
	HTTP::FEventLoop					EventLoop;
	TArray<FRequest>					Retries;

#if UE_HTTPCLIENT_THREADSAFE_CHECKS
	uint32							OwningThread = 0;
#endif //UE_HTTPCLIENT_THREADSAFE_CHECKS
};

} // namespace UE::IoStore
