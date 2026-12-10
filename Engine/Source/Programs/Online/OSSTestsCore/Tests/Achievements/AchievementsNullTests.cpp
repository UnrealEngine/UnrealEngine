// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestDriver.h"
#include "TestUtilities.h"

#include "OnlineSubsystemCatchHelper.h"

#include "Interfaces/OnlineIdentityInterface.h"
#include "Helpers/Identity/IdentityGetUniquePlayerIdHelper.h"
#include "Helpers/Achievements/AchievementsQueryAchievementsHelper.h"
#include "Helpers/Achievements/AchievementsQueryAchievementDescriptionsHelper.h"
#include "Helpers/Achievements/AchievementsNullHelper.h"
#include "Misc/Guid.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

// Null-only value and negative checks. Expected values come from the [OnlineSubsystemNull] section of the
// OSSTests DefaultEngine.ini (Achievement_0 = EASY, Achievement_1 = null-ach-0). Other services keep the
// completion-only cases in the other Achievements*Tests.cpp files.
// [.NULL] makes these cases Null-exclusive; the GetSubsystem() guard covers configs whose service list has no Null entry.
// The Null subsystem is not recreated between cases, so "never queried" negatives use a made-up user id
// that no case logs in or queries, rather than relying on case order. The QueryAchievements values case queries
// logged-in local user 0 and never writes. Null gives every local user the same stable id, so the WriteAchievements
// values case queries and writes a made-up id that is unique per run, never the logged-in users' id.

#define ACHIEVEMENTS_TAG "[suite_achievements]"
#define EG_ACHIEVEMENTS_NULL_TAG ACHIEVEMENTS_TAG "[achievements_null_values][.NULL]"

#define ACHIEVEMENTS_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, ACHIEVEMENTS_TAG __VA_ARGS__)

namespace AchievementsNullTests
{
	static const TCHAR* const EasyId = TEXT("EASY");
	static const TCHAR* const DefaultId = TEXT("null-ach-0");
	static const TCHAR* const UnknownAchievementId = TEXT("osstests-unknown-achievement");
	static const TCHAR* const NeverQueriedUserId = TEXT("osstests-never-queried-user");

	static const FOnlineAchievement* FindAchievement(const TArray<FOnlineAchievement>& Achievements, const TCHAR* Id)
	{
		return Achievements.FindByPredicate([Id](const FOnlineAchievement& Achievement) { return Achievement.Id.Equals(Id, ESearchCase::CaseSensitive); });
	}

	static FUniqueNetIdPtr CreateMadeUpUserId(IOnlineSubsystem* OnlineSubsystem, const TCHAR* Id)
	{
		IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
		REQUIRE(Identity != nullptr);
		FUniqueNetIdPtr UserId = Identity->CreateUniquePlayerId(FString(Id));
		REQUIRE(UserId.IsValid());
		return UserId;
	}

	// Positive control for the "never queried" negatives: proves the Null achievements config loaded, so a NotFound
	// below comes from the missing query and not from an empty config.
	static void RequireConfigLoadedForLocalUser(IOnlineSubsystem* OnlineSubsystem)
	{
		IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
		REQUIRE(Identity != nullptr);
		IOnlineAchievementsPtr Achievements = OnlineSubsystem->GetAchievementsInterface();
		REQUIRE(Achievements != nullptr);

		FUniqueNetIdPtr LocalUserId = Identity->GetUniquePlayerId(0);
		REQUIRE(LocalUserId.IsValid());

		// Null completes QueryAchievements synchronously; count the calls to prove it.
		TSharedRef<int32> NumCompletions = MakeShared<int32>(0);
		TSharedRef<bool> bQuerySucceeded = MakeShared<bool>(false);
		Achievements->QueryAchievements(*LocalUserId, FOnQueryAchievementsCompleteDelegate::CreateLambda([NumCompletions, bQuerySucceeded](const FUniqueNetId&, const bool bWasSuccessful)
			{
				++(*NumCompletions);
				*bQuerySucceeded = bWasSuccessful;
			}));
		REQUIRE(*NumCompletions == 1);
		REQUIRE(*bQuerySucceeded);

		FOnlineAchievement Easy;
		REQUIRE(Achievements->GetCachedAchievement(*LocalUserId, EasyId, Easy) == EOnlineCachedResult::Success);
	}
}

#define ACHIEVEMENTS_REQUIRE_NULL() \
	if (!GetSubsystem().Equals(TEXT("NULL"), ESearchCase::IgnoreCase)) \
	{ \
		SKIP("Null-only: expected values come from the [OnlineSubsystemNull] config"); \
	}

