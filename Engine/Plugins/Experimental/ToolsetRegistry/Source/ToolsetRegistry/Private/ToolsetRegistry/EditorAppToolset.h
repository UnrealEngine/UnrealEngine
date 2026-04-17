// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetImage.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "EditorAppToolset.generated.h"

class AActor;
class FJsonObject;
class IConsoleObject;
class UObject;
class UToolCallAsyncResultImage;
class UToolCallAsyncResultVoid;

/// Tools for querying and modifying Unreal Editor state: console variables, asset imaging,
/// actor and asset selection, viewport camera, and content browser navigation.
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
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static FString SearchCVars(const FString& Name);

	/*
	 * Generates an image of an asset. For the current level, a viewport screenshot is taken.
	 * For all other assets (e.g. static meshes, skeletal meshes, skeletons, animations,
	 * montages, materials, textures), a thumbnail is rendered.
	 * @param AssetPath The path to the asset, e.g. '/Game/Meshes/SM_Cube'.
	 *   Pass empty string or the current level path to capture a viewport screenshot instead.
	 * @param bShowUI If true, hides editor UI overlays such as transform gizmos and selection
	 *   outlines when capturing the image.
	 * @return An image of the asset.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static UToolCallAsyncResultImage* CaptureAssetImage(
		const FString& AssetPath, bool bShowUI = false);

	/*
	 * Captures an image of the entire editor application as the user sees it.
	 * @return An image of editor windows as they appear on the users' desktop.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static FToolsetImage CaptureEditorImage();

	/*
	 * Gets the currently selected actors in the level editor.
	 * @return A list of the currently selected actors.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static TArray<AActor*> GetSelectedActors();

	/*
	 * Selects the specified actors in the current scene.
	 * @param Actors The actors to select.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static void SelectActors(const TArray<AActor*>& Actors);

	/*
	 * Returns the position and rotation of the level viewport camera.
	 * @return The transform for the level viewport camera.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static FTransform GetCameraTransform();

	/*
	 * Sets the position and rotation of the level viewport camera.
	 * @param Transform The transform to apply to the viewport camera.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static void SetCameraTransform(const FTransform& Transform);

	/*
	 * Repositions the level editor camera to focus on the specified actors.
	 * Cannot be called while PIE is active.
	 * @param Actors The actors to focus the level camera on.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static void FocusOnActors(const TArray<AActor*>& Actors);

	/*
	 * Returns all actors in the current level whose bounds intersect the viewport frustum.
	 * @return The actors that are at least partially in view.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static TArray<AActor*> GetVisibleActors();

	/*
	 * Converts a world-space position into normalized screen space based on the editor viewport camera.
	 * @param Position The world space position to convert.
	 * @return The normalized screen-space coordinates for the position if it is in view.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static FVector2D WorldPosToScreenCoords(FVector Position);

	/*
	 * Finds the world position of the nearest solid object at a given set of normalized view space coords.
	 * @param Coords The normalized screen-space coordinates to trace from.
	 * @param TraceDistance The maximum distance to trace within the scene.
	 * @return The world-space coordinates of the intersection point.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static FVector ScreenCoordsToWorld(FVector2D Coords, float TraceDistance = 100000.f);

	/*
	 * Gets the list of assets selected in the content browser.
	 * @return A list of package paths to the assets selected in the content browser.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static TArray<FString> GetSelectedAssets();

	/*
	 * Selects the specified assets in the content browser.
	 * Completes once the content browser has applied the selection.
	 * @param AssetPaths The package paths of the assets to select.
	 * @return Async result that completes when the selection is applied.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static UToolCallAsyncResultVoid* SelectAssets(const TArray<FString>& AssetPaths);

	/*
	 * Gets the current path of the active content browser.
	 * @return The path to the folder currently shown in the content browser.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static FString GetContentBrowserPath();

	/*
	 * Navigates the active content browser to the specified folder path.
	 * @param Path The internal path to navigate to, e.g. '/Game/Meshes'.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static void SetContentBrowserPath(const FString& Path);

	/*
	 * Opens an asset editor for the specified asset.
	 * @param AssetPath The path to the asset to open, e.g. '/Game/Meshes/SM_Cube'.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static void OpenEditorForAsset(const FString& AssetPath);

	/*
	 * Gets the list of assets currently open in asset editors.
	 * @return A list of package paths to the assets open in asset editors.
	 */
	UFUNCTION(meta = (AICallable), Category = "EditorAppToolset")
	static TArray<FString> GetOpenAssets();

private:
	static TSharedPtr<FJsonObject> CVarToJson(IConsoleObject* CVar);

	friend class FEditorAppToolsetSpec;
};
