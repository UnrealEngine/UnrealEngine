// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_AUTOMATION_WORKER

#include "CadencePossessedInputSubsystem.h"
#include "Engine/World.h"
#include "InputAction.h"
#include "IVersePredictsModule.h"
#include "Misc/ScopeExit.h"
#include "Tests/NetTestHelpers.h"
#include "VerseInputEventsBase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadencePossessedInputEventsTest, "Cadence.SceneGraph.PossessedInput.Dispatch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadencePossessedInputEventsTest::RunTest(const FString& Parameters)
{
	// Predicts keeps client state beyond world teardown.
	ON_SCOPE_EXIT { VersePredicts().ResetAllDataAndCallbacks(); };
	UE::Net::FTestWorlds Worlds;
	const int32 ClientId = Worlds.ConnectNewClient();
	if (!TestTrue(TEXT("The input client connected"), ClientId != INDEX_NONE))
	{
		return false;
	}

	UWorld* ClientWorld = Worlds.GetClientContext(ClientId).World;
	UCadencePossessedInputSubsystem* ClientInput = ClientWorld->GetSubsystem<UCadencePossessedInputSubsystem>();
	UCadencePossessedInputSubsystem* ServerInput = Worlds.Server.GetWorld()->GetSubsystem<UCadencePossessedInputSubsystem>();
	if (!TestNotNull(TEXT("Client possessed input"), ClientInput) || !TestNotNull(TEXT("Server possessed input"), ServerInput))
	{
		return false;
	}

	const UInputAction* Action = NewObject<UInputAction>();
	// Selection needs a host identity in each world, not an entity or an active possessor.
	UObject* ClientHost = ClientWorld;
	UVerseInputEventsBase* ClientCopy = ClientInput->GetOrCreateClientEvents(ClientHost, Action);
	if (!TestNotNull(TEXT("Resolving the client identity creates a copy"), ClientCopy))
	{
		return false;
	}
	TestTrue(TEXT("The resolver keeps the same copy while it is unbound"), ClientInput->GetOrCreateClientEvents(ClientHost, Action) == ClientCopy);
	TestNull(TEXT("The client cannot signal its unbound copy"), ClientInput->FindEventsToSignal(ClientHost, Action));

	UObject* ServerHost = Worlds.Server.GetWorld();
	UVerseInputEventsBase* ServerEvents = NewObject<UVerseInputEventsBase>(ServerHost, ClientCopy->GetClass());
	ServerInput->AddEvents(ServerHost, Action, ServerEvents);
	TestTrue(TEXT("The authority can signal its events without a client binding"), ServerInput->FindEventsToSignal(ServerHost, Action) == ServerEvents);
	return true;
}

#endif // WITH_EDITOR && WITH_AUTOMATION_WORKER
