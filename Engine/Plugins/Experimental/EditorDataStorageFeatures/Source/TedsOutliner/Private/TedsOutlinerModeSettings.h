// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "EditorConfigBase.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "TedsOutlinerModeSettings.generated.h"

class FName;
class UObject;

USTRUCT()
struct FTedsOutlinerModeConfig
{
	GENERATED_BODY()

public:
	/** Map containing the state of the given show settings if changed from their default */
	UPROPERTY()
	TMap<FName, bool> ShowSettingsActive = {};
};

UCLASS(EditorConfig="TedsOutlinerMode")
class UTedsOutlinerConfig : public UEditorConfigBase
{
	GENERATED_BODY()
	
public:

	static void Initialize();
	static UTedsOutlinerConfig* Get() { return Instance; }

	UPROPERTY(meta=(EditorConfig))
	TMap<FName, FTedsOutlinerModeConfig> TedsOutliners;

private:

	static TObjectPtr<UTedsOutlinerConfig> Instance;
};