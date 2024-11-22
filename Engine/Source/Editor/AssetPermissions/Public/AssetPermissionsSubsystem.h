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
	/**
	 * Return the asset permissions factory for the given object context.
	 * 
	 * @param ForObject		Input context.
	 * @return The asset permissions factory registered for the input context, or the default
	 *         asset permissions factory instance if no unique factory instance was registered.
	 */
	UAssetPermissionsFactory* GetAssetPermissionsFactory(const UObject* ForObject) const;

	/**
	 * Return the asset permissions factory for the given asset data context.
	 *
	 * @param ForAsset		Input context.
	 * @return The asset permissions factory registered for the input context, or the default
	 *         asset permissions factory instance if no unique factory instance was registered.
	 */
	UAssetPermissionsFactory* GetAssetPermissionsFactory(const FAssetData& ForAsset) const;

	/**
	 * Return the asset permissions factory for the given input context string.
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
	UAssetPermissionsFactory* GetAssetPermissionsFactory(const FStringView ForContext = FString()) const;

	/**
	 * Find or add a unique asset permissions factory for the given object context.
	 *
	 * @param ForObject		Input context.
	 * @return The asset permissions factory that's registered for the input context.
	 */
	UAssetPermissionsFactory* FindOrAddAssetPermissionsFactory(const UObject* ForObject);

	/**
	 * Find or add a unique asset permissions factory for the given asset data context.
	 *
	 * @param ForAsset		Input context.
	 * @return The asset permissions factory that's registered for the input context.
	 */
	UAssetPermissionsFactory* FindOrAddAssetPermissionsFactory(const FAssetData& ForAsset);

	/**
	 * Find or add a unique asset permissions factory for the given string context.
	 *
	 * @param ForContext	Input context.
	 * @return The asset permissions factory that's registered for the input context.
	 */
	UAssetPermissionsFactory* FindOrAddAssetPermissionsFactory(const FStringView ForContext);

	/**
	 * Resets the subsystem and clears all registered asset permissions factories.
	 */
	void ClearAssetPermissions();

protected:
	/** Begin USubsystem interface */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	/** End USubsystem interface */

private:
	/** Default permissions factory. Used as a fallback when no context is specified. */
	UPROPERTY()
	TObjectPtr<UAssetPermissionsFactory> DefaultAssetPermissionsFactory;

	/** Registered asset permissions factory objects. One factory per unique context. */
	UPROPERTY()
	TMap<FString, TObjectPtr<UAssetPermissionsFactory>> AssetPermissionsFactories;
};