ACHIEVEMENTS_TEST_CASE("Verify Achievements QueryAchievements on Null caches the configured achievements at 0 progress and GetCachedAchievement rejects an unknown id", EG_ACHIEVEMENTS_NULL_TAG "[queryachievements][getcachedachievements][getcachedachievement]")
{
	ACHIEVEMENTS_REQUIRE_NULL();
	using namespace AchievementsNullTests;

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;
	bool bLogout = true;
	bool bWaitBeforeLogout = true;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUserId](FUniqueNetIdPtr InUserId) {LocalUserId = InUserId; })
		.EmplaceStep<FAchievementsQueryAchievementsStep>(&LocalUserId)
		.EmplaceLambda([&LocalUserId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineAchievementsPtr Achievements = OnlineSubsystem->GetAchievementsInterface();
				REQUIRE(Achievements != nullptr);
				REQUIRE(LocalUserId.IsValid());

				TArray<FOnlineAchievement> Cached;
				CHECK(Achievements->GetCachedAchievements(*LocalUserId, Cached) == EOnlineCachedResult::Success);
				CAPTURE(Cached.Num());

				for (const TCHAR* Id : { EasyId, DefaultId })
				{
					const FString ExpectedId(Id);
					CAPTURE(ExpectedId);
					const FOnlineAchievement* Found = FindAchievement(Cached, Id);
					REQUIRE(Found != nullptr);
					CHECK(Found->Progress == 0.0);
				}
				CHECK(FindAchievement(Cached, UnknownAchievementId) == nullptr);

				FOnlineAchievement Single;
				CHECK(Achievements->GetCachedAchievement(*LocalUserId, EasyId, Single) == EOnlineCachedResult::Success);
				CHECK(Single.Id.Equals(EasyId, ESearchCase::CaseSensitive));
				CHECK(Single.Progress == 0.0);

				FOnlineAchievement Unknown;
				CHECK(Achievements->GetCachedAchievement(*LocalUserId, UnknownAchievementId, Unknown) == EOnlineCachedResult::NotFound);
			});

	RunToCompletion(bLogout, bWaitBeforeLogout);
}

ACHIEVEMENTS_TEST_CASE("Verify Achievements QueryAchievementDescriptions on Null caches the configured titles and descriptions and rejects an unknown id", EG_ACHIEVEMENTS_NULL_TAG "[queryachievementdescriptions][getcachedachievementdescription]")
{
	ACHIEVEMENTS_REQUIRE_NULL();
	using namespace AchievementsNullTests;

	int32 LocalUserNum = 0;
	FUniqueNetIdPtr LocalUserId = nullptr;
	int32 NumUsersToImplicitLogin = 1;
	bool bLogout = true;
	bool bWaitBeforeLogout = true;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceStep<FIdentityGetUniquePlayerIdStep>(LocalUserNum, [&LocalUserId](FUniqueNetIdPtr InUserId) {LocalUserId = InUserId; })
		.EmplaceStep<FAchievementsQueryAchievementDescriptionsStep>(&LocalUserId)
		.EmplaceLambda([](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineAchievementsPtr Achievements = OnlineSubsystem->GetAchievementsInterface();
				REQUIRE(Achievements != nullptr);

				FOnlineAchievementDesc Easy;
				REQUIRE(Achievements->GetCachedAchievementDescription(EasyId, Easy) == EOnlineCachedResult::Success);
				CHECK(Easy.Title.ToString().Equals(TEXT("Easy achivement"), ESearchCase::CaseSensitive));
				CHECK(Easy.LockedDesc.ToString().Equals(TEXT("Easy achivement"), ESearchCase::CaseSensitive));
				CHECK(Easy.UnlockedDesc.ToString().Equals(TEXT("Easy achivement"), ESearchCase::CaseSensitive));
				CHECK_FALSE(Easy.bIsHidden);

				FOnlineAchievementDesc Default;
				REQUIRE(Achievements->GetCachedAchievementDescription(DefaultId, Default) == EOnlineCachedResult::Success);
				CHECK(Default.Title.ToString().Equals(TEXT("Default achivement"), ESearchCase::CaseSensitive));
				CHECK(Default.LockedDesc.ToString().Equals(TEXT("Default achivement"), ESearchCase::CaseSensitive));
				CHECK(Default.UnlockedDesc.ToString().Equals(TEXT("Default achivement"), ESearchCase::CaseSensitive));
				CHECK(Default.bIsHidden);

				FOnlineAchievementDesc Unknown;
				CHECK(Achievements->GetCachedAchievementDescription(UnknownAchievementId, Unknown) == EOnlineCachedResult::NotFound);
			});

	RunToCompletion(bLogout, bWaitBeforeLogout);
}

