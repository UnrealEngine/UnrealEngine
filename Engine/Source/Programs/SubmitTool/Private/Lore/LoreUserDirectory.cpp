// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreUserDirectory.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Lore/CrowdReviewService.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Parameters/SubmitToolParameters.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SubmitToolCoreUtils.h"

struct FLoreUserDirectory::FResolve
{
	TArray<FString> UserIds;
	TArray<FString> Unknown;
	int32 Next = 0;
	int32 Pending = 0;
	bool bChanged = false;
	FOnLogins OnComplete;
};

FLoreUserDirectory::FLoreUserDirectory(const FLoreParameters& InParameters, TSharedRef<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver, const FString& InCacheFile)
	: RepositoryId(InParameters.RepositoryId)
	, LoginPattern(InParameters.UserLoginPattern)
	, RosterPages(InParameters.UserRosterPages)
	, CacheFile(InCacheFile)
	, Client(InTransport, InParameters.WebApiUrl, InParameters.RequestTimeoutSeconds)
	, AccessResolver(MoveTemp(InAccessResolver))
{
	Load();
}

FLoreUserDirectory::~FLoreUserDirectory()
{
	// The client cancels its requests; the access lookup checks AliveToken.
}

void FLoreUserDirectory::GetUsers(FOnUsers InOnComplete)
{
	if (bRosterRead)
	{
		InOnComplete(Users);
		return;
	}
	PendingRoster.Add(MoveTemp(InOnComplete));
	if (bRosterRunning)
	{
		return;
	}
	bRosterRunning = true;

	if (!Client.IsConfigured() || RepositoryId.IsEmpty() || RosterPages <= 0)
	{
		FinishRoster(TArray<FString>());
		return;
	}
	WithToken([this](bool bInReady)
	{
		if (bInReady)
		{
			ReadRosterPage(0, FString(), MakeShared<TArray<FString>>());
		}
		else
		{
			FinishRoster(TArray<FString>());
		}
	});
}

void FLoreUserDirectory::ReadRosterPage(int32 InPage, const FString& InPageToken, TSharedRef<TArray<FString>> InUserIds)
{
	Client.Call(FLoreWebApiClient::ListChangeRequests, BuildRosterRequest(RepositoryId, InPageToken), [this, InPage, InUserIds](const FLoreWebApiResult& InResult)
	{
		if (!InResult.IsSuccess())
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not read the user roster: %ls", *Client.DescribeFailure(FLoreWebApiClient::ListChangeRequests, InResult));
			FinishRoster(*InUserIds);
			return;
		}
		const FString NextPageToken = ParseRosterPage(InResult.Json, *InUserIds);
		if (!NextPageToken.IsEmpty() && InPage + 1 < RosterPages)
		{
			ReadRosterPage(InPage + 1, NextPageToken, InUserIds);
		}
		else
		{
			FinishRoster(*InUserIds);
		}
	});
}

void FLoreUserDirectory::FinishRoster(const TArray<FString>& InUserIds)
{
	ResolveLogins(InUserIds, [this, Count = InUserIds.Num()](const TMap<FString, FString>& InLogins)
	{
		bRosterRead = true;
		bRosterRunning = false;
		Users.Sort([](const TSharedPtr<FUserData>& A, const TSharedPtr<FUserData>& B) { return A->Username < B->Username; });
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: user roster has %d people, %d with a known login; %d users known.", Count, InLogins.Num(), Users.Num());
		TArray<FOnUsers> Callbacks = MoveTemp(PendingRoster);
		for (const FOnUsers& Callback : Callbacks)
		{
			Callback(Users);
		}
	});
}

void FLoreUserDirectory::ResolveLogins(const TArray<FString>& InUserIds, FOnLogins InOnComplete)
{
	const TSharedRef<FResolve> Resolve = MakeShared<FResolve>();
	Resolve->UserIds = InUserIds;
	Resolve->OnComplete = MoveTemp(InOnComplete);
	for (const FString& UserId : InUserIds)
	{
		const FString Id = UserId.ToLower();
		const FEntry* Entry = EntryById.Find(Id);
		if ((Entry == nullptr || Entry->Login.IsEmpty()) && FCrowdReviewService::IsUserId(Id))
		{
			Resolve->Unknown.AddUnique(Id);
		}
	}

	if (Resolve->Unknown.IsEmpty() || LoginPattern.IsEmpty() || !Client.IsConfigured() || RepositoryId.IsEmpty())
	{
		Resolve->OnComplete(GetKnownLogins(Resolve->UserIds));
		return;
	}
	WithToken([this, Resolve](bool bInReady)
	{
		if (bInReady)
		{
			ResolveNextBatch(Resolve);
		}
		else
		{
			Resolve->OnComplete(GetKnownLogins(Resolve->UserIds));
		}
	});
}

