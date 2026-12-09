// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Subsystems/EngineSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UMGScannerActionTypes.h"
#include "UMGScannerEffectTypes.h"
#include "UObject/NameTypes.h"

#include "UMGScannerSubsystem.generated.h"

#define UE_API UMGSCANNER_API

/**
 * Asks a live UMG widget what it can do. GetActions lists the actions in the widget's own tree, up to nested user widgets,
 * grouped under their owners, with each action's triggers, availability and expected outcome. GetActionEffects and
 * GetFunctionEffects read what an action or function will do from its Blueprint bytecode.
 * Read-only: it never moves focus, scrolls or fires anything. Load this when choosing the next step on a
 * UMG screen in PIE or a development game build. Each widget class says what it offers through the
 * extension API in UMGScannerExtensions.h, so plugins such as UMGScannerCommonUI add their widgets' actions.
 */
UCLASS(MinimalAPI)
class UUMGScannerSubsystem : public UEngineSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/** The engine subsystem, or null when there is no engine. */
	static UE_API UUMGScannerSubsystem* Get();

	/**
	 * Returns the actions in Widget's own tree, up to nested user widgets, unavailable ones included.
	 *
	 * @param Widget                    A WidgetHelper ref for the widget's Slate widget, such as "q_3".
	 * @param MaxDepth                  Widget levels to read below Widget. 0 reads Widget alone. Negative reads every level.
	 * @param bIncludeNestedUserWidgets Lists the actions inside nested user widgets too, instead of counting them on each,
	 *                                  so one call on a screen lists the whole screen.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "UMG|Scanner")
	UE_API FUMGScannerActionList GetActions(const FString& Widget, int32 MaxDepth = -1, bool bIncludeNestedUserWidgets = false) const;

	/**
	 * Returns what an action will do, read from its handlers' Blueprint bytecode without firing it: the calls they make in order,
	 * with their arguments, the variables they set, the delegates they broadcast (with the listeners bound now) and the callbacks
	 * they bind for later. A C++ function is listed but not read, and the walk carries on after it. Empty when nothing readable runs.
	 * What runs after a latent call, such as a Delay, isn't listed, and neither are native listeners (GetActions' bHasNativeListeners).
	 * Raises a script error when Widget lists no such action.
	 *
	 * @param Widget     The action's owner, as a ref from GetActions.
	 * @param ActionName The action's name from GetActions, such as "OnClicked" or an input binding's action name.
	 * @param MaxDepth   Levels of calls to walk below each handler. 0 lists the handler's own steps only. Negative walks every level.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "UMG|Scanner")
	UE_API FUMGScannerEffectList GetActionEffects(const FString& Widget, FName ActionName, int32 MaxDepth = 3) const;

	/**
	 * Returns what one of Widget's functions will do, read the same way as GetActionEffects. Use it for a callback a step binds
	 * or adds to run later.
	 *
	 * @param Widget       A WidgetHelper ref for the widget's Slate widget, such as "q_3". The function is looked up on its UMG widget, so for a
	 *                     callback pass a ref to the widget whose class declares it, such as the user widget that binds it.
	 * @param FunctionName The function's name, such as a Call step's or a bound callback's Name.
	 * @param MaxDepth     Levels of calls to walk below the function. 0 lists its own steps only. Negative walks every level.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "UMG|Scanner")
	UE_API FUMGScannerEffectList GetFunctionEffects(const FString& Widget, FName FunctionName, int32 MaxDepth = 3) const;

	//~ Begin IToolsetProvider
	virtual bool UsesInstanceDispatch() const override { return true; }
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;
	UE_API virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider
};

#undef UE_API