ACHIEVEMENTS_TEST_CASE("Verify Achievements GetCachedAchievement and GetCachedAchievements on Null return NotFound for a user whose achievements were never queried", EG_ACHIEVEMENTS_NULL_TAG "[getcachedachievements][getcachedachievement]")
{
	ACHIEVEMENTS_REQUIRE_NULL();
	using namespace AchievementsNullTests;

	int32 NumUsersToImplicitLogin = 1;
	bool bLogout = true;
	bool bWaitBeforeLogout = true;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceLambda([](IOnlineSubsystem* OnlineSubsystem)
			{
				RequireConfigLoadedForLocalUser(OnlineSubsystem);

				IOnlineAchievementsPtr Achievements = OnlineSubsystem->GetAchievementsInterface();
				REQUIRE(Achievements != nullptr);

				FUniqueNetIdPtr NeverQueriedUser = CreateMadeUpUserId(OnlineSubsystem, NeverQueriedUserId);

				TArray<FOnlineAchievement> Cached;
				CHECK(Achievements->GetCachedAchievements(*NeverQueriedUser, Cached) == EOnlineCachedResult::NotFound);
				CHECK(Cached.IsEmpty());

				FOnlineAchievement Single;
				CHECK(Achievements->GetCachedAchievement(*NeverQueriedUser, EasyId, Single) == EOnlineCachedResult::NotFound);
			});

	RunToCompletion(bLogout, bWaitBeforeLogout);
}

ACHIEVEMENTS_TEST_CASE("Verify Achievements WriteAchievements on Null succeeds, fires OnAchievementUnlocked once and leaves cached progress unchanged", EG_ACHIEVEMENTS_NULL_TAG "[writeachievements]")
{
	ACHIEVEMENTS_REQUIRE_NULL();
	using namespace AchievementsNullTests;

	FUniqueNetIdPtr LocalUserId = nullptr;
	FOnlineAchievementsWriteRef WriteObject = MakeShared<FOnlineAchievementsWrite>();
	WriteObject->Properties.Emplace(EasyId, 1);

	// Made-up per-run id: Null gives every local user the same stable id, and Null Query/Write don't check login.
	const FString PerRunUserId = FString::Printf(TEXT("osstests-write-user-%s"), *FGuid::NewGuid().ToString());
	int32 NumUsersToImplicitLogin = 1;
	bool bLogout = true;
	bool bWaitBeforeLogout = true;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceLambda([&LocalUserId, &PerRunUserId](IOnlineSubsystem* OnlineSubsystem)
			{
				LocalUserId = CreateMadeUpUserId(OnlineSubsystem, *PerRunUserId);
			})
		.EmplaceStep<FAchievementsQueryAchievementsStep>(&LocalUserId)
		.EmplaceLambda([&LocalUserId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineAchievementsPtr Achievements = OnlineSubsystem->GetAchievementsInterface();
				REQUIRE(Achievements != nullptr);
				FOnlineAchievement Before;
				REQUIRE(Achievements->GetCachedAchievement(*LocalUserId, EasyId, Before) == EOnlineCachedResult::Success);
				CHECK(Before.Progress == 0.0);
			})
		.EmplaceStep<FAchievementsNullWriteAchievementsStep>(&LocalUserId, WriteObject, true, EOnlineAsyncTaskState::Done, FString(EasyId), 1)
		.EmplaceLambda([&LocalUserId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineAchievementsPtr Achievements = OnlineSubsystem->GetAchievementsInterface();
				REQUIRE(Achievements != nullptr);
				FOnlineAchievement After;
				REQUIRE(Achievements->GetCachedAchievement(*LocalUserId, EasyId, After) == EOnlineCachedResult::Success);
				// Pins current OnlineSubsystemNull behaviour (OnlineAchievementsInterfaceNull.cpp:43-56: WriteAchievements only fires OnAchievementUnlocked and never sets Progress to 100); open question for the subsystem owner. The write targets a made-up per-run id, so the QueryAchievements values case's Progress == 0 check is unaffected when it is fixed.
				CHECK(After.Progress == 0.0);
			});

	RunToCompletion(bLogout, bWaitBeforeLogout);
}

ACHIEVEMENTS_TEST_CASE("Verify Achievements WriteAchievements on Null fails for a user whose achievements were never queried", EG_ACHIEVEMENTS_NULL_TAG "[writeachievements]")
{
	ACHIEVEMENTS_REQUIRE_NULL();
	using namespace AchievementsNullTests;

	FUniqueNetIdPtr NeverQueriedUser = nullptr;
	FOnlineAchievementsWriteRef WriteObject = MakeShared<FOnlineAchievementsWrite>();
	WriteObject->Properties.Emplace(EasyId, 1);

	int32 NumUsersToImplicitLogin = 1;
	bool bLogout = true;
	bool bWaitBeforeLogout = true;

	GetLoginPipeline(NumUsersToImplicitLogin)
		.EmplaceLambda([&NeverQueriedUser](IOnlineSubsystem* OnlineSubsystem)
			{
				RequireConfigLoadedForLocalUser(OnlineSubsystem);
				NeverQueriedUser = CreateMadeUpUserId(OnlineSubsystem, NeverQueriedUserId);
			})
		.EmplaceStep<FAchievementsNullWriteAchievementsStep>(&NeverQueriedUser, WriteObject, false, EOnlineAsyncTaskState::Failed, FString(EasyId), 0);

	RunToCompletion(bLogout, bWaitBeforeLogout);
}

#undef ACHIEVEMENTS_REQUIRE_NULL

#endif // PLATFORM_DESKTOP