void FLoreUserDirectory::ResolveNextBatch(TSharedRef<FResolve> InResolve)
{
	if (InResolve->Next >= InResolve->Unknown.Num())
	{
		if (InResolve->bChanged)
		{
			Save();
		}
		InResolve->OnComplete(GetKnownLogins(InResolve->UserIds));
		return;
	}

	TArray<FString> Batch;
	for (; InResolve->Next < InResolve->Unknown.Num() && Batch.Num() < MaxIdsPerRequest; ++InResolve->Next)
	{
		Batch.Add(InResolve->Unknown[InResolve->Next]);
	}

	Client.Call(FLoreWebApiClient::GetUsers, BuildGetUsersRequest(RepositoryId, Batch), [this, InResolve, Batch](const FLoreWebApiResult& InResult)
	{
		if (!InResult.IsSuccess())
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not read user names: %ls", *Client.DescribeFailure(FLoreWebApiClient::GetUsers, InResult));
			ResolveNextBatch(InResolve);
			return;
		}

		const TMap<FString, FString> Names = ParseUserNames(InResult.Json);
		TArray<TPair<FString, FString>> Candidates;
		for (const FString& Id : Batch)
		{
			const FString* Name = Names.Find(Id);
			if (Name == nullptr)
			{
				continue;
			}
			const FEntry* Entry = EntryById.Find(Id);
			if (Entry != nullptr && Entry->Login.IsEmpty() && Entry->Name.Equals(*Name, ESearchCase::CaseSensitive))
			{
				continue;
			}
			const FString Login = MakeLogin(LoginPattern, *Name);
			if (Login.IsEmpty())
			{
				EntryById.Add(Id, { FString(), *Name });
				InResolve->bChanged = true;
				continue;
			}
			Candidates.Emplace(Id, Login);
		}

		if (Candidates.IsEmpty())
		{
			ResolveNextBatch(InResolve);
			return;
		}

		InResolve->Pending = Candidates.Num();
		for (const TPair<FString, FString>& Candidate : Candidates)
		{
			const FString Id = Candidate.Key;
			const FString Login = Candidate.Value;
			const FString Name = Names.FindChecked(Id);
			Client.Call(FLoreWebApiClient::FindUser, FCrowdReviewService::BuildFindUserRequest(RepositoryId, Login), [this, InResolve, Id, Login, Name](const FLoreWebApiResult& InFindResult)
			{
				if (InFindResult.IsSuccess())
				{
					if (FCrowdReviewService::ParseFoundUserId(InFindResult.Json).Equals(Id, ESearchCase::IgnoreCase))
					{
						AddUser(Id, Login, Name);
					}
					else
					{
						EntryById.Add(Id, { FString(), Name });
					}
					InResolve->bChanged = true;
				}
				if (--InResolve->Pending == 0)
				{
					ResolveNextBatch(InResolve);
				}
			});
		}
	});
}

void FLoreUserDirectory::FindUserByLogin(const FString& InLogin, FOnUser InOnComplete)
{
	const FString Login = FCrowdReviewService::NormalizeReviewer(InLogin);
	if (Login.IsEmpty())
	{
		InOnComplete(nullptr);
		return;
	}
	if (TSharedPtr<FUserData> Known = FindKnownUser(Login))
	{
		InOnComplete(Known);
		return;
	}
	if (!Client.IsConfigured() || RepositoryId.IsEmpty())
	{
		InOnComplete(nullptr);
		return;
	}

	WithToken([this, Login, OnComplete = MoveTemp(InOnComplete)](bool bInReady) mutable
	{
		if (!bInReady)
		{
			OnComplete(nullptr);
			return;
		}
		Client.Call(FLoreWebApiClient::FindUser, FCrowdReviewService::BuildFindUserRequest(RepositoryId, Login), [this, Login, OnComplete = MoveTemp(OnComplete)](const FLoreWebApiResult& InResult)
		{
			FString Name;
			const FString Id = InResult.IsSuccess() ? FCrowdReviewService::ParseFoundUserId(InResult.Json, &Name) : FString();
			if (Id.IsEmpty())
			{
				UE_LOGF(LogSubmitToolDebug, Log, "Lore: no user '%ls': %ls", *Login, InResult.IsSuccess() ? TEXT("nobody with access to the repository has that login") : *Client.DescribeFailure(FLoreWebApiClient::FindUser, InResult));
				OnComplete(nullptr);
				return;
			}
			TSharedPtr<FUserData> User = AddUser(Id, Login, Name);
			Save();
			OnComplete(User);
		});
	});
}

