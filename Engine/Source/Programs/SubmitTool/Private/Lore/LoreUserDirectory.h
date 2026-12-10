// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Lore/LoreWebApi.h"

class FJsonObject;
struct FLoreParameters;
struct FUserData;

// People of a Lore repository for the user pickers, each with the login #review and #rb values take.
// The Lore Web API lists no users, so the roster is the authors and reviewers of the most recently updated
// change requests. Their logins come from [SubmitTool.Lore] UserLoginPattern and are kept only when FindUser
// answers the same user. Known users, misses and recent picks are cached on disk.
class FLoreUserDirectory
{
public:
	using FOnUsers = TFunction<void(const TArray<TSharedPtr<FUserData>>&)>;
	using FOnUser = TFunction<void(TSharedPtr<FUserData>)>;
	using FOnLogins = TFunction<void(const TMap<FString, FString>&)>;

	// An empty InCacheFile keeps nothing on disk.
	FLoreUserDirectory(const FLoreParameters& InParameters, TSharedRef<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver, const FString& InCacheFile);
	~FLoreUserDirectory();

	// Reads the roster on the first call. Every call answers once it is read, with the users whose login is known.
	void GetUsers(FOnUsers InOnComplete);
	// Users whose login is known so far, without reading anything.
	const TArray<TSharedPtr<FUserData>>& GetKnownUsers() const { return Users; }
	const TArray<TSharedPtr<FUserData>>& GetRecentUsers() const { return RecentUsers; }
	void AddRecentUser(const TSharedPtr<FUserData>& InUser);
	TSharedPtr<FUserData> FindKnownUser(const FString& InLogin) const;
	FString FindKnownLogin(const FString& InUserId) const;

	// Checks a typed login with FindUser; null when nobody with access to the repository has it.
	void FindUserByLogin(const FString& InLogin, FOnUser InOnComplete);
	// Logins of InUserIds (id -> login), looking up the ids not known yet; ids without one are left out.
	void ResolveLogins(const TArray<FString>& InUserIds, FOnLogins InOnComplete);

	// InPattern with {first} and {last} replaced by the first and last words of InDisplayName, lower case.
	// Empty when the pattern is empty or the result is not login shaped.
	static FString MakeLogin(const FString& InPattern, const FString& InDisplayName);
	static TSharedRef<FJsonObject> BuildRosterRequest(const FString& InRepositoryId, const FString& InPageToken);
	static TSharedRef<FJsonObject> BuildGetUsersRequest(const FString& InRepositoryId, const TArray<FString>& InUserIds);
	// Adds the author and reviewer ids of a ListChangeRequests answer to InOutUserIds, once each, and
	// returns the next page token (empty on the last page).
	static FString ParseRosterPage(const TSharedPtr<FJsonObject>& InResponse, TArray<FString>& InOutUserIds);
	// Id -> display name of a GetUsers answer.
	static TMap<FString, FString> ParseUserNames(const TSharedPtr<FJsonObject>& InResponse);
	static FString GetDefaultCacheFile(const FString& InRepositoryId);

	static constexpr int32 RosterPageSize = 100;
	static constexpr int32 MaxIdsPerRequest = 100;
	static constexpr int32 MaxRecentUsers = 20;

private:
	struct FEntry
	{
		// Empty for a miss: retried when the display name changes.
		FString Login;
		FString Name;
	};
	struct FResolve;

	void WithToken(TFunction<void(bool)> InOnReady);
	void ReadRosterPage(int32 InPage, const FString& InPageToken, TSharedRef<TArray<FString>> InUserIds);
	void FinishRoster(const TArray<FString>& InUserIds);
	void ResolveNextBatch(TSharedRef<FResolve> InResolve);
	TMap<FString, FString> GetKnownLogins(const TArray<FString>& InUserIds) const;
	TSharedPtr<FUserData> AddUser(const FString& InUserId, const FString& InLogin, const FString& InName);
	void Load();
	void Save() const;

	const FString RepositoryId;
	const FString LoginPattern;
	const int32 RosterPages;
	const FString CacheFile;
	FLoreWebApiClient Client;
	FLoreWebApiAccessResolver AccessResolver;
	TMap<FString, FEntry> EntryById;
	TArray<TSharedPtr<FUserData>> Users;
	TArray<TSharedPtr<FUserData>> RecentUsers;
	TArray<FOnUsers> PendingRoster;
	bool bRosterRead = false;
	bool bRosterRunning = false;
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);
};
