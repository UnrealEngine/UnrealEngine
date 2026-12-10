// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Factories/TedsEditorHierarchyFactory.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogTedsObjectHierarchy, Log, All);

FName UTedsEditorHierarchyFactory::EditorObjectHierarchyName("EditorObjectHierarchy");

namespace UE::Editor::DataStorage::Private::ObjectHierarchy
{
	// A/B switch for the backend of EditorObjectHierarchy. Read once, when the hierarchy is registered at TEDS startup.
	static bool bUseRelationsBackend = false;

	static FAutoConsoleVariableRef CVarUseRelationsBackend(
		TEXT("TEDS.Feature.ObjectHierarchy.UseRelationsBackend"),
		bUseRelationsBackend,
		TEXT("When true, the TEDS EditorObjectHierarchy (outliner hierarchy) is registered with the TEDS Relations backend instead of ")
		TEXT("the Legacy adjacency-list backend. Read once at TEDS startup; set it from the command line (-dpcvars= or -ini:) or ")
		TEXT("an ini file. It can't be changed at runtime."),
		ECVF_ReadOnly);
}

void UTedsEditorHierarchyFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	namespace ObjectHierarchy = UE::Editor::DataStorage::Private::ObjectHierarchy;

	const bool bUseRelations = ObjectHierarchy::bUseRelationsBackend;

	FHierarchyRegistrationParams WorldHierarchyParams
	{
		.Name = EditorObjectHierarchyName,
		.bEnableParentChangedColumn = true
	};
	WorldHierarchyParams.Backend = bUseRelations
		? FHierarchyRegistrationParams::EBackend::Relations
		: FHierarchyRegistrationParams::EBackend::Legacy;

	const FHierarchyHandle Handle = DataStorage.RegisterHierarchy(WorldHierarchyParams);

	UE_LOGF(LogTedsObjectHierarchy, Log, "TEDS %ls registered with the %ls backend (TEDS.Feature.ObjectHierarchy.UseRelationsBackend=%d)%ls.",
		*EditorObjectHierarchyName.ToString(),
		bUseRelations ? TEXT("Relations") : TEXT("Legacy"),
		bUseRelations ? 1 : 0,
		DataStorage.IsValidHierarchyHandle(Handle) ? TEXT("") : TEXT(" but registration FAILED"));
}