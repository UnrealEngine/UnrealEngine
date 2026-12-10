// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayDebuggerToolset.h"
#include "AsyncFunctionResult/AsyncFunctionResultObject.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Editor.h"
#include "Scripting/GameplayDebuggerEditorSubsystem.h"
#include "Scripting/GameplayDebuggerSubsystem.h"
#include "ToolsetCore/WorldContextResolver.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayDebuggerToolset)

namespace UE::GameplayDebugger::Private
{
	constexpr const TCHAR NoWorldReason[] = TEXT("No game or PIE world is running, so there is no Gameplay Debugger to drive.");

	/** The subsystem the tools run on; raises for a reader when there is none. */
	UGameplayDebuggerSubsystem* ResolveOrRaise(const APlayerController* Player)
	{
		UGameplayDebuggerSubsystem* Subsystem = UGameplayDebuggerToolset::ResolveSubsystem(Player);
		if (!Subsystem)
		{
			UKismetSystemLibrary::RaiseScriptError(NoWorldReason);
		}
		return Subsystem;
	}

	template<typename ResultType>
	ResultType* MakeNoWorldResult()
	{
		return UE::AsyncFunctionResult::MakeErrorResult<ResultType>(NoWorldReason);
	}

	UGameplayDebuggerEditorSubsystem* GetEditorSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UGameplayDebuggerEditorSubsystem>() : nullptr;
	}
}

UGameplayDebuggerSubsystem* UGameplayDebuggerToolset::ResolveSubsystem(const APlayerController* Player)
{
	if (UWorld* PlayerWorld = Player ? Player->GetWorld() : nullptr)
	{
		return PlayerWorld->GetSubsystem<UGameplayDebuggerSubsystem>();
	}

	// a world with a local player is preferred: in a PIE session with a dedicated server, the first PIE world is that server, which has no debugger
	if (GEngine)
	{
		UWorld* FirstGameWorld = nullptr;
		UWorld* LocalPlayerWorld = nullptr;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			const bool bIsGameOrPIE = (Context.WorldType == EWorldType::Game) || (Context.WorldType == EWorldType::PIE);
			if (!World || !bIsGameOrPIE)
			{
				continue;
			}
			if (GEngine->GetFirstLocalPlayerController(World))
			{
				LocalPlayerWorld = World;
				break;
			}
			if (!FirstGameWorld)
			{
				FirstGameWorld = World;
			}
		}
		if (UWorld* GameWorld = LocalPlayerWorld ? LocalPlayerWorld : FirstGameWorld)
		{
			return GameWorld->GetSubsystem<UGameplayDebuggerSubsystem>();
		}
	}

	UObject* WorldContext = UE::Toolset::ResolveWorldContext();
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UGameplayDebuggerSubsystem>() : nullptr;
}

bool UGameplayDebuggerToolset::IsAvailable(APlayerController* Player)
{
	const UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem && Subsystem->IsAvailable(Player);
}

UAsyncFunctionResultVoid* UGameplayDebuggerToolset::SetGameplayDebuggerActive(const bool bActive, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->SetGameplayDebuggerActive(bActive, Player)
		: UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultVoid>();
}

bool UGameplayDebuggerToolset::IsGameplayDebuggerActive(APlayerController* Player)
{
	const UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player);
	return Subsystem && Subsystem->IsGameplayDebuggerActive(Player);
}

UAsyncFunctionResultVoid* UGameplayDebuggerToolset::SetDebugActor(AActor* DebugActor, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->SetDebugActor(DebugActor, Player) : UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultVoid>();
}

UAsyncFunctionResultVoid* UGameplayDebuggerToolset::SetDebugActorByName(const FName ActorName, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->SetDebugActorByName(ActorName, Player)
		: UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultVoid>();
}

UAsyncFunctionResultObject* UGameplayDebuggerToolset::PickDebugActor(APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->PickDebugActor(Player) : UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultObject>();
}

AActor* UGameplayDebuggerToolset::GetDebugActor(APlayerController* Player)
{
	const UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player);
	return Subsystem ? Subsystem->GetDebugActor(Player) : nullptr;
}

