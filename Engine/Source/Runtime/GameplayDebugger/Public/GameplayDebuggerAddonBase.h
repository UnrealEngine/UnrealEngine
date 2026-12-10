// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameplayDebuggerTypes.h"

class UWorld;
class AActor;
class APlayerController;
class AGameplayDebuggerCategoryReplicator;

class FGameplayDebuggerAddonBase : public TSharedFromThis<FGameplayDebuggerAddonBase>
{
public:

	virtual ~FGameplayDebuggerAddonBase() = default;

	int32 GetNumInputHandlers() const { return InputHandlers.Num(); }
	FGameplayDebuggerInputHandler& GetInputHandler(int32 HandlerId) { return InputHandlers[HandlerId]; }

	/** The id of the handler script addresses as HandlerName, or INDEX_NONE. */
	int32 FindInputHandlerIdByName(const FName HandlerName) const
	{
		return InputHandlers.IndexOfByPredicate([HandlerName](const FGameplayDebuggerInputHandler& Handler) { return Handler.Name == HandlerName; });
	}

	GAMEPLAYDEBUGGER_API FString GetInputHandlerDescription(int32 HandlerId) const;
	GAMEPLAYDEBUGGER_API UWorld* GetWorldFromReplicator() const;
	/** Returns the first non-null world associated with, in order: OwnerPC, DebugActor, AGameplayDebuggerCategoryReplicator owner */
	GAMEPLAYDEBUGGER_API UWorld* GetDataWorld(const APlayerController* OwnerPC, const AActor* DebugActor) const;

	/** [ALL] called when gameplay debugger is activated */
	GAMEPLAYDEBUGGER_API virtual void OnGameplayDebuggerActivated();

	/** [ALL] called when gameplay debugger is deactivated */
	GAMEPLAYDEBUGGER_API virtual void OnGameplayDebuggerDeactivated();

	/** check if simulate in editor mode is active */
	static GAMEPLAYDEBUGGER_API bool IsSimulateInEditor();

	/** [LOCAL] appends the addon's readable state, one value per name, for script readers; nothing by default */
	virtual void DescribeState(TArray<FGameplayDebuggerStateValue>& OutState) const {}

protected:

	/** tries to find selected actor in local world */
	GAMEPLAYDEBUGGER_API AActor* FindLocalDebugActor() const;

	/** returns replicator actor */
	GAMEPLAYDEBUGGER_API AGameplayDebuggerCategoryReplicator* GetReplicator() const;

	/** creates new key binding handler: single key press */
	template<class UserClass>
	int32 BindKeyPress(FName KeyName, UserClass* KeyHandlerObject, typename FGameplayDebuggerInputHandler::FHandler::TMethodPtr< UserClass > KeyHandlerFunc, EGameplayDebuggerInputMode InputMode = EGameplayDebuggerInputMode::Local)
	{
		FGameplayDebuggerInputHandler NewHandler
			= MakeInputHandler(KeyName, FGameplayDebuggerInputModifier(), KeyHandlerObject, KeyHandlerFunc, InputMode);
		return AddInputHandler(MoveTemp(NewHandler));
	}

	/** creates new key binding handler: key press with modifiers */
	template<class UserClass>
	int32 BindKeyPress(FName KeyName, FGameplayDebuggerInputModifier KeyModifier, UserClass* KeyHandlerObject
		, typename FGameplayDebuggerInputHandler::FHandler::TMethodPtr< UserClass > KeyHandlerFunc
		, EGameplayDebuggerInputMode InputMode = EGameplayDebuggerInputMode::Local)
	{
		FGameplayDebuggerInputHandler NewHandler = MakeInputHandler(KeyName, KeyModifier, KeyHandlerObject, KeyHandlerFunc, InputMode);
		return AddInputHandler(MoveTemp(NewHandler));
	}

