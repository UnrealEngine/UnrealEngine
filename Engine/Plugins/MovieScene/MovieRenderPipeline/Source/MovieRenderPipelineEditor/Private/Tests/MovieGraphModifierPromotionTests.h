// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/MovieGraphRenderLayerSubsystem.h"

#include "MovieGraphModifierPromotionTests.generated.h"

/**
 * A test-only custom modifier, which is not one of the modifiers that Modifier nodes have by default. Used to test that custom modifiers
 * survive graph flattening, and that their properties can be promoted to pins.
 */
UCLASS(Hidden, HideDropdown, Deprecated)
class UDEPRECATED_MovieGraphTestCustomModifier : public UMovieGraphCollectionModifier
{
	GENERATED_BODY()

public:
	//~ Begin UMovieGraphModifierBase Interface
	virtual void ApplyModifier(const UWorld* World) override;
	virtual void UndoModifier() override;
	virtual FText GetModifierName() override;
	//~ End UMovieGraphModifierBase Interface

public:
	UPROPERTY(EditAnywhere, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_TestValue : 1;

	UPROPERTY(EditAnywhere, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_TestArray : 1;

	UPROPERTY(EditAnywhere, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_TestFixedArray : 1;

	/** Promotable: editable, with a bOverride_ property. */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_TestValue"))
	int32 TestValue = 0;

	/** Not promotable: an array (pins carry a single value). */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_TestArray"))
	TArray<int32> TestArray;

	/** Not promotable: a fixed-size array (pins carry a single value). */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_TestFixedArray"))
	int32 TestFixedArray[2] = { 0, 0 };

	/** Not promotable: there is no bOverride_ property. */
	UPROPERTY(EditAnywhere, Category = "Settings")
	int32 NotOverrideable = 0;
};

/**
 * Test-only modifiers whose class and property names produce the same pin name ("MovieGraphTestCollisionModifier_Extra_Value"). Used to test
 * that only the first one on a node can be promoted.
 */
UCLASS(Hidden, HideDropdown, Deprecated)
class UDEPRECATED_MovieGraphTestCollisionModifier : public UMovieGraphCollectionModifier
{
	GENERATED_BODY()

public:
	//~ Begin UMovieGraphModifierBase Interface
	virtual void ApplyModifier(const UWorld* World) override;
	virtual void UndoModifier() override;
	virtual FText GetModifierName() override;
	//~ End UMovieGraphModifierBase Interface

public:
	UPROPERTY(EditAnywhere, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_Extra_Value : 1;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_Extra_Value"))
	int32 Extra_Value = 0;
};

UCLASS(Hidden, HideDropdown, Deprecated)
class UDEPRECATED_MovieGraphTestCollisionModifier_Extra : public UMovieGraphCollectionModifier
{
	GENERATED_BODY()

public:
	//~ Begin UMovieGraphModifierBase Interface
	virtual void ApplyModifier(const UWorld* World) override;
	virtual void UndoModifier() override;
	virtual FText GetModifierName() override;
	//~ End UMovieGraphModifierBase Interface

public:
	UPROPERTY(EditAnywhere, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_Value : 1;

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (EditCondition = "bOverride_Value"))
	int32 Value = 0;
};
