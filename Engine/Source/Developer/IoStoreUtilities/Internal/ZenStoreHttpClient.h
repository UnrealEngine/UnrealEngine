// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/AnsiString.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Experimental/ZenServerInterface.h"
#include "HAL/CriticalSection.h"
#include "HAL/Platform.h"
#include "IO/IoDispatcher.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FCbPackage;
class FCbObject;

namespace UE {
namespace Zen {
	struct FZenHttpRequestPool;
	class FZenHttpRequest;
	enum class EContentType;

	namespace Internal {
		struct FZenHttpClientState;
	}
}

/**
 * HTTP protocol implementation of Zen Store client interface
 */
class IOSTOREUTILITIES_API FZenStoreHttpClient
{
public:
	FZenStoreHttpClient();
	FZenStoreHttpClient(FStringView HostName, uint16 Port);
	FZenStoreHttpClient(UE::Zen::FServiceSettings&& InSettings);
	~FZenStoreHttpClient();

	bool TryCreateProject(FStringView InProjectId, FStringView InParentProjectId, FStringView InOplogId, FStringView ServerRoot, 
					FStringView EngineRoot, FStringView ProjectRoot,
					FStringView ProjectFilePath);
	bool TryCreateOplog(FStringView InProjectId, FStringView InOplogId, FStringView InOplogLifetimeMarkerPath);
	bool TryDeleteOplog(FStringView InProjectId, FStringView InOplogId);

	void InitializeReadOnly(FStringView InProjectId, FStringView InOplogId);

	bool IsConnected() const;

	void StartBuildPass();
	TIoStatusOr<uint64> EndBuildPass(FCbPackage OpEntry);

	TIoStatusOr<uint64> AppendOp(FCbPackage OpEntry);

	TIoStatusOr<uint64> GetChunkSize(const FIoChunkId& Id);
	TIoStatusOr<FIoBuffer> ReadChunk(const FIoChunkId& Id, uint64 Offset = 0, uint64 Size = ~0ull);
	TIoStatusOr<FIoBuffer> ReadChunk(const FIoHash& RawHash, uint64 Offset = 0, uint64 Size = ~0ull);
	// TODO: Expand API to add partial chunk requests and ModTag field
	UE_INTERNAL void ReadChunks(TConstArrayView<FIoChunkId> Ids, TUniqueFunction<void(const FIoChunkId& Id, TIoStatusOr<FIoBuffer> Result)>&& ChunkCallback);
	UE_INTERNAL void ReadChunks(TConstArrayView<FIoHash> RawHashes, TUniqueFunction<void(const FIoHash& RawHash, TIoStatusOr<FIoBuffer> Result)>&& ChunkCallback);
	UE_INTERNAL void ReadChunksAsync(TConstArrayView<FIoChunkId> Ids, TUniqueFunction<void(const FIoChunkId& Id, TIoStatusOr<FIoBuffer> Result)>&& ChunkCallback);
	UE_INTERNAL void ReadChunksAsync(TConstArrayView<FIoHash> RawHashes, TUniqueFunction<void(const FIoHash& RawHash, TIoStatusOr<FIoBuffer> Result)>&& ChunkCallback);

	UE_DEPRECATED(5.6, "Use ReadChunk(FIoHash) instead")
	TIoStatusOr<FIoBuffer> ReadOpLogAttachment(FStringView Id);

#if UE_WITH_ZEN
	const TCHAR* GetHostName() const { return ZenService.GetInstance().GetHostName(); }
	uint16 GetPort() const { return ZenService.GetInstance().GetPort(); }
	const UE::Zen::FZenServiceInstance& GetZenServiceInstance() const { return ZenService.GetInstance(); }
	UE::Zen::FZenServiceInstance& GetZenServiceInstance() { return ZenService.GetInstance(); }
#else // Default to localhost:8558 for platforms where Zen wouldn't be supported yet
	const TCHAR* GetHostName() const { return TEXT("localhost"); }
	uint16 GetPort() const { return 8558; }
#endif

	TFuture<TIoStatusOr<FCbObject>> GetProjectInfo();
	TFuture<TIoStatusOr<FCbObject>> GetOplog(bool bTrimByReferencedset = true);
	TFuture<TIoStatusOr<FCbObject>> GetFiles();
	TFuture<TIoStatusOr<FCbObject>> GetChunkInfos();

	static const UTF8CHAR* FindOrAddAttachmentId(FUtf8StringView AttachmentText);
	static const UTF8CHAR* FindAttachmentId(FUtf8StringView AttachmentText);

private:
	TIoStatusOr<FIoBuffer> ReadOpLogUri(FStringBuilderBase& ChunkUri, uint64 Offset = 0, uint64 Size = ~0ull);
	bool Download(Zen::FZenHttpRequest& Request, FStringView Uri, TArray64<uint8>* Buffer, Zen::EContentType AcceptType);
	bool Post(Zen::FZenHttpRequest& Request, FStringView Uri, FCbObjectView Obj);
	bool Post(Zen::FZenHttpRequest& Request, FStringView Uri, FMemoryView Payload);
	void Rpc(FAnsiStringView Uri, FCbObject RpcRequestObject, FCbPackage& OutResponse);
	void RpcAsync(FAnsiStringView Uri, FCbObject RpcRequestObject, TUniqueFunction<void(const FCbPackage& Response)>&& ResponseCallback);
	bool Delete(Zen::FZenHttpRequest& Request, FStringView Uri);
	bool ShouldRecoverAndRetry(Zen::FZenHttpRequest& Request);

	template<bool bAsync, typename T>
	void ReadChunks_Internal(TConstArrayView<T> Requests, TUniqueFunction<void(const T& Id, TIoStatusOr<FIoBuffer> Result)>&& ChunkCallback);

	void InitCommon();

	static const uint32 PoolEntryCount;
	struct FSaltGenerator
	{
		FSaltGenerator();
		inline int32_t Next()
		{
			const uint32_t A = ++GOpCounter;
			return static_cast<int32_t>((A ^ (SaltBase + (A << 6) + (A >> 2))) & 0x7fffffffu);
		}
	private:
		static std::atomic<uint32> GOpCounter;
		const uint32_t SaltBase;
	};
#if UE_WITH_ZEN
	UE::Zen::FScopeZenService ZenService;
#endif
	// Legacy request pool
	TUniquePtr<Zen::FZenHttpRequestPool> RequestPool;

	// Newer connection pool and request queue
	TUniquePtr<Zen::Internal::FZenHttpClientState> ClientState;

	FSaltGenerator SaltGen;
	FString ProjectPath;
	FString OplogPath;
	FAnsiString OplogRpcPath;
	FString OplogNewEntryPath;
	FString OplogPrepNewEntryPath;
	FString TempDirPath;
	const uint64 StandaloneThresholdBytes = 1 * 1024 * 1024;
	bool bAllowRead = false;
	bool bAllowEdit = false;
	bool bConnectionSucceeded = false;
};

}
