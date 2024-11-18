// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"

#include "AssetPermissionsSubsystem.generated.h"

class UAssetPermissionsFactory;

/**
 * Editor subsystem for creating/registering asset permissions. One permissions
 * object will be created/registered per object, asset, path or custom ID string.
 */
UCLASS()
class ASSETPERMISSIONS_API UAssetPermissionsSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Default constructor. */
	UAssetPermissionsSubsystem();

	/**
	 * Return a unique asset permissions factory for the given object context.
	 * Note: A NULL/invalid context will return the default permissions factory.
	 * 
	 * @param ForObject		Input context.
	 * @return The asset permissions factory registered for the input context.
	 */
	UAssetPermissionsFactory* GetAssetPermissionsFactory(const UObject* ForObject);

	/**
	 * Return a unique asset permissions factory for the given asset context.
	 *
	 * @param ForAsset		Input context.
	 * @return The asset permissions factory registered for the input context.
	 */
	UAssetPermissionsFactory* GetAssetPermissionsFactory(const FAssetData& ForAsset);

	/**
	 * Return a unique asset permissions factory for the given string context.
	 * 
	 * Note: The input context can represent any valid string. However, path strings are a special case.
	 * If the context represents a valid path, we also check the package name as well as the package root.
	 * This allows permissions to be set on the actual asset itself, to allow for overriding package rules.
	 * 
	 * Example:
	 * 
	 *	Object path - /MyPlugin/MyContent.MyAsset
	 *	Each of the subpaths may be registered separately:
	 * 
	 *	/MyPlugin						// Root level permissions
	 *	/MyPlugin/MyContent				// Package level permissions
	 *	/MyPlugin/MyContent.MyAsset		// Per-asset permission overrides
	 * 
	 * The caller is expected to handle inheriting and/or overriding of asset permission rules at each level.
	 *
	 * @param ForContext	Input context. Default value is the empty string.
	 * @return The asset permissions factory registered for the input context.
	 *		   An empty input string will return the default permissions factory.
	 */
	UAssetPermissionsFactory* GetAssetPermissionsFactory(const FStringView ForContext = FString());

private:
	/** Default permissions factory. Used as a fallback when no context is specified. */
	UPROPERTY()
	TObjectPtr<UAssetPermissionsFactory> DefaultAssetPermissionsFactory;

	/** Registered asset permissions factory objects. One factory per unique context. */
	UPROPERTY()
	TMap<FString, TObjectPtr<UAssetPermissionsFactory>> AssetPermissionsFactories;
};
