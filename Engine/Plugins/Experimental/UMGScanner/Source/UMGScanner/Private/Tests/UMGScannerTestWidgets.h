// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"

#include "UMGScannerTestWidgets.generated.h"

/** UUserWidget is abstract, so the spec needs a concrete one. */
UCLASS(Hidden)
class UUMGScannerTestWidget : public UUserWidget
{
	GENERATED_BODY()
};

/** A subclass with no contributor of its own, for the spec's contributor lookup. */
UCLASS(Hidden)
class UUMGScannerTestSubWidget : public UUMGScannerTestWidget
{
	GENERATED_BODY()
};

/** Listens on a button's delegates, which need a UFUNCTION to bind. */
UCLASS(Hidden)
class UUMGScannerTestListener : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void HandleClicked()
	{
	}

	UFUNCTION()
	void HandleHovered()
	{
	}

	/** A text binding that counts its calls. */
	UFUNCTION()
	FText ReadText()
	{
		++TextReads;
		return INVTEXT("Bound");
	}

	int32 TextReads = 0;
};