FGameplayDebuggerState UGameplayDebuggerToolset::GetState(APlayerController* Player)
{
	const UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player);
	return Subsystem ? Subsystem->GetState(Player) : FGameplayDebuggerState();
}

TArray<FGameplayDebuggerCategoryState> UGameplayDebuggerToolset::GetCategories(APlayerController* Player)
{
	const UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player);
	return Subsystem ? Subsystem->GetCategories(Player) : TArray<FGameplayDebuggerCategoryState>();
}

TArray<FGameplayDebuggerExtensionDescription> UGameplayDebuggerToolset::GetExtensions(APlayerController* Player)
{
	const UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player);
	return Subsystem ? Subsystem->GetExtensions(Player) : TArray<FGameplayDebuggerExtensionDescription>();
}

UAsyncFunctionResultVoid* UGameplayDebuggerToolset::SetCategoryEnabled(const FName Category, const bool bEnabled, const bool bRemember
	, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->SetCategoryEnabled(Category, bEnabled, bRemember, Player)
		: UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultVoid>();
}

TArray<FGameplayDebuggerCategorySnapshot> UGameplayDebuggerToolset::GetCategorySnapshots(const TArray<FName>& Categories, const bool bStripMarkup
	, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player);
	return Subsystem ? Subsystem->GetCategorySnapshots(Categories, bStripMarkup, Player) : TArray<FGameplayDebuggerCategorySnapshot>();
}

void UGameplayDebuggerToolset::SetActiveRow(const int32 RowIndex, APlayerController* Player)
{
	if (UGameplayDebuggerSubsystem* Subsystem = UE::GameplayDebugger::Private::ResolveOrRaise(Player))
	{
		Subsystem->SetActiveRow(RowIndex, Player);
	}
}

UAsyncFunctionResultVoid* UGameplayDebuggerToolset::SendCategoryInput(const FName Category, const FName HandlerName, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->SendCategoryInput(Category, HandlerName, Player)
		: UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultVoid>();
}

UAsyncFunctionResultVoid* UGameplayDebuggerToolset::SendExtensionInput(const FName ExtensionName, const FName HandlerName, APlayerController* Player)
{
	UGameplayDebuggerSubsystem* Subsystem = ResolveSubsystem(Player);
	return Subsystem ? Subsystem->SendExtensionInput(ExtensionName, HandlerName, Player)
		: UE::GameplayDebugger::Private::MakeNoWorldResult<UAsyncFunctionResultVoid>();
}

TArray<FName> UGameplayDebuggerToolset::GetRememberedCategories()
{
	return UGameplayDebuggerSubsystem::GetRememberedCategories();
}

void UGameplayDebuggerToolset::SetRememberedCategories(const TArray<FName>& CategoryNames)
{
	UGameplayDebuggerSubsystem::SetRememberedCategories(CategoryNames);
}

bool UGameplayDebuggerToolset::IsAIDebugShowFlagEnabled()
{
	const UGameplayDebuggerEditorSubsystem* EditorSubsystem = UE::GameplayDebugger::Private::GetEditorSubsystem();
	return EditorSubsystem && EditorSubsystem->IsAIDebugShowFlagEnabled();
}

void UGameplayDebuggerToolset::SetAIDebugShowFlagEnabled(const bool bEnabled)
{
	if (UGameplayDebuggerEditorSubsystem* EditorSubsystem = UE::GameplayDebugger::Private::GetEditorSubsystem())
	{
		EditorSubsystem->SetAIDebugShowFlagEnabled(bEnabled);
	}
	else
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("There is no editor, so there are no level viewports to set the AI Debug show flag on."));
	}
}

bool UGameplayDebuggerToolset::IsEditorModeActive()
{
	const UGameplayDebuggerEditorSubsystem* EditorSubsystem = UE::GameplayDebugger::Private::GetEditorSubsystem();
	return EditorSubsystem && EditorSubsystem->IsEditorModeActive();
}
