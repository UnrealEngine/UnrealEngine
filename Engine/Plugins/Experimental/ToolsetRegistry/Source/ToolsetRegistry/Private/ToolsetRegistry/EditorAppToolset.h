// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "EditorAppToolset.generated.h"

class FJsonObject;
class IConsoleObject;
class UObject;
class UToolCallAsyncResultImage;

/// Contains tools that query or modify the state of the Unreal Editor application.
UCLASS(BlueprintType, MinimalAPI)
class UEditorAppToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:
	/*
	 * Finds all console variables that contain a given name.
	 * @param Name The partial or full name to search for.
	 * @return A JSON dict with info about matching cvars.
	 */
	UFUNCTION(BlueprintCallable, Category = "EditorAppToolset")
	static FString SearchCVars(const FString& Name);

	/*
	 * Generates an image of an asset. For the current level, a viewport screenshot is taken.
	 * For all other assets (e.g. static meshes, skeletal meshes, skeletons, animations,
	 * montages, materials, textures), a thumbnail is rendered.
	 * @param AssetPath The path to the asset, e.g. '/Game/Meshes/SM_Cube'.
	 *   Pass empty string or the current level path to capture a viewport screenshot instead.
	 * @return An image of the asset.
	 */
	UFUNCTION(BlueprintCallable, Category = "EditorAppToolset")
	static UToolCallAsyncResultImage* CaptureAssetImage(const FString& AssetPath);

private:
	static TSharedPtr<FJsonObject> CVarToJson(IConsoleObject* CVar);

	friend class FEditorAppToolsetSpec;
};
