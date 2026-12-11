// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/LobbiesCommonTypes.h"
#include "Online/OnlineServicesEpicGameTypes.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif

#include <eos_common.h>
#include <eos_lobby_types.h>
#include <eos_ui_types.h>

namespace UE::Online { template <typename Result> class TDefaultErrorResultInternal; }
template <typename ResultType> class TFuture;


namespace UE::Online {

class FLobbySchemaRegistry;
class FLobbyDataRegistryEpicGame;
class FLobbyDetailsInfoEpicGame;
class FLobbyInviteDataRegistryEpicGame;
class FLobbySchema;
struct FLobbyEvents;
struct FLobbyMemberServiceSnapshot;
class IEpicProductUserIdResolver;

//--------------------------------------------------------------------------------------------------
// Translated types
//--------------------------------------------------------------------------------------------------

#define UE_ONLINE_LOBBIES_BUCKET_ID_EOS_SEPARATOR TEXT("|")

class FLobbyBucketIdEpicGame
{
public:
	FLobbyBucketIdEpicGame() = default;
	FLobbyBucketIdEpicGame(const FString& ProductName, int32 ProductVersion);

	explicit FLobbyBucketIdEpicGame(const FString& CustomBucketId);

	FLobbyBucketIdEpicGame(const FLobbyBucketIdEpicGame&) = default;
	FLobbyBucketIdEpicGame(FLobbyBucketIdEpicGame&&) = default;
	FLobbyBucketIdEpicGame& operator=(const FLobbyBucketIdEpicGame&) = default;
	FLobbyBucketIdEpicGame& operator=(FLobbyBucketIdEpicGame&&) = default;

	bool operator==(const FLobbyBucketIdEpicGame& Other) const
	{
		if (IsCustom() && Other.IsCustom())
		{
			return CustomBucketIdString == Other.CustomBucketIdString;
		}
		else if (!IsCustom() && !Other.IsCustom())
		{
			return ProductName == Other.ProductName && ProductVersion == Other.ProductVersion;
		}
		else
		{
			return false;
		}
	}

	bool operator!=(const FLobbyBucketIdEpicGame& Other) const
	{
		return !(*this == Other);
	}

	const FString& GetProductName() const { return ProductName; }
	int32 GetProductVersion() const { return ProductVersion; }
	const FString& GetCustomString() const { return CustomBucketIdString; }
	bool IsValid() const { return !ProductName.IsEmpty() || !CustomBucketIdString.IsEmpty(); }
	bool IsCustom() const { return !CustomBucketIdString.IsEmpty(); }

private:
	// ProductName is not set if a CustomBucketId is used
	FString ProductName;
	// ProductVersion is not set if a CustomBucketId is used
	int32 ProductVersion = 0;
	// The game can provide its own BucketId instead of using the default ProductName|Version
	FString CustomBucketIdString;
};

FString ToLogString(const FLobbyBucketIdEpicGame& BucketId);

//--------------------------------------------------------------------------------------------------
// Translators
//--------------------------------------------------------------------------------------------------
enum class ELobbyTranslationType
{
	ToService,
	FromService
};

//--------------------------------------------------------------------------------------------------
// Lobby attribute

template <ELobbyTranslationType>
class FLobbyAttributeTranslator
{
public:
};

template <>
class FLobbyAttributeTranslator<ELobbyTranslationType::ToService>
{
public:
	FLobbyAttributeTranslator(const FSchemaServiceAttributeData& FromAttributeData);

	const EOS_Lobby_AttributeData& GetAttributeData() const { return AttributeData; }
	const EOS_ELobbyAttributeVisibility& GetAttributeVisibility() const { return AttributeVisibility; }

private:
	FTCHARToUTF8 KeyConverterStorage;
	TOptional<FTCHARToUTF8> ValueConverterStorage;
	EOS_Lobby_AttributeData AttributeData;
	EOS_ELobbyAttributeVisibility AttributeVisibility;
};

template <>
class FLobbyAttributeTranslator<ELobbyTranslationType::FromService>
{
public:
	FLobbyAttributeTranslator(const EOS_Lobby_AttributeData& FromAttributeData);

