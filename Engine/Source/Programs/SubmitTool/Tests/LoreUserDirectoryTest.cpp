// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers FLoreUserDirectory against a fake Lore Web API transport: login patterns, roster parsing, the
// roster / login lookup flow, the disk cache and the typed login check.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "LoreFakes.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/LoreUserDirectory.h"
#include "Lore/LoreWebApi.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Parameters/SubmitToolParameters.h"

namespace LoreUserDirectoryTestHelpers
{
	using LoreTestFakes::FFakeLoreWebApiAccess;
	using LoreTestFakes::FFakeLoreWebApiTransport;

	const TCHAR* RepositoryId = TEXT("0123456789abcdef0123456789abcdef");
	// As the fake transport records them: the last URL segment.
	const TCHAR* ListMethod = TEXT("ListChangeRequests");
	const TCHAR* GetUsersMethod = TEXT("GetUsers");
	const TCHAR* FindUserMethod = TEXT("FindUser");

	FString AliceId() { return FString::ChrN(32, TEXT('a')); }
	FString BobId() { return FString::ChrN(32, TEXT('b')); }
	FString CarolId() { return FString::ChrN(32, TEXT('c')); }

	FLoreParameters MakeParameters(const TCHAR* InPattern = TEXT("{first}.{last}"), int32 InPages = 5)
	{
		FLoreParameters Parameters;
		Parameters.WebApiUrl = TEXT("https://web-api.example.com/rpc");
		Parameters.RepositoryId = RepositoryId;
		Parameters.UserLoginPattern = InPattern;
		Parameters.UserRosterPages = InPages;
		return Parameters;
	}

	// One change request of a ListChangeRequests answer, with only the fields the roster reads.
	FString RosterEntry(const FString& InAuthorId, const TArray<FString>& InReviewerIds)
	{
		TArray<FString> Reviewers;
		for (const FString& Id : InReviewerIds)
		{
			Reviewers.Add(FString::Printf(TEXT("{\"userId\": \"%s\", \"status\": \"REVIEWER_STATUS_PENDING\"}"), *Id));
		}
		return FString::Printf(TEXT("{\"id\": \"cr\", \"sequence\": \"1\", \"authorUserId\": \"%s\", \"reviewers\": [%s]}"), *InAuthorId, *FString::Join(Reviewers, TEXT(", ")));
	}

	FString RosterPage(const TArray<FString>& InEntries, const TCHAR* InNextPageToken = nullptr)
	{
		const FString Next = InNextPageToken != nullptr ? FString::Printf(TEXT(", \"nextPageToken\": \"%s\""), InNextPageToken) : FString();
		return FString::Printf(TEXT("{\"changeRequests\": [%s]%s}"), *FString::Join(InEntries, TEXT(", ")), *Next);
	}

	FString UsersJson(const TArray<TPair<FString, FString>>& InUsers)
	{
		TArray<FString> Items;
		for (const TPair<FString, FString>& User : InUsers)
		{
			Items.Add(FString::Printf(TEXT("{\"id\": \"%s\", \"displayName\": \"%s\", \"username\": \"\"}"), *User.Key, *User.Value));
		}
		return FString::Printf(TEXT("{\"users\": [%s]}"), *FString::Join(Items, TEXT(", ")));
	}

	FString FoundJson(const FString& InId, const TCHAR* InName = TEXT("Found Person"))
	{
		return FString::Printf(TEXT("{\"users\": [{\"id\": \"%s\", \"displayName\": \"%s\"}]}"), *InId, InName);
	}

	TArray<FString> Logins(const TArray<TSharedPtr<FUserData>>& InUsers)
	{
		TArray<FString> Result;
		for (const TSharedPtr<FUserData>& User : InUsers)
		{
			Result.Add(User->Username);
		}
		return Result;
	}

