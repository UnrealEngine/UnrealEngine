// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Extensions/WidgetBlueprintGeneratedClassExtension.h"

#include "UIComponentWidgetBlueprintGeneratedClassExtension.generated.h"

class UUserWidget;
class UWidget;
class UUIComponent;
class UUIComponentContainer;

/**
 *  Class that hold the archetype version of the Components to be duplicated.
 */
UCLASS()
class UMG_API UUIComponentWidgetBlueprintGeneratedClassExtension : public UWidgetBlueprintGeneratedClassExtension
{
	GENERATED_BODY()
public:
	void InitializeContainer(UUIComponentContainer* InComponentContainer);

	virtual void PreConstruct(UUserWidget* UserWidget, bool IsDesignTime) override;

#if WITH_EDITOR
	bool VerifyAllWidgetsExists(const UWidgetTree* WidgetTree) const;
#endif // WITH_EDITOR
	
private:
	UUIComponentContainer* DuplicateContainer(UUserWidget* UserWidget) const;
	bool VerifyContainer(const UUserWidget* UserWidget) const;
	
	UPROPERTY(DuplicateTransient)
	TObjectPtr<UUIComponentContainer> ComponentContainer;
};
