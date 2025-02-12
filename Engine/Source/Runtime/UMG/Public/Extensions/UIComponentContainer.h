// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

#include "UIComponentContainer.generated.h"

class UUserWidget;
class UWidget;
class UUIComponent;
class UWidgetTree;

USTRUCT()
struct FUIComponentTarget
{
	GENERATED_BODY();
public:

	FUIComponentTarget();
	FUIComponentTarget(UUIComponent* Component, FName InChildName);

	/** Resolves the Widget ptr using it's name. */
	UWidget* Resolve(const class UWidgetTree* WidgetTree);
	FName GetTargetName() const { return TargetName; }
	void SetTargetName(FName NewName);
	UUIComponent* GetComponent() const { return Component; }

private:

	// We use a TargetName to resolve the Widget only at compile time and on the Runtime Widget. 
	// It simplify edition in UMG Designer and make sure we do not need to keep Association in sync with the WidgetTree.
	UPROPERTY()
	FName TargetName;
	
	UPROPERTY(Instanced)
	TObjectPtr<UUIComponent> Component;
};


/**
 * Class that holds all the UIComponents for a UUserWidget.
 */
UCLASS(NotBlueprintType, Experimental)
class UMG_API UUIComponentContainer : public UObject
{
	GENERATED_BODY()

public:
	void AddComponent(FName TargetName, UUIComponent* Component);
	void RemoveComponent(FName TargetName, UUIComponent* Component);
	void RemoveAllComponentsOfType(const UClass* ComponentClass, FName TargetName);
	void RemoveAllComponentsFor(FName TargetName);

	UUIComponent* GetComponent(const UClass* ComponentClass, FName TargetName) const; 
	
	void ForEachComponent(TFunctionRef<void(UUIComponent*)> Predicate) const;
	void ForEachComponentTarget(TFunctionRef<void(const FUIComponentTarget&)> Predicate) const;

	void InitializeComponents(const UUserWidget* UserWidget);
	
	bool IsEmpty() const;

	static FName GetPropertyNameForComponent(const UUIComponent* Component, const FName& TargetName);
#ifdef WITH_EDITOR
	void RenameWidget(const FName& OldName, const FName& NewName);
	void CleanupUIComponents(const UWidgetTree* WidgetTree);	
#endif //WITH_EDITOR
	
private:
	UPROPERTY()
	TArray<FUIComponentTarget> Components;
};
