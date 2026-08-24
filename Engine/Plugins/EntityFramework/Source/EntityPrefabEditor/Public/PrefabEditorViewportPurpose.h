// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/NameTypes.h"

namespace UE::EntityPrefabEditor
{
	/** Namespace of the widget purpose the Entity Prefab Editor creates its viewport from. */
	inline const FName ViewportPurposeNamespace = TEXT("PrefabEditor");

	/** Name of the widget purpose the Entity Prefab Editor creates its viewport from. */
	inline const FName ViewportPurposeName = TEXT("Viewport");

	/**
	 * The ID of the widget purpose the Entity Prefab Editor creates its viewport from.
	 */
	inline Editor::DataStorage::IUiProvider::FPurposeID GetViewportPurposeID(const FName& InViewportPurposeNamespace = ViewportPurposeNamespace)
	{
		return Editor::DataStorage::IUiProvider::FPurposeInfo(
			InViewportPurposeNamespace, ViewportPurposeName, NAME_None).GeneratePurposeID();
	}
}
