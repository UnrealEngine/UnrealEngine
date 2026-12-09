// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCoreTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "RuntimeEditCore/RuntimeEditCallScope.h"
#include "RuntimeEditCore/RuntimeEditCallTarget.h"
#include "RuntimeEditCore/RuntimeEditToolErrors.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RuntimeEdit::Test::CallTarget
{
	/** A world of Type, with a player in a visible level of it: never initialized, ticked or spawned into. */
	struct FTestWorld
	{
		explicit FTestWorld(EWorldType::Type Type)
			: World(NewObject<UWorld>(GetTransientPackage()))
		{
			World->WorldType = Type;
			Player = MakePlayer(*World);
		}

		FTestWorld(const FTestWorld&) = delete;
		FTestWorld& operator=(const FTestWorld&) = delete;

		/**
		 * Makes a PIE world a player's copy of the game through the net mode a PIE client starts with, as a fake net driver crashes
		 * when the garbage collector destroys it. False where a copy cannot be faked: outside an editor, or in a dedicated server.
		 */
		[[nodiscard]] bool MakeClient()
		{
#if WITH_EDITOR
			World->SetPlayInEditorInitialNetMode(NM_Client);
#endif
			return World->GetNetMode() == NM_Client;
		}

		FRuntimeEditRequester MakeRequester() const
		{
			FRuntimeEditRequester Requester;
			Requester.PlayerController = Player;
			Requester.Origin = ERuntimeEditOrigin::PlayerConnection;
			Requester.bRequestedByAI = true;
			return Requester;
		}

		TStrongObjectPtr<UWorld> World;
		APlayerController* Player = nullptr;
	};

	/**
	 * Lists InWorld in the engine's worlds as the play world of PIE instance PIEInstance while it lives. Nothing ticks or reads it
	 * meanwhile as long as it does not outlive the test that opens it.
	 */
	class FScopedPlayWorldContext final
	{
	public:
		FScopedPlayWorldContext(UWorld& InWorld, int32 PIEInstance)
			: World(&InWorld)
		{
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::PIE);
			Context.PIEInstance = PIEInstance;
			Context.SetCurrentWorld(&InWorld);
		}

		~FScopedPlayWorldContext()
		{
			GEngine->DestroyWorldContext(World);
		}

		FScopedPlayWorldContext(const FScopedPlayWorldContext&) = delete;
		FScopedPlayWorldContext& operator=(const FScopedPlayWorldContext&) = delete;

	private:
		UWorld* World = nullptr;
	};

	/**
	 * Lists PIE instance PIEInstance in the engine's worlds with no world yet, as while its player logs in, while it lives. Removed
	 * through a placeholder world, as the engine removes a world context by its world only.
	 */
	class FScopedStartingPlayContext final
	{
	public:
		explicit FScopedStartingPlayContext(int32 PIEInstance)
			: Placeholder(NewObject<UWorld>(GetTransientPackage()))
		{
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::PIE);
			Context.PIEInstance = PIEInstance;
			ContextHandle = Context.ContextHandle;
		}

		~FScopedStartingPlayContext()
		{
			if (FWorldContext* Context = GEngine->GetWorldContextFromHandle(ContextHandle))
			{
				Context->SetCurrentWorld(Placeholder.Get());
				GEngine->DestroyWorldContext(Placeholder.Get());
			}
		}

		FScopedStartingPlayContext(const FScopedStartingPlayContext&) = delete;
		FScopedStartingPlayContext& operator=(const FScopedStartingPlayContext&) = delete;

	private:
		TStrongObjectPtr<UWorld> Placeholder;
		FName ContextHandle;
	};

	/** Whether the tests run in an editor with no PIE session of its own, running or starting, which the editor tests need. */
	bool IsInEditorWithoutPlaySession()
	{
		if (!GIsEditor || !GEngine)
		{
			return false;
		}

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE)
			{
				return false;
			}
		}
		return true;
	}

	/** The reasons of a refusal as a model reads them in the tool error, "<resolved>" for a resolved target. */
	FString ReasonOf(const TValueOrError<FCallTarget, FToolRefusal>& Resolved)
	{
		return Resolved.HasError() ? JoinToolErrorReasons(MakeToolErrorJson(Resolved.GetError())) : FString(TEXT("<resolved>"));
	}
}

BEGIN_DEFINE_SPEC(FRuntimeEditCallTargetSpec, "RuntimeEdit.Core.CallTarget", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FRuntimeEditCallTargetSpec)

