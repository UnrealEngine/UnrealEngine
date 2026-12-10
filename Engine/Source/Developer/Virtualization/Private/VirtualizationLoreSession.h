// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "Memory/SharedBuffer.h"
#include "Async/Future.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FLoreAuthListArgs;
class FLoreResult;

namespace UE::Virtualization
{

/** What Lore answered for one payload. Error means no answer: the payload may or may not exist. */
enum class ELoreItemStatus : uint8
{
	Found,
	NotFound,
	Error
};

/** What the local login store says about a remote. Unknown when the store cannot be read. */
enum class ELoreLoginState : uint8
{
	LoggedIn,
	Expired,
	NotLoggedIn,
	Unknown
};

/** The reason every call of a Lore service gives once the service has shut down. */
inline constexpr const TCHAR* LoreShuttingDownError = TEXT("the Lore backend is shutting down");

/** How the reason of a call starts that failed because Lore said its store is overloaded. The session is still good. */
inline constexpr const TCHAR* LoreOverloadedError = TEXT("the Lore store is overloaded");

/**
 * One open connection to the payloads of one repository. Safe to call from any thread.
 * Both calls return false when the call failed as a whole: Lore reported a failure that no item accounts for, or an
 * item got no answer at all. Every status is then Error and OutError says why.
 * An item that Lore answered with an error has the status Error while the call returns true; OutError then holds
 * what Lore said about the call, if anything.
 * A long list is asked in several Lore calls, one after the other. The first of them that fails as a whole, or that
 * Lore answers as overloaded, fails the call: the rest is not asked and nothing is tried again.
 */
class ILoreSession
{
public:
	virtual ~ILoreSession() = default;

	virtual bool DoPayloadsExist(TConstArrayView<FIoHash> Ids, TArray<ELoreItemStatus>& OutStatus, FString& OutError) = 0;

	/** OutData holds the stored bytes of the payloads that were found, and a null buffer for the others. */
	virtual bool PullPayloads(TConstArrayView<FIoHash> Ids, TArray<ELoreItemStatus>& OutStatus, TArray<FSharedBuffer>& OutData,
		FString& OutError) = 0;

	/** Waits for calls in flight, then makes every later call fail. Idempotent. */
	virtual void Close() = 0;
};

/** What the Lore backend needs from Lore, behind an interface so that tests can stand in for it. Thread-safe. */
class ILoreService
{
public:
	virtual ~ILoreService() = default;

	/** False with a reason when Lore cannot be called: it is not loaded, or it is shutting down. */
	virtual bool IsAvailable(FString& OutReason) = 0;

	/** Reads the local login store only; never contacts a server. */
	virtual ELoreLoginState GetLoginState(const FString& RemoteUrl) = 0;

	/** Runs a browser login and waits for it, which can take minutes; returns early when Lore shuts down. */
	virtual bool LoginInteractive(const FString& RemoteUrl, FString& OutError) = 0;

	/** Null with a reason when the remote cannot be reached or does not have the repository. */
	virtual TSharedPtr<ILoreSession> OpenSession(const FString& RemoteUrl, const FString& RepositoryName, FString& OutError) = 0;
};

namespace Private
{
struct FLoreServiceState;
}

/**
 * The ILoreService that calls Lore through the LoreCore module. A session of it holds one in-memory Lore store with
 * the remote behind it and asks the remote for the lookup keys the payload mirror publishes.
 * Every call into Lore passes one gate, which Shutdown closes: Lore itself does not guard against calls made after
 * it shut down. The process uses one instance, GetLoreService(), which is never destroyed.
 */
class FLoreService final : public ILoreService
{
public:
	FLoreService();

	/**
	 * Waits for the calls in flight, closes every open session and makes every later call fail. A caller waiting for
	 * a browser login is told to give up, and Shutdown waits, for a bounded time, until it has left LoginInteractive.
	 * Idempotent. Must not be called from inside a call of this service.
	 */
	void Shutdown();

	/** Replaces the browser login; tests use it to hold a login open without a browser. */
	void SetLoginCallForTesting(TFunction<TFuture<FLoreResult>(const FString& RemoteUrl)> Call);

	/**
	 * A session on a Lore store the test opened itself, by the id of its handle, that reads the store instead of a
	 * remote. Null once the service has shut down. The session closes the store.
	 */
	TSharedPtr<ILoreSession> AdoptStoreForTesting(uint64 StoreHandleId, TConstArrayView<uint8> RepositoryId);