	const TPair<FSchemaAttributeId, FSchemaVariant>& GetAttributeData() const { return AttributeData; }
	TPair<FSchemaAttributeId, FSchemaVariant>& GetMutableAttributeData() { return AttributeData; }

private:
	TPair<FSchemaAttributeId, FSchemaVariant> AttributeData;
};

//--------------------------------------------------------------------------------------------------
// Bucket id

template <ELobbyTranslationType>
class FLobbyBucketIdTranslator;

template <>
class FLobbyBucketIdTranslator<ELobbyTranslationType::ToService>
{
public:
	FLobbyBucketIdTranslator(const FLobbyBucketIdEpicGame& BucketId);

	const char* GetBucketIdEOS() const { return BucketConverterStorage.Get(); }

private:
	FTCHARToUTF8 BucketConverterStorage;
};

template <>
class FLobbyBucketIdTranslator<ELobbyTranslationType::FromService>
{
public:
	FLobbyBucketIdTranslator(const char* BucketIdEOS);

	const FLobbyBucketIdEpicGame& GetBucketId() const { return BucketId; }
	FLobbyBucketIdEpicGame& GetMutableBucketId() { return BucketId; }

private:
	FLobbyBucketIdEpicGame BucketId;
};

//--------------------------------------------------------------------------------------------------
// Enumerations

inline EOS_ELobbyPermissionLevel TranslateJoinPolicy(ELobbyJoinPolicy JoinPolicy)
{
	switch (JoinPolicy)
	{
	case ELobbyJoinPolicy::PublicAdvertised:	return EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED;
	case ELobbyJoinPolicy::PublicNotAdvertised:	return EOS_ELobbyPermissionLevel::EOS_LPL_JOINVIAPRESENCE;
	default:									checkNoEntry(); // Intentional fallthrough
	case ELobbyJoinPolicy::InvitationOnly:		return EOS_ELobbyPermissionLevel::EOS_LPL_INVITEONLY;
	};
}

inline ELobbyJoinPolicy TranslateJoinPolicy(EOS_ELobbyPermissionLevel JoinPolicy)
{
	switch (JoinPolicy)
	{
	case EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED:	return ELobbyJoinPolicy::PublicAdvertised;
	case EOS_ELobbyPermissionLevel::EOS_LPL_JOINVIAPRESENCE:	return ELobbyJoinPolicy::PublicNotAdvertised;
	default:									checkNoEntry(); // Intentional fallthrough
	case EOS_ELobbyPermissionLevel::EOS_LPL_INVITEONLY:	return ELobbyJoinPolicy::InvitationOnly;
	};
}

//--------------------------------------------------------------------------------------------------
// Structures.
//--------------------------------------------------------------------------------------------------

using FLobbySearchParameters = FFindLobbies::Params;

/**
* Common components required to handle lobby requests.
* To handle lifetime issues, only FLobbiesEpicGame should contain a strong reference to prerequisites.
* Any other component should only store a weak reference.
*/
struct FLobbyPrerequisitesEpicGame
{
	EOS_HLobby LobbyInterfaceHandle = {};
	IEpicProductUserIdResolver* ResolverInterface;
	FLobbyBucketIdEpicGame BucketId;
	TSharedRef<FSchemaRegistry> SchemaRegistry;
};

/**
 * Lobby details are created for each user within the EOS lobby client. Certain operations such as
 * joining a lobby or applying an update to a lobby / member attributes require using the correct
 * lobby details handle.
 */
enum class ELobbyDetailsSource
{
	/**
	 * The lobby has been joined and is considered active.
	 * Valid for lobby / member updates.
	 */
	Active,

	/**
	 * The details originated from an invitation sent to the user.
	 * Valid for joining.
	 */
	Invite,

	/**
	 * The details originated from an event generated by the EOS overlay.
	 * Valid for joining.
	 */
	UiEvent,

	/**
	 * The details originated from a lobby search result.
	 * Valid for joining.
	 */
	Search
};

/** Lobby details is created based on the passed in user and is required to join a lobby. */
class FLobbyDetailsEpicGame final : public TSharedFromThis<FLobbyDetailsEpicGame>
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	UE_NONCOPYABLE(FLobbyDetailsEpicGame);

