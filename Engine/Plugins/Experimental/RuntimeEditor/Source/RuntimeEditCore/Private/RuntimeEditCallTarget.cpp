// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditCallTarget.h"

#include "CoreGlobals.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCore/RuntimeEditCallScope.h"
#include "RuntimeEditCore/RuntimeEditResult.h"

#if WITH_EDITOR
#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#endif

namespace UE::RuntimeEdit
{
	namespace Private
	{
#if WITH_DEV_AUTOMATION_TESTS
		static int32 NoEditorCallTargetScopes = 0;
#endif

#if WITH_EDITOR
		static bool IsEditorCallTargetAvailable()
		{
#if WITH_DEV_AUTOMATION_TESTS
			if (NoEditorCallTargetScopes > 0)
			{
				return false;
			}
#endif
			return GIsEditor && GEngine != nullptr;
		}
#endif

		/** Rules 2 and 3 of ResolveCallTarget, for a call with no requester. */
		static TValueOrError<FCallTarget, FToolRefusal> ResolveCallTargetWithoutRequester(ECallAccess Access)
		{
#if WITH_EDITOR
			if (IsEditorCallTargetAvailable())
			{
				const FWorldContext* PlayContext = nullptr;
				bool bHasPlayWorld = false;
				bool bHasStartingPlayInstance = false;
				UWorld* EditorWorld = nullptr;
				for (const FWorldContext& Context : GEngine->GetWorldContexts())
				{
					UWorld* World = Context.World();
					if (Context.WorldType == EWorldType::PIE)
					{
						if (!World)
						{
							bHasStartingPlayInstance = true;
						}
						else
						{
							bHasPlayWorld = true;
							if (World->GetNetMode() != NM_Client && (!PlayContext || Context.PIEInstance < PlayContext->PIEInstance))
							{
								PlayContext = &Context;
							}
						}
					}
					else if (Context.WorldType == EWorldType::Editor && World && !EditorWorld)
					{
						EditorWorld = World;
					}
				}

				if (Access == ECallAccess::Write && (bHasPlayWorld || bHasStartingPlayInstance))
				{
					return MakeError(FToolRefusal{ Reasons::WrongWorld, TEXT("A play session is running or starting, and the editor does not change it: edit the level once the session has stopped."), FString() });
				}

				if (PlayContext)
				{
					FCallTarget Target;
					Target.World = PlayContext->World();
					Target.bPlayWorld = true;
					return MakeValue(MoveTemp(Target));
				}

				if (bHasStartingPlayInstance)
				{
					return MakeError(FToolRefusal{ Reasons::Unavailable, TEXT("A play session is starting: try again once it runs."), FString() });
				}

				if (bHasPlayWorld)
				{
					return MakeError(FToolRefusal{ Reasons::WrongWorld, TEXT("The game is hosted in another process, and this editor only has a player's copy of it."), FString() });
				}

				if (EditorWorld)
				{
					FCallTarget Target;
					Target.World = EditorWorld;
					return MakeValue(MoveTemp(Target));
				}
			}
#endif
			return MakeError(FToolRefusal{ Reasons::NoRequester, TEXT("No player is attached to this call, so it cannot act in the game."), FString() });
		}
	}

#if WITH_DEV_AUTOMATION_TESTS
	FScopedNoEditorCallTarget::FScopedNoEditorCallTarget()
	{
		check(IsInGameThread());
		++Private::NoEditorCallTargetScopes;
	}

	FScopedNoEditorCallTarget::~FScopedNoEditorCallTarget()
	{
		check(IsInGameThread());
		--Private::NoEditorCallTargetScopes;
	}
#endif

	TValueOrError<FCallTarget, FToolRefusal> ResolveCallTarget(ECallAccess Access)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Call targets are resolved on the game thread only.")))
		{
			return MakeError(FToolRefusal{ Reasons::WrongThread, TEXT("The tool was called from the wrong thread."), FString() });
		}

		TOptional<FRuntimeEditRequester> Requester = FCallScope::Capture();
		if (!Requester.IsSet())
		{
			return Private::ResolveCallTargetWithoutRequester(Access);
		}

		if (Requester->Origin == ERuntimeEditOrigin::Unset)
		{
			return MakeError(FToolRefusal{ Reasons::UnsetOrigin, TEXT("The call does not say how it was requested."), FString() });
		}

		if (Requester->Origin != ERuntimeEditOrigin::PlayerConnection)
		{
			return MakeError(FToolRefusal{ Reasons::UnsupportedOrigin, TEXT("This tool acts for a player in a running game, and this call is not attributed to one."), FString() });
		}

		APlayerController* Player = Requester->PlayerController.Get();
		UWorld* World = (IsValid(Player) && !Player->IsActorBeingDestroyed()) ? Player->GetWorld() : nullptr;
		if (!World)
		{
			return MakeError(FToolRefusal{ Reasons::NoRequester, TEXT("The player this call acts for is no longer in the game."), FString() });
		}

		if (!World->IsGameWorld())
		{
			return MakeError(FToolRefusal{ Reasons::WrongWorld, TEXT("The player this call acts for is not in a running game."), FString() });
		}

		if (World->GetNetMode() == NM_Client)
		{
			return MakeError(FToolRefusal{ Reasons::WrongWorld, TEXT("This tool runs where the game is hosted, not on a player's own copy of it."), FString() });
		}

		FCallTarget Target;
		Target.World = World;
		Target.Context = ECallContext::Game;
		Target.Requester = MoveTemp(Requester);
		Target.Player = Player;
		return MakeValue(MoveTemp(Target));
	}

	TOptional<FCallTarget> ResolveCallTargetOrRaise(ECallAccess Access)
	{
		TValueOrError<FCallTarget, FToolRefusal> Resolved = ResolveCallTarget(Access);
		if (Resolved.HasError())
		{
			RaiseToolRefusal(Resolved.GetError());
			return {};
		}

		return Resolved.StealValue();
	}
}