void FLoreUserDirectory::AddRecentUser(const TSharedPtr<FUserData>& InUser)
{
	if (!InUser.IsValid())
	{
		return;
	}
	RecentUsers.Remove(InUser);
	RecentUsers.Insert(InUser, 0);
	if (RecentUsers.Num() > MaxRecentUsers)
	{
		RecentUsers.SetNum(MaxRecentUsers);
	}
	Save();
}

TSharedPtr<FUserData> FLoreUserDirectory::FindKnownUser(const FString& InLogin) const
{
	const TSharedPtr<FUserData>* Found = Users.FindByPredicate([&InLogin](const TSharedPtr<FUserData>& User) { return User->Username.Equals(InLogin, ESearchCase::IgnoreCase); });
	return Found != nullptr ? *Found : nullptr;
}

FString FLoreUserDirectory::FindKnownLogin(const FString& InUserId) const
{
	const FEntry* Entry = EntryById.Find(InUserId.ToLower());
	return Entry != nullptr ? Entry->Login : FString();
}

TMap<FString, FString> FLoreUserDirectory::GetKnownLogins(const TArray<FString>& InUserIds) const
{
	TMap<FString, FString> Logins;
	for (const FString& Id : InUserIds)
	{
		const FString Login = FindKnownLogin(Id);
		if (!Login.IsEmpty())
		{
			Logins.Add(Id, Login);
		}
	}
	return Logins;
}

TSharedPtr<FUserData> FLoreUserDirectory::AddUser(const FString& InUserId, const FString& InLogin, const FString& InName)
{
	EntryById.Add(InUserId.ToLower(), { InLogin, InName });
	if (TSharedPtr<FUserData> Existing = FindKnownUser(InLogin))
	{
		if (!InName.IsEmpty())
		{
			Existing->Name = InName;
		}
		return Existing;
	}
	return Users.Add_GetRef(MakeShared<FUserData>(InLogin, InName, FString()));
}

void FLoreUserDirectory::WithToken(TFunction<void(bool)> InOnReady)
{
	if (!AccessResolver)
	{
		InOnReady(false);
		return;
	}
	AccessResolver(TArray<FString>(), [this, Alive = TWeakPtr<bool>(AliveToken), OnReady = MoveTemp(InOnReady)](const FLoreWebApiAccess& InAccess)
	{
		if (!Alive.IsValid())
		{
			return;
		}
		if (!InAccess.IsValid())
		{
			UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not read users: %ls", *InAccess.Error);
			OnReady(false);
			return;
		}
		Client.SetToken(InAccess.Token);
		OnReady(true);
	});
}

FString FLoreUserDirectory::MakeLogin(const FString& InPattern, const FString& InDisplayName)
{
	TArray<FString> Words;
	InDisplayName.ParseIntoArrayWS(Words);
	const bool bUsesBoth = InPattern.Contains(TEXT("{first}")) && InPattern.Contains(TEXT("{last}"));
	if (InPattern.IsEmpty() || Words.IsEmpty() || (bUsesBoth && Words.Num() < 2))
	{
		return FString();
	}

	const FString Login = InPattern.Replace(TEXT("{first}"), *Words[0]).Replace(TEXT("{last}"), *Words.Last()).ToLower();
	for (const TCHAR Char : Login)
	{
		const bool bAllowed = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('.') || Char == TEXT('_') || Char == TEXT('-');
		if (!bAllowed)
		{
			return FString();
		}
	}
	return Login;
}

TSharedRef<FJsonObject> FLoreUserDirectory::BuildRosterRequest(const FString& InRepositoryId, const FString& InPageToken)
{
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("repositoryId"), InRepositoryId);
	Request->SetNumberField(TEXT("pageSize"), RosterPageSize);
	Request->SetStringField(TEXT("orderBy"), TEXT("CHANGE_REQUEST_ORDER_UPDATE_TIME"));
	Request->SetBoolField(TEXT("descending"), true);
	if (!InPageToken.IsEmpty())
	{
		Request->SetStringField(TEXT("pageToken"), InPageToken);
	}
	return Request;
}

TSharedRef<FJsonObject> FLoreUserDirectory::BuildGetUsersRequest(const FString& InRepositoryId, const TArray<FString>& InUserIds)
{
	TArray<TSharedPtr<FJsonValue>> Ids;
	for (const FString& Id : InUserIds)
	{
		Ids.Add(MakeShared<FJsonValueString>(Id));
	}
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("repositoryId"), InRepositoryId);
	Request->SetArrayField(TEXT("ids"), Ids);
	return Request;
}

