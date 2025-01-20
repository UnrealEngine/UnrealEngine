// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "CurveEditorToolsUserSettings.generated.h"

/**
 * 
 */
UCLASS(Config=EditorPerProjectUserSettings)
class CURVEEDITORTOOLS_API UCurveEditorToolsUserSettings : public UObject
{
	GENERATED_BODY()
public:

	static UCurveEditorToolsUserSettings* Get();

	void SetPreferredTweenFunction(FString InNewPreferredFunction) { PreferredTweenFunction = MoveTemp(InNewPreferredFunction); SaveConfig(); }
	const FString& GetPreferredTweenFunction() const { return PreferredTweenFunction; }
	
private:
	
	/** This tween function should be selected by default when a curve editor is created. It is the function that was used last time in the editor. */
	UPROPERTY(Config)
	FString PreferredTweenFunction;
};