	static TDefaultErrorResultInternal<TSharedRef<FLobbyDetailsEpicGame>> CreateFromLobbyId(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		FAccountId LocalAccountId,
		EOS_LobbyId LobbyIdEOS);
	static TDefaultErrorResultInternal<TSharedRef<FLobbyDetailsEpicGame>> CreateFromLobbyId(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		FAccountId LocalAccountId,
		const FString& LobbyId);
	static TDefaultErrorResultInternal<TSharedRef<FLobbyDetailsEpicGame>> CreateFromInviteId(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		FAccountId LocalAccountId,
		const char* InviteId);
	static TDefaultErrorResultInternal<TSharedRef<FLobbyDetailsEpicGame>> CreateFromUiEventId(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		FAccountId LocalAccountId,
		EOS_UI_EventId UiEventId);
	static TDefaultErrorResultInternal<TSharedRef<FLobbyDetailsEpicGame>> CreateFromSearchResult(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		FAccountId LocalAccountId,
		EOS_HLobbySearch SearchHandle,
		uint32_t ResultIndex);

	FLobbyDetailsEpicGame() = delete;
	~FLobbyDetailsEpicGame();

	EOS_HLobbyDetails GetEOSHandle() const { return LobbyDetailsHandle; }
	const TSharedRef<FLobbyDetailsInfoEpicGame>& GetInfo() const { return LobbyDetailsInfo; }
	ELobbyDetailsSource GetDetailsSource() const { return LobbyDetailsSource; }
	FAccountId GetAssociatedUser() const { return AssociatedLocalUser; }

	/**
	 * Check whether this lobbies bucket is compatible with the currently running application.
	 */
	bool IsBucketCompatible() const;

	/**
	 * Retrieve a lobby data snapshot from the EOS lobby details object.
	 * The lobby schema will be used to translate attribute data before returning.
	 */
	TFuture<TDefaultErrorResultInternal<FLobbyServiceSnapshot>> GetLobbySnapshot(bool bCopyMemberData) const;

	/**
	 * Retrieve lobby member data snapshot from the EOS lobby details object.
	 * The lobby schema will be used to translate attribute data before returning.
	 */
	TDefaultErrorResultInternal<FLobbyMemberServiceSnapshot> GetLobbyMemberSnapshot(FAccountId MemberAccountId) const;

	/**
	 * Apply client side lobby changes to the lobby service.
	 */
	TFuture<EOS_EResult> ApplyLobbyDataUpdateFromLocalChanges(FAccountId LocalAccountId, const FLobbyClientServiceChanges& ServiceChanges) const;

	explicit FLobbyDetailsEpicGame(
		FPrivateToken,
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		const TSharedRef<FLobbyDetailsInfoEpicGame>& LobbyDetailsInfo,
		FAccountId LocalAccountId,
		ELobbyDetailsSource LobbyDetailsSource,
		EOS_HLobbyDetails LobbyDetailsHandle);

private:
	static const EOS_HLobbyDetails InvalidLobbyDetailsHandle;
	TSharedRef<FLobbyPrerequisitesEpicGame> Prerequisites;
	TSharedRef<FLobbyDetailsInfoEpicGame> LobbyDetailsInfo;
	FAccountId AssociatedLocalUser;
	ELobbyDetailsSource LobbyDetailsSource;
	EOS_HLobbyDetails LobbyDetailsHandle = InvalidLobbyDetailsHandle;
};

/** Lobby details info allows direct access to some of the lobby properties. */
class FLobbyDetailsInfoEpicGame final
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	UE_NONCOPYABLE(FLobbyDetailsInfoEpicGame);
	FLobbyDetailsInfoEpicGame() = delete;

	static TDefaultErrorResultInternal<TSharedRef<FLobbyDetailsInfoEpicGame>> Create(EOS_HLobbyDetails LobbyDetailsHandle);

	EOS_LobbyId GetLobbyIdEOS() const { return LobbyDetailsInfo->LobbyId; }
	int32 GetMaxMembers() const { return LobbyDetailsInfo->MaxMembers; }
	EOS_ELobbyPermissionLevel GetPermissionLevel() const { return LobbyDetailsInfo->PermissionLevel; }
	const FLobbyBucketIdEpicGame& GetBucketId() const { return BucketId; }

private:
	struct FEOSLobbyDetailsInfoDeleter
	{
		void operator()(EOS_LobbyDetails_Info* Ptr) const
		{
			EOS_LobbyDetails_Info_Release(Ptr);
		}
	};

	using FLobbyDetailsInfoPtr = TUniquePtr<EOS_LobbyDetails_Info, FEOSLobbyDetailsInfoDeleter>;