	virtual bool IsAvailable(FString& OutReason) override;
	virtual ELoreLoginState GetLoginState(const FString& RemoteUrl) override;
	virtual bool LoginInteractive(const FString& RemoteUrl, FString& OutError) override;
	virtual TSharedPtr<ILoreSession> OpenSession(const FString& RemoteUrl, const FString& RepositoryName, FString& OutError) override;

private:
	/** Shared with the sessions, which pass the same gate. */
	const TSharedRef<Private::FLoreServiceState> State;
};

/** The service that calls Lore, or the one a test set. */
ILoreService& GetLoreService();

/** Replaces the service GetLoreService returns; pass null to restore the one that calls Lore. */
void SetLoreServiceForTesting(ILoreService* Service);

/**
 * Closes every open session and makes later calls fail. Must run before Lore shuts down; the Virtualization module
 * calls it when the module manager announces the unloading of modules.
 */
void ShutdownLore();

/** The parts of the service that do not call Lore, declared here so that tests can reach them. */
namespace Private
{

/** Part of the contract with the mirror that publishes the keys; not configurable. */
inline constexpr uint8 LorePayloadKeyTag[4] = { 'U', 'E', 'V', 'A' };
inline constexpr uint8 LorePayloadKeyFormatVersion = 1;
inline constexpr uint8 LorePayloadContext[16] = { 0x75, 0x65, 0x2e, 0x76, 0x69, 0x72, 0x84, 0x75, 0xa1, 0x6c, 0x2e, 0x61, 0x73, 0x73, 0x65, 0x74 };

/** The key and the context a payload is stored under in Lore. */
struct FLoreStorageKey
{
	uint8 Key[32] = {};
	uint8 Context[16] = {};
};

/** Key bytes 0-2 repeat the first three id bytes, 3-22 are the id, 23-26 the tag, 27 the format version, 28-31 zero. */
FLoreStorageKey MakeLoreStorageKey(const FIoHash& Id);

/** The most ids one Lore call is given: the size the lookup was measured with; 290 times as many overloaded the store. */
inline constexpr int32 LoreMaxIdsPerCall = 1000;

/**
 * Calls Batch for consecutive ranges of at most BatchSize out of Num items, in order, and returns false as soon as
 * one call does. No item still makes one call, with an empty range, so that a closed session is noticed.
 */
bool ForEachLoreBatch(int32 Num, int32 BatchSize, TFunctionRef<bool(int32 Start, int32 Count)> Batch);

/**
 * Collects the streamed parts of one item. Lore delivers the parts of an item first to last, each starting where the
 * one before ended; a part that does not is refused, and the item then fails instead of being put together wrongly.
 */
struct FLoreItemAssembly
{
	/** Announced sizes above this are refused. */
	static constexpr uint64 MaxItemSize = 4ull * 1024 * 1024 * 1024;

	/** False when the size is over the cap; Reason then says why. A second call restarts the item. Allocates nothing. */
	bool Begin(uint64 Size);
	/** False when the part is empty, does not start at the end of the bytes so far, or goes beyond the announced size. */
	bool AddPart(uint64 Offset, TConstArrayView<uint8> Bytes);
	/** True when the parts so far add up to the announced size. */
	bool IsComplete() const;
	/** Hands out the assembled bytes; for a complete item only. */
	FSharedBuffer MoveToShared();

	FString Reason;

private:
	/** Grows with the parts, so memory follows what has arrived and never the announced size alone. */
	TArray64<uint8> Data;
	uint64 Size = 0;
	bool bBegun = false;
	bool bBad = false;
};

/**
 * The per-item answers of one lookup call. The id of an item is its index in the request; an answer with any other
 * id is ignored, and so is a second answer for an item. A missing key ends the whole call with an error, so only
 * these answers say what each key got.
 */
struct FLoreLookupAnswers
{
	explicit FLoreLookupAnswers(int32 NumItems);

	/** ErrorCode is Lore's code for the item, 0 for none; a key whose value is zero does not exist. */
	void OnItemComplete(uint64 ItemId, int32 ErrorCode, bool bValueIsZero);

	/**
	 * Whether the call failed as a whole, given the status Lore ended it with: an item got no answer, or the status
	 * is an error that no item reported. An item answered with an error is the failure of that item alone.
	 */
	bool IsCallFailure(int32 CallStatus) const;

	/** Whether Lore said, for an item or with the status it ended the call with, that the store is overloaded. */
	bool IsOverloaded(int32 CallStatus) const;

	TArray<ELoreItemStatus> Status;

private:
	TBitArray<> Answered;
	int32 NumAnswered = 0;
	bool bAnyItemError = false;
	bool bAnyItemOverloaded = false;
};

/**
 * The per-item answers of one streamed read call: per item a header, any number of parts, then the completion.
 * Whatever arrives for an item after its completion is ignored.
 */
struct FLoreReadAnswers
{
	explicit FLoreReadAnswers(int32 NumItems);

	void OnHeader(uint64 ItemId, uint64 Size);
	void OnData(uint64 ItemId, uint64 Offset, TConstArrayView<uint8> Bytes);
	void OnItemComplete(uint64 ItemId, int32 ErrorCode);

	/** As FLoreLookupAnswers::IsCallFailure. */
	bool IsCallFailure(int32 CallStatus) const;

	/** As FLoreLookupAnswers::IsOverloaded. */
	bool IsOverloaded(int32 CallStatus) const;

	TArray<ELoreItemStatus> Status;
	/** Bytes only for the items that were found. */
	TArray<FSharedBuffer> Data;

private:
	TArray<FLoreItemAssembly> Assemblies;
	TBitArray<> Answered;
	int32 NumAnswered = 0;
	bool bAnyItemError = false;
	bool bAnyItemOverloaded = false;
};

/**
 * The host of a remote URL in lower case: no scheme, user info, port, path, query or fragment, no trailing dot,
 * an IPv6 literal without its brackets. Empty when there is none or the URL is malformed.
 */
FString GetLoreHostOfRemoteUrl(const FString& RemoteUrl);

/**
 * True when one of the comma-separated domains is the host or a parent domain of it: the host equals the domain
 * or ends with "." and the domain. A leading "." or "*." on a domain and trailing dots are ignored. An empty host
 * is never covered.
 */
bool DoLoreDomainsCoverHost(const FString& Domains, const FString& Host);

/**
 * Whether a stored identity can decide the login for Host: it belongs to an auth service as a whole (no resource),
 * names that auth service, and is authorised for the host. The first such identity in the order Lore lists them decides.
 */
bool IsLoreLoginIdentityForHost(const FString& AuthUrl, const FString& Resource, const FString& AuthorizedDomains, const FString& Host);

/** What the stored token of the deciding identity means: none, one whose session is still valid, or an expired one. */
ELoreLoginState GetLoreLoginState(bool bHasToken, bool bSessionValid);

/** The arguments the stored identities are listed with: never with their tokens, which nothing here has a use for. */
FLoreAuthListArgs MakeLoreAuthListArgs();

} // namespace Private

} // namespace UE::Virtualization