	FString TempCacheFile()
	{
		return FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("LoreUserDirectoryTest"), TEXT(".json"));
	}

	struct FHarness
	{
		explicit FHarness(const FLoreParameters& InParameters, const FString& InCacheFile = FString())
			: Transport(MakeShared<FFakeLoreWebApiTransport>())
			, Access(FFakeLoreWebApiAccess::Make(FString::ChrN(32, TEXT('1')), {}))
			, Directory(InParameters, Transport, FFakeLoreWebApiAccess::MakeResolver(Access), InCacheFile)
		{
		}

		TArray<FString> GetUsers()
		{
			TArray<FString> Result;
			bAnswered = false;
			Directory.GetUsers([this, &Result](const TArray<TSharedPtr<FUserData>>& InUsers)
			{
				bAnswered = true;
				Result = Logins(InUsers);
			});
			return Result;
		}

		TSharedRef<FFakeLoreWebApiTransport> Transport;
		TSharedRef<FFakeLoreWebApiAccess> Access;
		FLoreUserDirectory Directory;
		bool bAnswered = false;
	};
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::Logins come from the display name pattern", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;
	CHECK_EQUALS_SENSITIVE(TEXT("first.last"), FLoreUserDirectory::MakeLogin(TEXT("{first}.{last}"), TEXT("Alice Example")), FString(TEXT("alice.example")));
	CHECK_EQUALS_SENSITIVE(TEXT("middle names dropped"), FLoreUserDirectory::MakeLogin(TEXT("{first}.{last}"), TEXT("  Bob  Middle Builder ")), FString(TEXT("bob.builder")));
	CHECK_EQUALS_SENSITIVE(TEXT("first only"), FLoreUserDirectory::MakeLogin(TEXT("{first}"), TEXT("Carol")), FString(TEXT("carol")));
	CHECK_EQUALS(TEXT("one word for two placeholders"), FLoreUserDirectory::MakeLogin(TEXT("{first}.{last}"), TEXT("Carol")).IsEmpty(), true);
	CHECK_EQUALS(TEXT("non-ASCII letter"), FLoreUserDirectory::MakeLogin(TEXT("{first}.{last}"), TEXT("Jos\u00E9 Example")).IsEmpty(), true);
	CHECK_EQUALS(TEXT("not login shaped"), FLoreUserDirectory::MakeLogin(TEXT("{first}.{last}"), TEXT("Dan O'Brien")).IsEmpty(), true);
	CHECK_EQUALS(TEXT("empty pattern"), FLoreUserDirectory::MakeLogin(TEXT(""), TEXT("Alice Example")).IsEmpty(), true);
	CHECK_EQUALS(TEXT("empty name"), FLoreUserDirectory::MakeLogin(TEXT("{first}.{last}"), TEXT(" ")).IsEmpty(), true);
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::Roster requests and answers parse", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;

	const TSharedRef<FJsonObject> First = FLoreUserDirectory::BuildRosterRequest(RepositoryId, FString());
	CHECK_EQUALS(TEXT("first page has no token"), First->HasField(TEXT("pageToken")), false);
	CHECK_EQUALS_SENSITIVE(TEXT("order"), First->GetStringField(TEXT("orderBy")), FString(TEXT("CHANGE_REQUEST_ORDER_UPDATE_TIME")));
	CHECK_EQUALS(TEXT("newest first"), First->GetBoolField(TEXT("descending")), true);
	CHECK_EQUALS(TEXT("page size"), static_cast<int32>(First->GetNumberField(TEXT("pageSize"))), FLoreUserDirectory::RosterPageSize);
	CHECK_EQUALS_SENSITIVE(TEXT("page token"), FLoreUserDirectory::BuildRosterRequest(RepositoryId, TEXT("next"))->GetStringField(TEXT("pageToken")), FString(TEXT("next")));
	CHECK_EQUALS(TEXT("get users ids"), FLoreUserDirectory::BuildGetUsersRequest(RepositoryId, { AliceId(), BobId() })->GetArrayField(TEXT("ids")).Num(), 2);

	TArray<FString> Ids;
	const FString Page = RosterPage({ RosterEntry(AliceId(), { BobId(), AliceId() }), RosterEntry(TEXT("service-account"), { CarolId().ToUpper() }) }, TEXT("token-2"));
	const FString Next = FLoreUserDirectory::ParseRosterPage(FLoreWebApiClient::ParseResponse({ true, 200, Page }).Json, Ids);
	CHECK_EQUALS_SENSITIVE(TEXT("next token"), Next, FString(TEXT("token-2")));
	REQUIRE(Ids.Num() == 3);
	CHECK_EQUALS_SENSITIVE(TEXT("ids lower case"), Ids.Last(), CarolId());
	CHECK_EQUALS(TEXT("last page"), FLoreUserDirectory::ParseRosterPage(FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{}") }).Json, Ids).IsEmpty(), true);

	const TMap<FString, FString> Names = FLoreUserDirectory::ParseUserNames(FLoreWebApiClient::ParseResponse({ true, 200, UsersJson({ { AliceId(), TEXT("Alice Example") } }) }).Json);
	CHECK_EQUALS_SENSITIVE(TEXT("name"), Names.FindRef(AliceId()), FString(TEXT("Alice Example")));

	FString Name;
	CHECK_EQUALS_SENSITIVE(TEXT("found id"), FCrowdReviewService::ParseFoundUserId(FLoreWebApiClient::ParseResponse({ true, 200, FoundJson(BobId(), TEXT("Bob Builder")) }).Json, &Name), BobId());
	CHECK_EQUALS_SENSITIVE(TEXT("found name"), Name, FString(TEXT("Bob Builder")));
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::Roster keeps the logins FindUser confirms", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;
	const FLoreParameters Parameters = MakeParameters(TEXT("{first}.{last}"), 2);
	FHarness Harness(Parameters);

	Harness.Transport->Queue(200, RosterPage({ RosterEntry(AliceId(), { BobId() }) }, TEXT("page-2")));
	Harness.Transport->Queue(200, RosterPage({ RosterEntry(CarolId(), {}) }, TEXT("page-3")));
	Harness.Transport->Queue(200, UsersJson({ { AliceId(), TEXT("Alice Example") }, { BobId(), TEXT("Bob Builder") }, { CarolId(), TEXT("Carol") } }));
	Harness.Transport->Queue(200, FoundJson(AliceId()));
	// Someone else has the login made from Bob's name.
	Harness.Transport->Queue(200, FoundJson(CarolId()));

	const TArray<FString> Users = Harness.GetUsers();
	CHECK_EQUALS(TEXT("answered"), Harness.bAnswered, true);
	CHECK_EQUALS(TEXT("only the confirmed login"), Users, TArray<FString>({ TEXT("alice.example") }));
	CHECK_EQUALS(TEXT("requests"), Harness.Transport->Methods(), TArray<FString>({ ListMethod, ListMethod, GetUsersMethod, FindUserMethod, FindUserMethod }));
	REQUIRE(Harness.Transport->Calls.Num() == 5);
	REQUIRE(Harness.Directory.FindKnownUser(TEXT("Alice.Example")) != nullptr);
	CHECK_EQUALS_SENSITIVE(TEXT("second page token"), Harness.Transport->StringField(1, TEXT("pageToken")), FString(TEXT("page-2")));
	CHECK_EQUALS_SENSITIVE(TEXT("candidate login"), Harness.Transport->StringField(3, TEXT("username")), FString(TEXT("alice.example")));
	CHECK_EQUALS_SENSITIVE(TEXT("token sent"), Harness.Transport->Calls[0].Token, FString(TEXT("test-token")));
	CHECK_EQUALS_SENSITIVE(TEXT("display name kept"), Harness.Directory.FindKnownUser(TEXT("Alice.Example"))->Name, FString(TEXT("Alice Example")));
	CHECK_EQUALS_SENSITIVE(TEXT("id to login"), Harness.Directory.FindKnownLogin(AliceId()), FString(TEXT("alice.example")));

	const int32 Requests = Harness.Transport->Calls.Num();
	CHECK_EQUALS(TEXT("read once"), Harness.GetUsers(), Users);
	CHECK_EQUALS(TEXT("no more requests"), Harness.Transport->Calls.Num(), Requests);
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::Cache keeps users and misses", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	const FString CacheFile = TempCacheFile();
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*CacheFile, false, true, true); };

	{
		FHarness Harness(Parameters, CacheFile);
		Harness.Transport->Queue(200, RosterPage({ RosterEntry(AliceId(), { BobId() }) }));
		Harness.Transport->Queue(200, UsersJson({ { AliceId(), TEXT("Alice Example") }, { BobId(), TEXT("Bob Builder") } }));
		Harness.Transport->Queue(200, FoundJson(AliceId()));
		Harness.Transport->Queue(200, TEXT("{}"));
		Harness.GetUsers();
		Harness.Directory.AddRecentUser(Harness.Directory.FindKnownUser(TEXT("alice.example")));
	}

	{
		FHarness Harness(Parameters, CacheFile);
		CHECK_EQUALS(TEXT("known from the cache"), Logins(Harness.Directory.GetKnownUsers()), TArray<FString>({ TEXT("alice.example") }));
		CHECK_EQUALS(TEXT("recent from the cache"), Logins(Harness.Directory.GetRecentUsers()), TArray<FString>({ TEXT("alice.example") }));
		REQUIRE(Harness.Directory.GetRecentUsers().Num() == 1);
		CHECK_EQUALS(TEXT("same pointer as the known user"), Harness.Directory.GetRecentUsers()[0] == Harness.Directory.FindKnownUser(TEXT("alice.example")), true);

		// The miss keeps its name, so only GetUsers runs; no FindUser for an unchanged name.
		Harness.Transport->Queue(200, RosterPage({ RosterEntry(AliceId(), { BobId() }) }));
		Harness.Transport->Queue(200, UsersJson({ { BobId(), TEXT("Bob Builder") } }));
		Harness.GetUsers();
		CHECK_EQUALS(TEXT("miss not retried"), Harness.Transport->Methods(), TArray<FString>({ ListMethod, GetUsersMethod }));
	}

	{
		FHarness Harness(Parameters, CacheFile);
		Harness.Transport->Queue(200, RosterPage({ RosterEntry(BobId(), {}) }));
		Harness.Transport->Queue(200, UsersJson({ { BobId(), TEXT("Robert Builder") } }));
		Harness.Transport->Queue(200, FoundJson(BobId()));
		CHECK_EQUALS(TEXT("renamed miss retried"), Harness.GetUsers(), TArray<FString>({ TEXT("alice.example"), TEXT("robert.builder") }));
		CHECK_EQUALS(TEXT("retry requests"), Harness.Transport->Methods(), TArray<FString>({ ListMethod, GetUsersMethod, FindUserMethod }));
	}
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::Typed logins are checked", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;
	const FLoreParameters Parameters = MakeParameters(TEXT(""));
	FHarness Harness(Parameters);

	TSharedPtr<FUserData> Found;
	bool bAnswered = false;
	const auto Find = [&](const TCHAR* InLogin)
	{
		bAnswered = false;
		Found.Reset();
		Harness.Directory.FindUserByLogin(InLogin, [&](TSharedPtr<FUserData> InUser) { bAnswered = true; Found = InUser; });
	};

	Harness.Transport->Queue(200, FoundJson(CarolId(), TEXT("Carol Example")));
	Find(TEXT(" @carol.example "));
	CHECK_EQUALS(TEXT("answered"), bAnswered, true);
	CHECK_EQUALS_SENSITIVE(TEXT("login sent without decoration"), Harness.Transport->StringField(0, TEXT("username")), FString(TEXT("carol.example")));
	CHECK_EQUALS_SENSITIVE(TEXT("found login"), Found.IsValid() ? Found->Username : FString(), FString(TEXT("carol.example")));
	CHECK_EQUALS_SENSITIVE(TEXT("found name"), Found.IsValid() ? Found->Name : FString(), FString(TEXT("Carol Example")));
	CHECK_EQUALS_SENSITIVE(TEXT("id to login"), Harness.Directory.FindKnownLogin(CarolId()), FString(TEXT("carol.example")));

	Find(TEXT("Carol.Example"));
	CHECK_EQUALS(TEXT("known login, no request"), Harness.Transport->Calls.Num(), 1);
	CHECK_EQUALS(TEXT("same user"), Found == Harness.Directory.FindKnownUser(TEXT("carol.example")), true);

	Harness.Transport->Queue(200, TEXT("{}"));
	Find(TEXT("nobody.here"));
	CHECK_EQUALS(TEXT("miss answered"), bAnswered, true);
	CHECK_EQUALS(TEXT("miss is null"), Found.IsValid(), false);
	CHECK_EQUALS(TEXT("miss not listed"), Harness.Directory.GetKnownUsers().Num(), 1);

	Harness.Transport->QueueDisconnected();
	Find(TEXT("dan.example"));
	CHECK_EQUALS(TEXT("failure is null"), Found.IsValid(), false);

	Find(TEXT("@"));
	CHECK_EQUALS(TEXT("empty login, no request"), Harness.Transport->Calls.Num(), 3);
	CHECK_EQUALS(TEXT("empty login answered"), bAnswered, true);
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::Without a token or pattern nothing is looked up", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;
	{
		const FLoreParameters Parameters = MakeParameters();
		FHarness Harness(Parameters);
		Harness.Access->Access.Token.Reset();
		CHECK_EQUALS(TEXT("no token, empty"), Harness.GetUsers().Num(), 0);
		CHECK_EQUALS(TEXT("no token, answered"), Harness.bAnswered, true);
		CHECK_EQUALS(TEXT("no token, no request"), Harness.Transport->Calls.Num(), 0);
	}
	{
		const FLoreParameters Parameters = MakeParameters(TEXT(""));
		FHarness Harness(Parameters);
		Harness.Transport->Queue(200, RosterPage({ RosterEntry(AliceId(), {}) }));
		Harness.GetUsers();
		CHECK_EQUALS(TEXT("no pattern, roster only"), Harness.Transport->Methods(), TArray<FString>({ ListMethod }));
	}
	{
		const FLoreParameters Parameters = MakeParameters(TEXT("{first}.{last}"), 0);
		FHarness Harness(Parameters);
		Harness.GetUsers();
		CHECK_EQUALS(TEXT("no pages, answered"), Harness.bAnswered, true);
		CHECK_EQUALS(TEXT("no pages, no request"), Harness.Transport->Calls.Num(), 0);
	}
	{
		const FLoreParameters Parameters = MakeParameters();
		FHarness Harness(Parameters);
		Harness.Transport->QueueDisconnected();
		CHECK_EQUALS(TEXT("failed roster answers"), Harness.GetUsers().Num(), 0);
		CHECK_EQUALS(TEXT("failed roster, answered"), Harness.bAnswered, true);
	}
}

GROUP_TEST_CASE("LoreUserDirectory", "SubmitTool::Lore::UserDirectory::A late access answer after destruction is dropped", "[SubmitTool][Lore]")
{
	using namespace LoreUserDirectoryTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	const TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
	const TSharedRef<FFakeLoreWebApiAccess> Access = FFakeLoreWebApiAccess::Make(FString::ChrN(32, TEXT('1')), {});
	Access->bDefer = true;
	bool bAnswered = false;
	{
		FLoreUserDirectory Directory(Parameters, Transport, FFakeLoreWebApiAccess::MakeResolver(Access), FString());
		Directory.GetUsers([&bAnswered](const TArray<TSharedPtr<FUserData>>&) { bAnswered = true; });
	}
	CHECK_EQUALS(TEXT("access answered late"), Access->CompleteNext(), true);
	CHECK_EQUALS(TEXT("no callback"), bAnswered, false);
	CHECK_EQUALS(TEXT("no request"), Transport->Calls.Num(), 0);
}

#endif // WITH_LOW_LEVEL_TESTS