void FRuntimeEditCallTargetSpec::Define()
{
	using namespace UE::RuntimeEdit;
	using namespace UE::RuntimeEdit::Test::CallTarget;

	Describe(TEXT("A call without requester in an editor"), [this]()
	{
		It(TEXT("gets the editor world when no play session runs"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Read);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			UWorld* ShownWorld = GWorld;
			TestTrue(TEXT("Editor context"), Resolved.GetValue().Context == ECallContext::Editor);
			TestTrue(TEXT("The world the editor shows"), Resolved.GetValue().World == ShownWorld);
			TestTrue(TEXT("An editor world"), Resolved.GetValue().World && Resolved.GetValue().World->WorldType == EWorldType::Editor);
			TestFalse(TEXT("Not a play world"), Resolved.GetValue().bPlayWorld);
			TestFalse(TEXT("No requester"), Resolved.GetValue().Requester.IsSet());
		});

		It(TEXT("gets the play world while a play session runs, flagged as one"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const FTestWorld Play(EWorldType::PIE);
			const FScopedPlayWorldContext PlayContext(*Play.World, 0);
			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Read);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			TestTrue(TEXT("Editor context"), Resolved.GetValue().Context == ECallContext::Editor);
			TestTrue(TEXT("The play world"), Resolved.GetValue().World == Play.World.Get());
			TestTrue(TEXT("Flagged as a play world"), Resolved.GetValue().bPlayWorld);
			TestFalse(TEXT("No requester"), Resolved.GetValue().Requester.IsSet());
		});

		It(TEXT("skips a player's copy and takes the lowest play instance that hosts the game"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			FTestWorld Client(EWorldType::PIE);
			if (!Client.MakeClient())
			{
				AddInfo(TEXT("A player's copy cannot be faked in this process: nothing to check."));
				return;
			}

			const FTestWorld Second(EWorldType::PIE);
			const FTestWorld Host(EWorldType::PIE);
			const FTestWorld Third(EWorldType::PIE);
			const FScopedPlayWorldContext ClientContext(*Client.World, 0);
			const FScopedPlayWorldContext SecondContext(*Second.World, 2);
			const FScopedPlayWorldContext HostContext(*Host.World, 1);
			const FScopedPlayWorldContext ThirdContext(*Third.World, 3);
			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Read);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			TestTrue(TEXT("The lowest host instance, not the first or last listed"), Resolved.GetValue().World == Host.World.Get());
			TestTrue(TEXT("Flagged as a play world"), Resolved.GetValue().bPlayWorld);
		});

		It(TEXT("refuses with wrong_world when every play world is a player's copy"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			FTestWorld Client(EWorldType::PIE);
			if (!Client.MakeClient())
			{
				AddInfo(TEXT("A player's copy cannot be faked in this process: nothing to check."));
				return;
			}

			const FScopedPlayWorldContext ClientContext(*Client.World, 0);
			TestEqualSensitive(TEXT("A read"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("wrong_world")));
			TestEqualSensitive(TEXT("A write"), ReasonOf(ResolveCallTarget(ECallAccess::Write)), FString(TEXT("wrong_world")));
		});

		It(TEXT("refuses with unavailable while a play session starts and no play world hosts the game yet"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const FScopedStartingPlayContext Starting(0);
			TestEqualSensitive(TEXT("No play world yet"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("unavailable")));

			FTestWorld Client(EWorldType::PIE);
			if (!Client.MakeClient())
			{
				AddInfo(TEXT("A player's copy cannot be faked in this process: the session with one is not checked."));
				return;
			}

			const FScopedPlayWorldContext ClientContext(*Client.World, 1);
			TestEqualSensitive(TEXT("Only a player's copy yet"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("unavailable")));
		});

		It(TEXT("gets the play world that hosts the game while another play instance still starts"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const FTestWorld Host(EWorldType::PIE);
			const FScopedPlayWorldContext HostContext(*Host.World, 0);
			const FScopedStartingPlayContext Starting(1);
			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Read);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			TestTrue(TEXT("The play world that hosts the game"), Resolved.GetValue().World == Host.World.Get());
			TestTrue(TEXT("Flagged as a play world"), Resolved.GetValue().bPlayWorld);
		});

		It(TEXT("gives a write the editor world when no play session runs"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Write);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			UWorld* ShownWorld = GWorld;
			TestTrue(TEXT("Editor context"), Resolved.GetValue().Context == ECallContext::Editor);
			TestTrue(TEXT("The world the editor shows"), Resolved.GetValue().World == ShownWorld);
			TestFalse(TEXT("Not a play world"), Resolved.GetValue().bPlayWorld);
		});

		It(TEXT("refuses a write with wrong_world while a play session runs"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const FTestWorld Play(EWorldType::PIE);
			const FScopedPlayWorldContext PlayContext(*Play.World, 0);
			TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Write)), FString(TEXT("wrong_world")));
		});

		It(TEXT("refuses a write with wrong_world while a play session starts"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const FScopedStartingPlayContext Starting(0);
			TestEqualSensitive(TEXT("No play world yet"), ReasonOf(ResolveCallTarget(ECallAccess::Write)), FString(TEXT("wrong_world")));

			const FTestWorld Host(EWorldType::PIE);
			const FScopedPlayWorldContext HostContext(*Host.World, 1);
			TestEqualSensitive(TEXT("One play instance runs, another one starts"), ReasonOf(ResolveCallTarget(ECallAccess::Write)), FString(TEXT("wrong_world")));
		});
	});

	It(TEXT("refuses a call without requester outside an editor with no_requester"), [this]()
	{
		const FScopedNoEditorCallTarget NoEditor;
		TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("no_requester")));
	});

	Describe(TEXT("A call with a requester"), [this]()
	{
		It(TEXT("gets its player's game world"), [this]()
		{
			const FTestWorld Game(EWorldType::Game);
			const FCallScope Scope(Game.MakeRequester());
			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Read);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			TestTrue(TEXT("Game context"), Resolved.GetValue().Context == ECallContext::Game);
			TestTrue(TEXT("The player's world"), Resolved.GetValue().World == Game.World.Get());
			TestTrue(TEXT("The player"), Resolved.GetValue().Player == Game.Player);
			TestFalse(TEXT("Not a play world"), Resolved.GetValue().bPlayWorld);
			TestTrue(TEXT("The requester kept"), Resolved.GetValue().Requester.IsSet() && Resolved.GetValue().Requester->bRequestedByAI);
		});

		It(TEXT("gets its player's world for a write, even while a play session runs"), [this]()
		{
			if (!IsInEditorWithoutPlaySession())
			{
				AddInfo(TEXT("Not an editor, or a play session runs: nothing to check."));
				return;
			}

			const FTestWorld Play(EWorldType::PIE);
			const FScopedPlayWorldContext PlayContext(*Play.World, 0);
			const FCallScope Scope(Play.MakeRequester());
			const TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(ECallAccess::Write);
			if (!TestEqualSensitive(TEXT("Resolved"), ReasonOf(Resolved), FString(TEXT("<resolved>"))))
			{
				return;
			}

			TestTrue(TEXT("Game context"), Resolved.GetValue().Context == ECallContext::Game);
			TestTrue(TEXT("The player's world"), Resolved.GetValue().World == Play.World.Get());
			TestTrue(TEXT("The player"), Resolved.GetValue().Player == Play.Player);
		});

		It(TEXT("never gets the editor world, even in an editor"), [this]()
		{
			const FTestWorld Editor(EWorldType::Editor);
			const FCallScope Scope(Editor.MakeRequester());
			TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("wrong_world")));
		});

		It(TEXT("refuses a player in a client's copy of the game"), [this]()
		{
			FTestWorld Client(EWorldType::PIE);
			if (!Client.MakeClient())
			{
				AddInfo(TEXT("A player's copy cannot be faked in this process: nothing to check."));
				return;
			}

			const FCallScope Scope(Client.MakeRequester());
			TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("wrong_world")));
		});

		It(TEXT("refuses a call that names no player"), [this]()
		{
			FRuntimeEditRequester Requester;
			Requester.Origin = ERuntimeEditOrigin::PlayerConnection;
			const FCallScope Scope(Requester);
			TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("no_requester")));
		});

		It(TEXT("refuses a player who left the game"), [this]()
		{
			const FTestWorld Game(EWorldType::Game);
			const FRuntimeEditRequester Requester = Game.MakeRequester();
			Game.Player->MarkAsGarbage();
			const FCallScope Scope(Requester);
			TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("no_requester")));
		});

		It(TEXT("refuses an origin that is not set"), [this]()
		{
			const FTestWorld Game(EWorldType::Game);
			FRuntimeEditRequester Requester = Game.MakeRequester();
			Requester.Origin = ERuntimeEditOrigin::Unset;
			const FCallScope Scope(Requester);
			TestEqualSensitive(TEXT("Reason"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("unset_origin")));
		});

		It(TEXT("refuses an editor connection or the system, which no host sets for tools yet"), [this]()
		{
			const FTestWorld Game(EWorldType::Game);
			FRuntimeEditRequester Requester = Game.MakeRequester();
			Requester.Origin = ERuntimeEditOrigin::EditorConnection;
			{
				const FCallScope Scope(Requester);
				TestEqualSensitive(TEXT("Editor connection"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("unsupported_origin")));
			}

			Requester.Origin = ERuntimeEditOrigin::System;
			Requester.PlayerController.Reset();
			const FCallScope Scope(Requester);
			TestEqualSensitive(TEXT("System"), ReasonOf(ResolveCallTarget(ECallAccess::Read)), FString(TEXT("unsupported_origin")));
		});
	});

	It(TEXT("raises the refusal as the call's error"), [this]()
	{
		const FScopedNoEditorCallTarget NoEditor;
		const FScopedToolErrorCapture Errors;
		TestFalse(TEXT("Unset"), ResolveCallTargetOrRaise(ECallAccess::Read).IsSet());
		TestEqualSensitive(TEXT("One error, with its reason"), Errors.JoinReasons(), FString(TEXT("no_requester")));
	});

	It(TEXT("gives the target and raises nothing when the call resolves"), [this]()
	{
		const FTestWorld Game(EWorldType::Game);
		const FCallScope Scope(Game.MakeRequester());
		const FScopedToolErrorCapture Errors;
		const TOptional<FCallTarget> Target = ResolveCallTargetOrRaise(ECallAccess::Read);
		TestTrue(TEXT("The player's world"), Target.IsSet() && Target->World == Game.World.Get());
		TestEqual(TEXT("No error"), Errors.GetErrors().Num(), 0);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