public:
	explicit FLobbyDetailsInfoEpicGame(FPrivateToken, FLobbyDetailsInfoPtr&& LobbyDetailsInfo);

private:
	TUniquePtr<EOS_LobbyDetails_Info, FEOSLobbyDetailsInfoDeleter> LobbyDetailsInfo;
	FLobbyBucketIdEpicGame BucketId;
};

/** Lobby data is the bookkeeping object for a lobby. It contains the client-side representation of a lobby. */
class FLobbyDataEpicGame final : public TSharedFromThis<FLobbyDataEpicGame>
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	using FUnregisterFn = TFunction<void(FLobbyId)>;

	FLobbyDataEpicGame() = delete;

	static TFuture<TDefaultErrorResultInternal<TSharedRef<FLobbyDataEpicGame>>> Create(
		TSharedRef<FLobbyPrerequisitesEpicGame> Prerequisites,
		FLobbyId LobbyId,
		const TSharedRef<FLobbyDetailsEpicGame>& LobbyDetails,
		FUnregisterFn UnregisterFn = FUnregisterFn());

	~FLobbyDataEpicGame();

	FLobbyId GetLobbyIdHandle() const { return LobbyClientData->GetPublicData().LobbyId; }
	const TSharedRef<FLobbyClientData>& GetLobbyClientData() const { return LobbyClientData; }
	EOS_LobbyId GetLobbyIdEOS() const { return LobbyDetailsInfo->GetLobbyIdEOS(); }
	const FString& GetLobbyIdString() const { return LobbyIdString; }

	void AddUserLobbyDetails(FAccountId LocalAccountId, const TSharedPtr<FLobbyDetailsEpicGame>& LobbyDetails);
	TSharedPtr<FLobbyDetailsEpicGame> GetUserLobbyDetails(FAccountId LocalAccountId) const;

	/**
	 * Active lobby details are needed to process lobby notifications. Search for and return active
	 * lobby details if available.
	 */
	TSharedPtr<FLobbyDetailsEpicGame> GetActiveLobbyDetails() const;

	// Refresh client-side member data from an up-to-date, member-visible lobby details handle.
	TFuture<void> RefreshFromLobbyDetails(const TSharedRef<FLobbyDetailsEpicGame>& LobbyDetails);

	explicit FLobbyDataEpicGame(
		FPrivateToken,
		const TSharedRef<FLobbyClientData>& LobbyClientData,
		const TSharedRef<FLobbyDetailsInfoEpicGame>& LobbyDetailsInfo,
		FUnregisterFn UnregisterFn);

private:
	// Applies a service snapshot (member data + attributes) onto the given client data. Shared by Create and RefreshFromLobbyDetails.
	static TDefaultErrorResultInternal<TSharedRef<FLobbyClientData>> ApplyServiceSnapshot(
		const TSharedRef<FLobbyClientData>& LobbyClientData,
		const TSharedRef<FLobbyDetailsEpicGame>& LobbyDetails,
		FLobbyServiceSnapshot&& LobbySnapshot);

	TSharedRef<FLobbyClientData> LobbyClientData;
	TSharedRef<FLobbyDetailsInfoEpicGame> LobbyDetailsInfo;
	FUnregisterFn UnregisterFn;
	FString LobbyIdString;
	TMap<FAccountId, TSharedPtr<FLobbyDetailsEpicGame>> UserLobbyDetails;
};

// Todo: implement handling for FOnlineIdRegistryRegistry.
class FLobbyDataRegistryEpicGame : public TSharedFromThis<FLobbyDataRegistryEpicGame>
{
public:
	FLobbyDataRegistryEpicGame(EOnlineServices ServicesType, const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites);

	TSharedPtr<FLobbyDataEpicGame> Find(EOS_LobbyId LobbyIdEOS) const;
	TSharedPtr<FLobbyDataEpicGame> Find(FLobbyId LobbyId) const;
	TFuture<TDefaultErrorResultInternal<TSharedRef<FLobbyDataEpicGame>>> FindOrCreateFromLobbyDetails(FAccountId LocalAccountId, const TSharedRef<FLobbyDetailsEpicGame>& LobbyDetails);

private:
	void Register(const TSharedRef<FLobbyDataEpicGame>& LobbyIdHandleData);
	void Unregister(FLobbyId LobbyId);
	FLobbyDataEpicGame::FUnregisterFn MakeUnregisterFn();