FString FLoreUserDirectory::ParseRosterPage(const TSharedPtr<FJsonObject>& InResponse, TArray<FString>& InOutUserIds)
{
	if (!InResponse.IsValid())
	{
		return FString();
	}
	// Service accounts can author change requests under ids that are not user ids; GetUsers refuses those.
	const auto AddId = [&InOutUserIds](const FString& InId)
	{
		if (FCrowdReviewService::IsUserId(InId))
		{
			InOutUserIds.AddUnique(InId.ToLower());
		}
	};

	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (InResponse->TryGetArrayField(TEXT("changeRequests"), Items))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Item.IsValid() || !Item->TryGetObject(Object))
			{
				continue;
			}
			FString Author;
			if ((*Object)->TryGetStringField(TEXT("authorUserId"), Author))
			{
				AddId(Author);
			}
			const TArray<TSharedPtr<FJsonValue>>* Reviewers = nullptr;
			if ((*Object)->TryGetArrayField(TEXT("reviewers"), Reviewers))
			{
				for (const TSharedPtr<FJsonValue>& Reviewer : *Reviewers)
				{
					const TSharedPtr<FJsonObject>* ReviewerObject = nullptr;
					FString Id;
					if (Reviewer.IsValid() && Reviewer->TryGetObject(ReviewerObject) && (*ReviewerObject)->TryGetStringField(TEXT("userId"), Id))
					{
						AddId(Id);
					}
				}
			}
		}
	}

	FString NextPageToken;
	InResponse->TryGetStringField(TEXT("nextPageToken"), NextPageToken);
	return NextPageToken;
}

TMap<FString, FString> FLoreUserDirectory::ParseUserNames(const TSharedPtr<FJsonObject>& InResponse)
{
	TMap<FString, FString> Names;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!InResponse.IsValid() || !InResponse->TryGetArrayField(TEXT("users"), Items))
	{
		return Names;
	}
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* User = nullptr;
		FString Id;
		FString Name;
		if (Item.IsValid() && Item->TryGetObject(User) && (*User)->TryGetStringField(TEXT("id"), Id) && (*User)->TryGetStringField(TEXT("displayName"), Name) && !Name.IsEmpty())
		{
			Names.Add(Id.ToLower(), Name);
		}
	}
	return Names;
}

FString FLoreUserDirectory::GetDefaultCacheFile(const FString& InRepositoryId)
{
	return InRepositoryId.IsEmpty() ? FString() : FPaths::Combine(FSubmitToolCoreUtils::GetLocalAppDataPath(), TEXT("SubmitTool"), FString::Printf(TEXT("LoreUsers-%s.json"), *InRepositoryId));
}

void FLoreUserDirectory::Load()
{
	FString Text;
	if (CacheFile.IsEmpty() || !FFileHelper::LoadFileToString(Text, *CacheFile))
	{
		return;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOGF(LogSubmitToolDebug, Warning, "Lore: ignoring the unreadable user cache %ls.", *CacheFile);
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Root->TryGetArrayField(TEXT("users"), Items))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* User = nullptr;
			FString Id;
			if (!Item.IsValid() || !Item->TryGetObject(User) || !(*User)->TryGetStringField(TEXT("id"), Id) || !FCrowdReviewService::IsUserId(Id))
			{
				continue;
			}
			FString Login;
			FString Name;
			(*User)->TryGetStringField(TEXT("login"), Login);
			(*User)->TryGetStringField(TEXT("name"), Name);
			if (Login.IsEmpty())
			{
				EntryById.Add(Id.ToLower(), { FString(), Name });
			}
			else
			{
				AddUser(Id, Login, Name);
			}
		}
	}

	TArray<FString> RecentLogins;
	if (Root->TryGetStringArrayField(TEXT("recent"), RecentLogins))
	{
		for (const FString& Login : RecentLogins)
		{
			if (TSharedPtr<FUserData> User = FindKnownUser(Login); User.IsValid() && RecentUsers.Num() < MaxRecentUsers)
			{
				RecentUsers.AddUnique(User);
			}
		}
	}
}

void FLoreUserDirectory::Save() const
{
	if (CacheFile.IsEmpty())
	{
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Items;
	for (const TPair<FString, FEntry>& Pair : EntryById)
	{
		TSharedRef<FJsonObject> User = MakeShared<FJsonObject>();
		User->SetStringField(TEXT("id"), Pair.Key);
		User->SetStringField(TEXT("login"), Pair.Value.Login);
		User->SetStringField(TEXT("name"), Pair.Value.Name);
		Items.Add(MakeShared<FJsonValueObject>(User));
	}
	TArray<TSharedPtr<FJsonValue>> Recent;
	for (const TSharedPtr<FUserData>& User : RecentUsers)
	{
		Recent.Add(MakeShared<FJsonValueString>(User->Username));
	}
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("users"), Items);
	Root->SetArrayField(TEXT("recent"), Recent);

	FString Text;
	if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text)) || !FFileHelper::SaveStringToFile(Text, *CacheFile))
	{
		UE_LOGF(LogSubmitToolDebug, Warning, "Lore: could not write the user cache %ls.", *CacheFile);
	}
}
