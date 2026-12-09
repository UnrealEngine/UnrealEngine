// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/NotNull.h"
#include "UObject/InstanceDataTransforms.h"
#include "TedsAlertColumns.h"
#include "TedsAlerts.h"

class AActor;

namespace UE::InstanceDataObjectFixupTool::Utils
{
	TObjectPtr<UObject> GetInstanceDataObjectFromSelectedClassPath(const FTopLevelAssetPath& ClassPath, TObjectPtr<UObject>* OutOwner = nullptr);

	void ApplyTransforms(const TWeakPtr<TMap<FTopLevelAssetPath, FInstanceDataTransformSet>>& StagedTransformsWeak, UObject*& IDO, TNotNull<UObject*> Owner);

	bool ContainsPath(const FTopLevelAssetPath& Parent, const FTopLevelAssetPath& Candidate);

	namespace Snapshot
	{
		constexpr EObjectFlags FlagsToAdd = RF_Transient | RF_DuplicateTransient;
		constexpr EObjectFlags FlagsToRemove = RF_Public | RF_Standalone;

		bool IsASnapshot(const UObject* Instance);
	}

	void UpdateTedsIdoAlertColumn(
		Editor::DataStorage::ICoreProvider* Storage,
		Editor::DataStorage::RowHandle Row,
		const uint32 InstanceWithIdoCount
	);

	// Resolves the object that owns a placeholder: an entity or component placeholder's Scene Graph parent, otherwise
	// the nearest entity, component, actor, or asset up the outer chain (e.g. the device actor owning a Verse
	// creative_device placeholder, or the Character Definition asset owning an npc_behavior placeholder). nullptr when nothing owns it.
	UObject* GetOwningObjectForPlaceholder(TNotNull<const UObject*> PlaceholderObject);

	// The owning object when it is an actor; nullptr for placeholders owned by an entity, a component, or an asset.
	AActor* GetOwningActorForPlaceholder(TNotNull<const UObject*> PlaceholderObject);
}

