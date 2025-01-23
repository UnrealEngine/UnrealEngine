// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Extensions/UserWidgetExtension.h"

#include "UIComponentUserWidgetExtension.generated.h"

class UUserWidget;
class UWidget;
class UUIComponent;
class UUIComponentContainer;

/**
 * Class that holds all the UIComponents for a UUserWidget.
 */
UCLASS(NotBlueprintType, DefaultToInstanced, Experimental)
class UMG_API UUIComponentUserWidgetExtension : public UUserWidgetExtension // This Contains all runtime version the components. They should be already resolved.
{
	GENERATED_BODY()

public:
	//virtual void Initialize() override;
	virtual void PreConstruct(bool bIsDesignTime) override;
	virtual void Construct() override;
	virtual void Destruct() override;

	TArray<UUIComponent*> GetComponentsFor(UWidget* Target) const;
	UUIComponent* GetComponent(const UClass* ComponentClass, FName OwnerName) const;

	void InitializeContainer(UUIComponentContainer* InComponentContainer);
	

#if WITH_EDITOR
	void RenameWidget(const FName& OldVarName, const FName& NewVarName);
	
	// Used only to create a Component on the PreviewWidget in the editor, based on the Component Archetype object in the WidgetBlueprint.
	void CreateAndAddComponent(UUIComponent* ArchetypeComponent, FName OwnerName);

	void RemoveComponent(const UClass* ComponentClass, FName OwnerName);

#endif // WITH_EDITOR

private:
	void InitializeComponents();
	
	// Use a single TArray for the Entire UUserWidget to reduce memory usage.
	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<UUIComponentContainer> ComponentContainer;
};
