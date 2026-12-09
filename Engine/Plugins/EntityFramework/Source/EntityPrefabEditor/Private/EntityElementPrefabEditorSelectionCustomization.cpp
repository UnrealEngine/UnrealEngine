// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityElementPrefabEditorSelectionCustomization.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Entity.h"
#include "EntityTypedElementInterfaces.h"
#include "EntityTypedElementSupport.h"
#include "Origin.h"
#include "SceneGraphEditorUtil.h"
#include "TransformEntityComponent.h"

FTypedElementHandle FEntityElementPrefabEditorSelectionCustomization::GetSelectionElement(
	const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle,
	FTypedElementListConstRef InCurrentSelection,
	const ETypedElementSelectionMethod InSelectionMethod)
{
	if (verse::entity* const Entity = UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle))
	{
		// This goes up the hierarchy to select a parent prefab if needed, then to the nearest ancestor the editing scope can reach
		UE::SceneGraphEditorUtil::FGetHierarchyEntityToSelectOptions Options;
		Options.SelectionSetName = SelectionSet;
		Options.bAvoidRoot = true;
		Options.EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();
		if (const verse::entity* const EntityToSelect = UE::SceneGraphEditorUtil::GetHierarchyEntityToSelect(Entity, Options))
		{
			// Convert result back to typed element thing so we can pass it to the appropriate interface
			return UE::EntityTypedElementSupport::AcquireTypedElementHandle(EntityToSelect, true);
		}
	}

	// This might be an entity that got deleted and the element hasn't been thrown out yet.
	return FTypedElementHandle();
}

void FEntityElementPrefabEditorSelectionCustomization::GetNormalizedElements(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle,
	FTypedElementListConstRef InSelectionSet,
	const FTypedElementSelectionNormalizationOptions& InNormalizationOptions,
	FTypedElementListRef OutNormalizedElements)
{
	FEntityElementLevelEditorSelectionCustomization::GetNormalizedElementsImpl(InElementSelectionHandle, InSelectionSet, InNormalizationOptions, OutNormalizedElements);
}

