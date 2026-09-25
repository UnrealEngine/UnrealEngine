// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Blueprint/UserWidget.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/Image.h"
#include "Components/Widget.h"
#include "Extensions/UIComponent.h"
#include "UMGToolSetTestFixtures.generated.h"

/**
 * Base UIComponent used to test hierarchy-conflict error reporting in AddUIComponent.
 * UTestDerivedUIComponent inherits from this class.
 */
UCLASS()
class UTestBaseUIComponent : public UUIComponent
{
	GENERATED_BODY()
};

/**
 * Derived UIComponent used alongside UTestBaseUIComponent to trigger the
 * "component in the same class hierarchy" error path in AddUIComponent.
 */
UCLASS()
class UTestDerivedUIComponent : public UTestBaseUIComponent
{
	GENERATED_BODY()
};

/**
 * Bare concrete UserWidget for the lifetime logger tests.
 */
UCLASS()
class UUMGTestLifetimeWidget : public UUserWidget
{
	GENERATED_BODY()
};

/**
 * Test parent widget with BindWidget properties for generic testing.
 * Used by BindWidget and CompileErrors test groups to validate toolset
 * behavior with parent classes that have BindWidget requirements,
 * without depending on any game-specific classes.
 */
UCLASS()
class UUMGTestWidgetWithBindings : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Mandatory BindWidget — compiler errors if not present in child blueprint. */
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> RequiredText = nullptr;

	/** Mandatory BindWidget — compiler errors if not present in child blueprint. */
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UImage> RequiredImage = nullptr;

	/** Optional BindWidget — compiler notes but does not error. */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UImage> OptionalIcon = nullptr;

	/** Regular property (not BindWidget) for name-collision testing. */
	UPROPERTY()
	TObjectPtr<UWidget> InternalRef = nullptr;
};

/**
 * Test-only panel subclass of UScrollBox with no Navigation* meta of its own. Used to verify that
 * GetContainerWidgetNavigationDoc walks the class chain so panel subclasses inherit their parent's docs
 * without having to redeclare anything.
 */
UCLASS()
class UTestNavDocInheritsFromScrollBox : public UScrollBox
{
	GENERATED_BODY()
};

/**
 * Test-only panel subclass of UScrollBox that overrides only NavigationChildFocusPolicy. Used to verify
 * that GetContainerWidgetNavigationDoc resolves each Navigation* field independently — the overridden
 * child-focus policy is taken from the subclass while every other field is inherited from UScrollBox.
 */
UCLASS(meta = (
	NavigationChildFocusPolicy = "TestChildFocusPolicyOverride"
))
class UTestNavDocPartialOverrideFromScrollBox : public UScrollBox
{
	GENERATED_BODY()
};

