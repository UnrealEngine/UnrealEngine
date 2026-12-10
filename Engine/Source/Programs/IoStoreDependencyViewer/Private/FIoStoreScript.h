// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Map.h"

/**
 * Script action enum - represents each type of operation a script can perform
 */
enum class EIoStoreScriptAction
{
	LoadCloudBuild,      // Download and load a cloud build
	LoadCloudBuildIni,   // Load from a download.ini file (previously downloaded build)
	LoadDirectory,       // Load from a local directory
	ListBuilds,          // Query cloud builds and write JSON
	Wait,                // Wait/sleep for N seconds
	ExportAssets,        // Write assets JSON
	ExportContainerAssets, // Write the assets justifying one container's cross-container edges
	ExportDeps,          // Write dependencies JSON
	SelectAsset,         // Set asset search filter
	ClearSelection,      // Deselect the current asset
	SetViewMode,         // Set the graph "View:" combo
	SetContainerVariant, // Set the "Follow:" container-variant combo
	ExportViewState,     // Write the current UI state as JSON (for GUI tests)
	SetGraphDepth,       // Set the "Graph Depth:" spinner
	SetReferencerDepth,  // Set the "Referencer Depth:" spinner
	SetMatchTags,        // Toggle the "Match tags" checkbox
	SetAssetSearch,      // Set the asset list's search filter
	SetGraphSearch,      // Set the graph regex filter
	ZoomToFit,           // Press Zoom to Fit
	ToggleCluster,       // Open or close a collapsed dependency cycle in the container view
	SetContainerLayout,  // Choose the container view arrangement (Clustered / Layered)
	SetMaxEdges,         // How many of the heaviest pak edges to draw; 0 for all
	SetClusterThreshold, // How tightly coupled two paks must be to be ringed together
	Screenshot,          // Capture the window to a PNG
	Quit,                // Close the app (0; 1 if an export ran over a partial load, unless -AllowPartialLoad)
};

/**
 * Single step in a script - action plus parameters
 */
struct FIoStoreScriptStep
{
	EIoStoreScriptAction Action;
	TMap<FString, FString> Params;  // Per-action key-value parameters (all params are strings, parsed as needed)

	FIoStoreScriptStep() : Action(EIoStoreScriptAction::Quit) {}
	FIoStoreScriptStep(EIoStoreScriptAction InAction) : Action(InAction) {}
};

/**
 * IoStore script - a sequence of steps to execute
 */
struct FIoStoreScript
{
	TArray<FIoStoreScriptStep> Steps;

	/**
	 * Load script from JSON file
	 * @param FilePath - Path to script JSON file
	 * @param OutScript - Loaded script (only valid if function returns true)
	 * @param OutError - Error message if loading fails
	 * @return true if script loaded successfully
	 */
	static bool LoadFromFile(const FString& FilePath, FIoStoreScript& OutScript, FString& OutError);
};
