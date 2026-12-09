// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IPropertyHandle;
class UObject;
struct FAssetData;

namespace CompositeCustomizationHelpers
{

/** Optional callbacks for querying and clearing Sequencer spawnable bindings on customized camera-actor owners. */
struct FCameraActorSpawnableCallbacks
{
	TFunction<bool(const UObject*)> HasSpawnableBinding;
	TFunction<void(UObject*)> ClearSpawnableBinding;
};

/**
 * Customize a CameraActor soft object property to show an actor picker filtered to actors with a UCameraComponent.
 * Shows transient actors (e.g. Sequencer spawnables) in the picker.
 */
void CustomizeCameraActorProperty(IDetailLayoutBuilder& DetailLayout, TSharedPtr<IPropertyHandle> CameraActorHandle);

/**
 * Customize an existing IDetailPropertyRow for a CameraActor soft object property with optional spawnable-binding callbacks.
 * Shows an actor picker filtered to actors with a UCameraComponent, including transient actors (e.g. Sequencer spawnables).
 */
void CustomizeCameraActorPropertyRow(
	IDetailPropertyRow& PropertyRow,
	TSharedPtr<IPropertyHandle> CameraActorHandle,
	const FCameraActorSpawnableCallbacks& SpawnableCallbacks = FCameraActorSpawnableCallbacks{});

/**
 * Asset filter predicate that consults the property's AllowedClasses / DisallowedClasses metadata.
 * Returns true (filter the asset OUT) when the asset's class is not a child of any AllowedClasses entry,
 * or when it is a child of a DisallowedClasses entry. Returns false (keep the asset) when the metadata
 * is empty or absent. Use as the OnShouldFilterAsset predicate for asset pickers so the metadata on the
 * UPROPERTY remains the single source of truth.
 */
bool ShouldFilterAssetByAllowedClasses(const FAssetData& AssetData, const TSharedRef<IPropertyHandle>& PropertyHandle);

} // namespace CompositeCustomizationHelpers
