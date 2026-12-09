// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"
#include "Components/AssetComponentHelpers.h"
#include "EntityEditorModule.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h"
#include "PackedMesh.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::PackedMeshEditor::Private
{
	/**
	 * Answers the lookups made by asset class, which select these utilities for a packed mesh: placing or dropping one finds the
	 * mesh_component class whose Mesh names it. The lookups made by component class answer from the utilities the component editor
	 * registered for mesh_component.
	 */
	class FPackedMeshAssetComponentEditorUtilities : public FAssetComponentEditorUtilities
	{
	public:
		virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const override
		{
			const verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(InComponent);
			return MeshComponent != nullptr ? FTopLevelAssetPath(MeshComponent->Mesh->GetSoftObjectPath().ToString()) : FTopLevelAssetPath();
		}
	};
}

class FPackedMeshEditorModule : public FDefaultModuleImpl
{
public:
	virtual void StartupModule() override
	{
		// The component editor registers mesh_component first, so the lookups made by component class keep answering from its utilities.
		FModuleManager::Get().LoadModuleChecked<IModuleInterface>(TEXT("ComponentEditor"));
		FEntityEditorModule& EntityEditorModule = FModuleManager::Get().LoadModuleChecked<FEntityEditorModule>(TEXT("EntityEditor"));
		EntityEditorModule.GetAssetComponentHelpers().RegisterEditorUtilities(verse::mesh_component::StaticClass(), UPackedMesh::StaticClass(), MakeShared<UE::PackedMeshEditor::Private::FPackedMeshAssetComponentEditorUtilities>());
		MeshComponentClassPath = verse::mesh_component::StaticClass()->GetClassPathName();
		PackedMeshClassPath = UPackedMesh::StaticClass()->GetClassPathName();
	}

	/** Reverses the editor utilities registered in StartupModule. */
	virtual void ShutdownModule() override
	{
		if (FEntityEditorModule* EntityEditorModule = FModuleManager::Get().GetModulePtr<FEntityEditorModule>(TEXT("EntityEditor")))
		{
			EntityEditorModule->GetAssetComponentHelpers().UnregisterEditorUtilities(MeshComponentClassPath, PackedMeshClassPath);
		}
	}

private:
	/** Class paths registered in StartupModule. The exit purge destroys the Verse class behind mesh_component before modules shut down, so ShutdownModule must not call StaticClass. */
	FTopLevelAssetPath MeshComponentClassPath;
	FTopLevelAssetPath PackedMeshClassPath;
};

IMPLEMENT_MODULE(FPackedMeshEditorModule, PackedMeshEditor);