	/** creates new key binding handler: key press with modifiers, addressable by HandlerName from script; not stored in config files */
	template<class UserClass>
	int32 BindKeyPress(FName KeyName, FGameplayDebuggerInputModifier KeyModifier, FName HandlerName, UserClass* KeyHandlerObject
		, typename FGameplayDebuggerInputHandler::FHandler::TMethodPtr< UserClass > KeyHandlerFunc
		, EGameplayDebuggerInputMode InputMode = EGameplayDebuggerInputMode::Local)
	{
		FGameplayDebuggerInputHandler NewHandler = MakeInputHandler(KeyName, KeyModifier, KeyHandlerObject, KeyHandlerFunc, InputMode);
		// a missing HandlerName leaves the handler addressable by its key-derived name
		ensureMsgf(!HandlerName.IsNone(), TEXT("a name-addressable input handler needs a HandlerName for script to address it by"));
		return AddInputHandler(MoveTemp(NewHandler), HandlerName);
	}

	/** creates new key binding handler: customizable key press, stored in config files */
	template<class UserClass>
	int32 BindKeyPress(const FGameplayDebuggerInputHandlerConfig& InputConfig, UserClass* KeyHandlerObject, typename FGameplayDebuggerInputHandler::FHandler::TMethodPtr< UserClass > KeyHandlerFunc, EGameplayDebuggerInputMode InputMode = EGameplayDebuggerInputMode::Local)
	{
		FGameplayDebuggerInputHandler NewHandler
			= MakeInputHandler(InputConfig.KeyName, InputConfig.Modifier, KeyHandlerObject, KeyHandlerFunc, InputMode);
		return AddInputHandler(MoveTemp(NewHandler), InputConfig.ConfigName);
	}

private:

	/** Builds a handler bound to KeyHandlerFunc on KeyHandlerObject, its Name left for AddInputHandler to set. */
	template<class UserClass>
	static FGameplayDebuggerInputHandler MakeInputHandler(FName KeyName, FGameplayDebuggerInputModifier KeyModifier, UserClass* KeyHandlerObject
		, typename FGameplayDebuggerInputHandler::FHandler::TMethodPtr< UserClass > KeyHandlerFunc, EGameplayDebuggerInputMode InputMode)
	{
		FGameplayDebuggerInputHandler NewHandler;
		NewHandler.KeyName = KeyName;
		NewHandler.Modifier = KeyModifier;
		NewHandler.Delegate.BindRaw(KeyHandlerObject, KeyHandlerFunc);
		NewHandler.Mode = InputMode;
		return NewHandler;
	}

	/**
	 * Names and stores a bound handler.
	 * Every BindKeyPress overload ends here.
	 * A valid handler always binds, whatever its name.
	 * ExplicitName (a HandlerName or ConfigName) is used unless it is None or already bound on this addon, else the key-derived name is.
	 * Key-derived names may repeat (the key description omits press and release).
	 * Script addressing one reaches the first handler bound.
	 */
	int32 AddInputHandler(FGameplayDebuggerInputHandler&& NewHandler, const FName ExplicitName = NAME_None)
	{
		if (!NewHandler.IsValid())
		{
			return INDEX_NONE;
		}
		const bool bUseExplicitName = !ExplicitName.IsNone()
			&& ensureMsgf(FindInputHandlerIdByName(ExplicitName) == INDEX_NONE, TEXT("input handler '%s' is already bound on this addon")
				, *ExplicitName.ToString());
		NewHandler.Name = bUseExplicitName ? ExplicitName : FName(*NewHandler.ToString());
		InputHandlers.Add(MoveTemp(NewHandler));
		return InputHandlers.Num() - 1;
	}

	friend class FGameplayDebuggerAddonManager;

	/** list of input handlers */
	TArray<FGameplayDebuggerInputHandler> InputHandlers;

	/** replicator actor */
	TWeakObjectPtr<AGameplayDebuggerCategoryReplicator> RepOwner;
};