	EOnlineServices ServicesType;
	TSharedRef<FLobbyPrerequisitesEpicGame> Prerequisites;
	TMap<FString, TWeakPtr<FLobbyDataEpicGame>> LobbyIdIndex;
	TMap<FLobbyId, TWeakPtr<FLobbyDataEpicGame>> LobbyIdHandleIndex;
	uint32 NextHandleIndex = 1;
};

class FLobbyInviteIdEpicGame final
{
public:
	FLobbyInviteIdEpicGame() = default;
	FLobbyInviteIdEpicGame(const char* InviteIdEOS)
	{
		FPlatformString::Strncpy(Data, InviteIdEOS, MaxLobbyInviteIdSize);
	}

	const char* Get() const { return Data; }

private:
	static const int MaxLobbyInviteIdSize = 256;
	char Data[MaxLobbyInviteIdSize] = {};
};

/**
* Lobby invite data will keep the lobby object valid until the invitation has been accepted or rejected.
*/
class FLobbyInviteDataEpicGame final
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	FLobbyInviteDataEpicGame() = delete;

	static TFuture<TDefaultErrorResultInternal<TSharedRef<FLobbyInviteDataEpicGame>>> CreateFromInviteId(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		const TSharedRef<FLobbyDataRegistryEpicGame>& LobbyDataRegistry,
		FAccountId LocalAccountId,
		const char* InviteIdEOS,
		EOS_ProductUserId Sender);

	TSharedRef<FLobbyDetailsEpicGame> GetLobbyDetails() const { return LobbyDetails; }
	TSharedRef<FLobbyDataEpicGame> GetLobbyData() const { return LobbyData; }

	const char* GetInviteIdEOS() const { return InviteIdEOS->Get(); }
	const FString& GetInviteId() const { return InviteId; }

	FAccountId GetReceiver() const { return Receiver; }
	FAccountId GetSender() const { return Sender; }

	explicit FLobbyInviteDataEpicGame(
		FPrivateToken,
		const TSharedRef<FLobbyInviteIdEpicGame>& InviteIdEOS,
		FAccountId Receiver,
		FAccountId Sender,
		const TSharedRef<FLobbyDetailsEpicGame>& LobbyDetails,
		const TSharedRef<FLobbyDataEpicGame>& LobbyData);

private:
	TSharedRef<FLobbyInviteIdEpicGame> InviteIdEOS;
	FAccountId Receiver;
	FAccountId Sender;
	TSharedRef<FLobbyDetailsEpicGame> LobbyDetails;
	TSharedRef<FLobbyDataEpicGame> LobbyData;
	FString InviteId;
};

/**
* The lobby search object is meant to hold the lifetimes of lobby search results so that the
* lobby details will be discoverable during a join operation.
*/
class FLobbySearchEpicGame final
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	FLobbySearchEpicGame() = delete;

	static TFuture<TDefaultErrorResultInternal<TSharedRef<FLobbySearchEpicGame>>> Create(
		const TSharedRef<FLobbyPrerequisitesEpicGame>& Prerequisites,
		const TSharedRef<FLobbyDataRegistryEpicGame>& LobbyRegistry,
		const FLobbySearchParameters& Params);

	TArray<TSharedRef<const FLobby>> GetLobbyResults() const;
	const TArray<TSharedRef<FLobbyDataEpicGame>>& GetLobbyData();

private:
	class FSearchHandle
	{
	public:
		UE_NONCOPYABLE(FSearchHandle);
		FSearchHandle() = default;

		~FSearchHandle()
		{
			EOS_LobbySearch_Release(SearchHandle);
		}

		EOS_HLobbySearch& Get()
		{
			return SearchHandle;
		}

	private:
		EOS_HLobbySearch SearchHandle = {};
	};

public:
	explicit FLobbySearchEpicGame(FPrivateToken, const TSharedRef<FSearchHandle>& SearchHandle, TArray<TSharedRef<FLobbyDataEpicGame>>&& Lobbies);

private:
	TSharedRef<FSearchHandle> SearchHandle;
	TArray<TSharedRef<FLobbyDataEpicGame>> Lobbies;
};

FString ToLogString(const FLobbyDataEpicGame& LobbyData);

inline FString LexToString(const FLobbyDataEpicGame& LobbyData)
{
	return ToLogString(LobbyData);
}

/* UE::Online */ }
