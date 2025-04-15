// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "Components/PrimitiveComponent.h"

class UWorld;
class UPrimitiveComponent;

#define ENABLE_ACTOR_PRIMITIVE_COLOR_HANDLER !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

/**
 * FActorPrimitiveColorHandler is a simple mechanism for custom actor coloration registration. Once an actor color
 * handler is registered, it can automatically be activated with the SHOW ACTORCOLORATION <HANDLERNAME> command.
 */
class ENGINE_API FActorPrimitiveColorHandler
{
	using FGetColorFunc = TFunction<FLinearColor(const UPrimitiveComponent*)>;
	using FActivateFunc = TFunction<void(void)>;
	using FDeactivateFunc = TFunction<void(void)>;
	constexpr static auto DefaultFunc = []() {};

public:
	struct FPrimitiveColorHandler
	{
		FName HandlerName;
		FText HandlerText;
		FText HandlerToolTipText;
		bool bAvailalbleInEditor;
		FGetColorFunc GetColorFunc;
		FActivateFunc ActivateFunc;
		FDeactivateFunc DeactivateFunc;
	};	

	FActorPrimitiveColorHandler();
	static FActorPrimitiveColorHandler& Get();

	void RegisterPrimitiveColorHandler(FPrimitiveColorHandler& PrimitiveColorHandler);
	void RegisterPrimitiveColorHandler(FName InHandlerName, const FText& InHandlerText, const FGetColorFunc& InHandlerFunc, const FActivateFunc& InActivateFunc = DefaultFunc, const FText& InHandlerToolTipText = FText());
	void RegisterPrimitiveColorHandler(FName InHandlerName, const FText& InHandlerText, bool bInAvailalbleInEditor, const FGetColorFunc& InHandlerFunc, const FActivateFunc& InActivateFunc = DefaultFunc, const FText& InHandlerToolTipText = FText());
	void UnregisterPrimitiveColorHandler(FName InHandlerName);
	void GetRegisteredPrimitiveColorHandlers(TArray<FPrimitiveColorHandler>& OutPrimitiveColorHandlers) const;

	FName GetActivePrimitiveColorHandler() const;
	bool SetActivePrimitiveColorHandler(FName InHandlerName, UWorld* InWorld);

	FText GetActivePrimitiveColorHandlerDisplayName() const;

	void RefreshPrimitiveColorHandler(FName InHandlerName, UWorld* InWorld);
	void RefreshPrimitiveColorHandler(FName InHandlerName, const TArray<AActor*>& InActors);
	void RefreshPrimitiveColorHandler(FName InHandlerName, const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	FLinearColor GetPrimitiveColor(const UPrimitiveComponent* InPrimitiveComponent) const;

private:
	void InitActivePrimitiveColorHandler();

#if ENABLE_ACTOR_PRIMITIVE_COLOR_HANDLER
	FName ActivePrimitiveColorHandlerName;
	FPrimitiveColorHandler* ActivePrimitiveColorHandler;
	TMap<FName, FPrimitiveColorHandler> Handlers;
#endif
};