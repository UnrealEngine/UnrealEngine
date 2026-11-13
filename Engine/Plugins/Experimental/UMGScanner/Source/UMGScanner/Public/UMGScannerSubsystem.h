// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Subsystems/EngineSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UMGScannerActionTypes.h"

#include "UMGScannerSubsystem.generated.h"

#define UE_API UMGSCANNER_API

/**
 * Asks a live UMG widget what it can do. GetActions lists the actions in the widget's own tree, up to nested user widgets,
 * grouped under their owners, with each action's triggers, availability and expected outcome.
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

	//~ Begin IToolsetProvider
	virtual bool UsesInstanceDispatch() const override { return true; }
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;
	UE_API virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider
};

#undef UE_API
