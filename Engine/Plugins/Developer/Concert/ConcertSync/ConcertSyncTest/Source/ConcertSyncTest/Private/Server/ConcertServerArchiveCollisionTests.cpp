// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/Count.h"
#include "ConcertMessageData.h"
#include "ConcertServerSettings.h"
#include "HAL/FileManager.h"
#include "IConcertServer.h"
#include "IConcertServerEventSink.h"
#include "IConcertServerModule.h"
#include "IConcertSession.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Timespan.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ConcertSyncTests::ArchiveCollision
{
	static const TCHAR* MarkerFilename = TEXT("ArchiveOwner.txt");

	/** Minimal event sink: archiving writes a marker file (holding the owner name) in the archive directory so the tests can check whether an archive was deleted. */
	class FArchiveTestEventSink final : public IConcertServerEventSink
	{
	public:
		/** (Archive name, archive root directory) for each archive created by the server, in order. */
		TArray<TPair<FString, FString>> Archives;

		virtual void GetSessionsFromPath(const IConcertServer& InServer, const FString& InPath, TArray<FConcertSessionInfo>& OutSessionInfos, TArray<FDateTime>* OutSessionCreationTimes = nullptr) override {}
		virtual bool OnLiveSessionCreated(const IConcertServer& InServer, TSharedRef<IConcertServerSession> InLiveSession, const FInternalLiveSessionCreationParams& AdditionalParams) override
		{
			// Like the sync server, populate the session working directory: the server finds a live session's repository by its directory.
			return IFileManager::Get().MakeDirectory(*InLiveSession->GetSessionWorkingDirectory(), /*Tree*/true);
		}
		virtual void OnLiveSessionDestroyed(const IConcertServer& InServer, TSharedRef<IConcertServerSession> InLiveSession) override {}
		virtual bool OnArchivedSessionCreated(const IConcertServer& InServer, const FString& InArchivedSessionRoot, const FConcertSessionInfo& InArchivedSessionInfo) override { return true; }
		virtual void OnArchivedSessionDestroyed(const IConcertServer& InServer, const FGuid& InArchivedSessionId) override {}
		virtual bool ArchiveSession(const IConcertServer& InServer, TSharedRef<IConcertServerSession> InLiveSession, const FString& InArchivedSessionRoot, const FConcertSessionInfo& InArchivedSessionInfo, const FConcertSessionFilter& InSessionFilter) override
		{
			Archives.Emplace(InArchivedSessionInfo.SessionName, InArchivedSessionRoot);
			return FFileHelper::SaveStringToFile(InArchivedSessionInfo.OwnerUserName, *(InArchivedSessionRoot / MarkerFilename));
		}
		virtual bool ArchiveSession(const IConcertServer& InServer, const FString& InLiveSessionWorkingDir, const FString& InArchivedSessionRoot, const FConcertSessionInfo& InArchivedSessionInfo, const FConcertSessionFilter& InSessionFilter) override { return false; }
		virtual bool CopySession(const IConcertServer& InServer, TSharedRef<IConcertServerSession> InLiveSession, const FString& NewSessionRoot, const FConcertSessionFilter& InSessionFilter) override { return false; }
		virtual bool ExportSession(const IConcertServer& InServer, const FGuid& InSessionId, const FString& DestDir, const FConcertSessionFilter& InSessionFilter, bool bAnonymizeData) override { return false; }
		virtual bool RestoreSession(const IConcertServer& InServer, const FGuid& InArchivedSessionId, const FString& InLiveSessionRoot, const FConcertSessionInfo& InLiveSessionInfo, const FConcertSessionFilter& InSessionFilter) override { return false; }
		virtual bool GetUnmutedSessionActivities(const IConcertServer& InServer, const FGuid& SessionId, int64 FromActivityId, int64 ActivityCount, TArray<FConcertSessionSerializedPayload>& OutActivities, TMap<FGuid, FConcertClientInfo>& OutEndpointClientInfoMap, bool bIncludeDetails) override { return false; }
		virtual void OnLiveSessionRenamed(const IConcertServer& InServer, TSharedRef<IConcertServerSession> InLiveSession) override {}
		virtual void OnArchivedSessionRenamed(const IConcertServer& InServer, const FString& InArchivedSessionRoot, const FConcertSessionInfo& InArchivedSessionInfo) override {}
	};

	/** A real Concert server (not started, no admin endpoint) using temporary session directories. */
	class FArchiveTestServer
	{
	public:
		explicit FArchiveTestServer(bool bAllowReplaceOtherOwnersArchives = false)
			: Role(FString::Printf(TEXT("ConcertArchiveCollisionTest_%s"), *FGuid::NewGuid().ToString()))
			, RootDir(FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / Role))
		{
			TStrongObjectPtr<UConcertServerConfig> Config(NewObject<UConcertServerConfig>());
			Config->WorkingDir = RootDir / TEXT("Live");
			Config->ArchiveDir = RootDir / TEXT("Archive");
			Config->bAutoArchiveOnShutdown = true;
			Config->bAutoArchiveOnReboot = false;
			Config->bCleanWorkingDir = false;
			Config->NumSessionsToKeep = -1;
			Config->bEnableFileSharing = false;
			Config->ServerSettings.bIgnoreSessionSettingsRestriction = true; // No version info required to create the test sessions.
			Config->bAllowAutoArchiveToReplaceOtherOwnersArchives = bAllowReplaceOtherOwnersArchives;

			Server = IConcertServerModule::Get().CreateServer(Role, FConcertSessionFilter(), &EventSink);
			Server->Configure(Config.Get());
		}

		~FArchiveTestServer()
		{
			ShutdownServer();
			IFileManager::Get().DeleteDirectory(*RootDir, /*RequireExists*/false, /*Tree*/true);
			IFileManager::Get().DeleteDirectory(*(FPaths::ProjectSavedDir() / Role), /*RequireExists*/false, /*Tree*/true); // Repositories database.
		}

		/** Shutdown the server. Live sessions are auto-archived. */
		void ShutdownServer()
		{
			if (Server)
			{
				Server->Shutdown();
				Server.Reset();
			}
		}

		TSharedPtr<IConcertServerSession> CreateSession(const FString& SessionName, const FString& OwnerUserName, const FString& OwnerDeviceName, const FString& SettingsArchiveNameOverride, FText& OutFailureReason) const
		{
			FConcertSessionInfo SessionInfo = Server->CreateSessionInfo();
			SessionInfo.SessionName = SessionName;
			SessionInfo.OwnerUserName = OwnerUserName;
			SessionInfo.OwnerDeviceName = OwnerDeviceName;
			SessionInfo.Settings.ArchiveNameOverride = SettingsArchiveNameOverride;
			return Server->CreateSession(SessionInfo, OutFailureReason);
		}

		/** Returns the root directory of the first archive created with the specified name, or an empty string. */
		FString FindArchiveRoot(const FString& ArchiveName) const
		{
			const TPair<FString, FString>* Archive = EventSink.Archives.FindByPredicate([&ArchiveName](const TPair<FString, FString>& Candidate) { return Candidate.Key == ArchiveName; });
			return Archive ? Archive->Value : FString();
		}

		/** Returns the root directory of the last archive created with the specified name, or an empty string. */
		FString FindLastArchiveRoot(const FString& ArchiveName) const
		{
			const int32 Index = EventSink.Archives.FindLastByPredicate([&ArchiveName](const TPair<FString, FString>& Candidate) { return Candidate.Key == ArchiveName; });
			return Index != INDEX_NONE ? EventSink.Archives[Index].Value : FString();
		}

		int32 CountArchivesNamed(const FString& ArchiveName) const
		{
			return static_cast<int32>(Algo::CountIf(EventSink.Archives, [&ArchiveName](const TPair<FString, FString>& Candidate) { return Candidate.Key == ArchiveName; }));
		}

		const FString Role;
		const FString RootDir;
		FArchiveTestEventSink EventSink;
		IConcertServerPtr Server;
	};

	static const FString VictimUser = TEXT("Victim");
	static const FString VictimDevice = TEXT("VictimDevice");
	static const FString AttackerUser = TEXT("Attacker");
	static const FString AttackerDevice = TEXT("AttackerDevice");
	static const FString VictimArchiveName = TEXT("VictimArchive");

	static FString ReadMarker(const FString& ArchiveRoot)
	{
		FString Owner;
		FFileHelper::LoadFileToString(Owner, *(ArchiveRoot / MarkerFilename));
		return Owner;
	}

	/** Creates a session owned by the victim and archives it as VictimArchiveName. Returns the archive ID (invalid on failure). */
	static FGuid CreateVictimArchive(FAutomationTestBase& Test, FArchiveTestServer& TestServer)
	{
		FText FailureReason;
		TSharedPtr<IConcertServerSession> VictimSession = TestServer.CreateSession(TEXT("VictimSession"), VictimUser, VictimDevice, FString(), FailureReason);
		if (!Test.TestTrue(TEXT("Victim session created"), VictimSession.IsValid()))
		{
			return FGuid();
		}

		const FGuid VictimArchiveId = TestServer.Server->ArchiveSession(VictimSession->GetId(), VictimArchiveName, FConcertSessionFilter(), FailureReason);
		Test.TestTrue(TEXT("Victim archive created"), VictimArchiveId.IsValid());

		FText DestroyFailureReason;
		TestServer.Server->DestroySession(VictimSession->GetId(), DestroyFailureReason); // The victim is done with the live session, only the archive remains.
		return VictimArchiveId;
	}

	/**
	 * VLN-11276: An attacker creates a live session whose settings ArchiveNameOverride matches another user's archive, then archives it with an empty
	 * name override (explicit request), then lets the server auto-archive it on shutdown. Neither must delete or replace the victim's archive.
	 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertServerArchiveNameCollisionOtherOwnerTest, "VirtualProduction.Concert.Server.ArchiveNameCollision.OtherOwnerArchiveIsPreserved", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertServerArchiveNameCollisionOtherOwnerTest::RunTest(const FString& Parameters)
	{
		FArchiveTestServer TestServer;

		const FGuid VictimArchiveId = CreateVictimArchive(*this, TestServer);
		const FString VictimArchiveRoot = TestServer.FindArchiveRoot(VictimArchiveName);
		if (!VictimArchiveId.IsValid() || !TestFalse(TEXT("Victim archive root known"), VictimArchiveRoot.IsEmpty()))
		{
			return false;
		}

		FText FailureReason;
		TSharedPtr<IConcertServerSession> AttackerSession = TestServer.CreateSession(TEXT("AttackerSession"), AttackerUser, AttackerDevice, VictimArchiveName, FailureReason);
		if (!TestTrue(TEXT("Attacker session created"), AttackerSession.IsValid()))
		{
			return false;
		}

		// 1) Explicit archive request with an empty name override: the name resolved from the session settings collides and must be rejected.
		AddExpectedMessagePlain(TEXT("an archived session with that name already exists"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FGuid AttackerArchiveId = TestServer.Server->ArchiveSession(AttackerSession->GetId(), FString(), FConcertSessionFilter(), FailureReason);
		TestFalse(TEXT("Archiving with an empty override colliding with another user's archive is rejected"), AttackerArchiveId.IsValid());
		TestFalse(TEXT("A failure reason is provided"), FailureReason.IsEmpty());
		TestEqual(TEXT("Victim archive still registered under its name"), TestServer.Server->GetArchivedSessionIdByName(VictimArchiveName), VictimArchiveId);
		const TOptional<FConcertSessionInfo> VictimArchiveInfo = TestServer.Server->GetArchivedSessionInfo(VictimArchiveId);
		TestTrue(TEXT("Victim archive still owned by the victim"), VictimArchiveInfo.IsSet() && VictimArchiveInfo->OwnerUserName == VictimUser);
		TestEqual(TEXT("Victim archive files intact after the explicit request"), ReadMarker(VictimArchiveRoot), VictimUser);

		// 2) Auto-archive on shutdown (no request involved): must keep the victim archive and archive the attacker session under another name.
		AddExpectedMessagePlain(TEXT("because that archive already exists and may not be replaced"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TestServer.ShutdownServer();
		TestEqual(TEXT("Victim archive files intact after shutdown auto-archive"), ReadMarker(VictimArchiveRoot), VictimUser);
		TestEqual(TEXT("Only the victim's archive was ever named after the colliding name"), TestServer.CountArchivesNamed(VictimArchiveName), 1);
		const TPair<FString, FString>* AttackerArchive = TestServer.EventSink.Archives.FindByPredicate([](const TPair<FString, FString>& Candidate) { return ReadMarker(Candidate.Value) == AttackerUser; });
		TestTrue(TEXT("Attacker session data was archived under a unique name"), AttackerArchive && AttackerArchive->Key.StartsWith(VictimArchiveName + TEXT("_")));
		return true;
	}

	/** Legitimate 'save session as' workflow: the owner of an archive can still have it replaced when its own session is auto-archived under the same name. */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertServerArchiveNameCollisionSameOwnerTest, "VirtualProduction.Concert.Server.ArchiveNameCollision.SameOwnerArchiveIsReplaced", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertServerArchiveNameCollisionSameOwnerTest::RunTest(const FString& Parameters)
	{
		FArchiveTestServer TestServer;

		const FGuid VictimArchiveId = CreateVictimArchive(*this, TestServer);
		const FString FirstArchiveRoot = TestServer.FindArchiveRoot(VictimArchiveName);
		if (!VictimArchiveId.IsValid() || FirstArchiveRoot.IsEmpty())
		{
			return false;
		}

		FText FailureReason;
		TSharedPtr<IConcertServerSession> OwnerSession = TestServer.CreateSession(TEXT("OwnerSession"), VictimUser, VictimDevice, VictimArchiveName, FailureReason);
		if (!TestTrue(TEXT("Owner session created"), OwnerSession.IsValid()))
		{
			return false;
		}

		TestServer.ShutdownServer();
		TestEqual(TEXT("The archive name was reused by its owner"), TestServer.CountArchivesNamed(VictimArchiveName), 2);
		TestFalse(TEXT("The owner's previous archive was replaced"), IFileManager::Get().FileExists(*(FirstArchiveRoot / MarkerFilename)));
		const FString NewArchiveRoot = TestServer.FindLastArchiveRoot(VictimArchiveName);
		TestNotEqual(TEXT("The replacement archive is a new archive"), NewArchiveRoot, FirstArchiveRoot);
		TestEqual(TEXT("The replacement archive holds the owner's session data"), ReadMarker(NewArchiveRoot), VictimUser);
		return true;
	}

	/** A generated (timestamped) archive name was never chosen by anyone: colliding with an existing archive never replaces it, even for the same owner. */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertServerArchiveNameCollisionGeneratedNameTest, "VirtualProduction.Concert.Server.ArchiveNameCollision.GeneratedNameNeverReplaces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertServerArchiveNameCollisionGeneratedNameTest::RunTest(const FString& Parameters)
	{
		FArchiveTestServer TestServer;

		FText FailureReason;
		TSharedPtr<IConcertServerSession> DecoySession = TestServer.CreateSession(TEXT("DecoySession"), VictimUser, VictimDevice, FString(), FailureReason);
		if (!TestTrue(TEXT("Decoy session created"), DecoySession.IsValid()))
		{
			return false;
		}

		// Occupy the names the next session would be given if it is auto-archived during the next seconds (generated names have a one second resolution).
		const FString SessionName = TEXT("OwnerSession");
		const FDateTime Now = FDateTime::UtcNow();
		constexpr int32 NumOccupiedSeconds = 30;
		TArray<FString> OccupiedArchiveRoots;
		for (int32 Second = 0; Second < NumOccupiedSeconds; ++Second)
		{
			const FString OccupiedName = FString::Printf(TEXT("%s_%s"), *SessionName, *(Now + FTimespan::FromSeconds(Second)).ToString());
			if (!TestTrue(TEXT("Occupying archive created"), TestServer.Server->ArchiveSession(DecoySession->GetId(), OccupiedName, FConcertSessionFilter(), FailureReason).IsValid()))
			{
				return false;
			}
			OccupiedArchiveRoots.Add(TestServer.FindArchiveRoot(OccupiedName));
		}

		TSharedPtr<IConcertServerSession> OwnerSession = TestServer.CreateSession(SessionName, VictimUser, VictimDevice, FString(), FailureReason);
		if (!TestTrue(TEXT("Owner session created"), OwnerSession.IsValid()))
		{
			return false;
		}

		AddExpectedMessagePlain(TEXT("because that archive already exists and may not be replaced"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TestServer.ShutdownServer();
		for (const FString& OccupiedArchiveRoot : OccupiedArchiveRoots)
		{
			TestTrue(TEXT("Archive colliding with a generated name is preserved"), IFileManager::Get().FileExists(*(OccupiedArchiveRoot / MarkerFilename)));
		}
		TestEqual(TEXT("Every live session was archived"), TestServer.EventSink.Archives.Num(), NumOccupiedSeconds + 2);
		return true;
	}

	/** Opt-in legacy behavior: with bAllowAutoArchiveToReplaceOtherOwnersArchives, auto-archive replaces the colliding archive regardless of its owner. */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertServerArchiveNameCollisionOptInTest, "VirtualProduction.Concert.Server.ArchiveNameCollision.OptInReplacesOtherOwnerArchive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertServerArchiveNameCollisionOptInTest::RunTest(const FString& Parameters)
	{
		FArchiveTestServer TestServer(/*bAllowReplaceOtherOwnersArchives*/true);

		const FGuid VictimArchiveId = CreateVictimArchive(*this, TestServer);
		const FString VictimArchiveRoot = TestServer.FindArchiveRoot(VictimArchiveName);
		if (!VictimArchiveId.IsValid() || VictimArchiveRoot.IsEmpty())
		{
			return false;
		}

		FText FailureReason;
		TSharedPtr<IConcertServerSession> AttackerSession = TestServer.CreateSession(TEXT("AttackerSession"), AttackerUser, AttackerDevice, VictimArchiveName, FailureReason);
		if (!TestTrue(TEXT("Attacker session created"), AttackerSession.IsValid()))
		{
			return false;
		}

		// Explicit requests stay strict even with the opt-in.
		AddExpectedMessagePlain(TEXT("an archived session with that name already exists"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TestFalse(TEXT("Explicit request still rejected with the opt-in"), TestServer.Server->ArchiveSession(AttackerSession->GetId(), FString(), FConcertSessionFilter(), FailureReason).IsValid());

		TestServer.ShutdownServer();
		TestEqual(TEXT("The colliding name was reused"), TestServer.CountArchivesNamed(VictimArchiveName), 2);
		TestFalse(TEXT("The other owner's archive was replaced (opt-in)"), IFileManager::Get().FileExists(*(VictimArchiveRoot / MarkerFilename)));
		TestEqual(TEXT("The replacement archive holds the attacker's session data"), ReadMarker(TestServer.FindLastArchiveRoot(VictimArchiveName)), AttackerUser);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
