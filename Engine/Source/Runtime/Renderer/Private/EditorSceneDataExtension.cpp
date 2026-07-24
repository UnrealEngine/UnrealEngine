// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorSceneDataExtension.h"

#if WITH_EDITOR

#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrivate.h"

IMPLEMENT_SCENE_EXTENSION(FEditorSceneDataExtension);

FEditorSceneDataExtension::FEditorSceneDataExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, PrimitivesSelected(InScene.PrimitiveData)
{
}

bool FEditorSceneDataExtension::ShouldCreateExtension(FScene& InScene)
{
	return GIsEditor;
}

void FEditorSceneDataExtension::UpdatePrimitiveSelectedState(const FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bIsSelected)
{
	const FPersistentPrimitiveIndex PersistentIndex = PrimitiveSceneInfo->GetPersistentIndex();
	if (PrimitivesSelected.IsValidId(PersistentIndex))
	{
		PrimitivesSelected.Set(PersistentIndex, bIsSelected);
	}
}

class FEditorSceneDataExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FEditorSceneDataExtensionUpdater, FEditorSceneDataExtension);

public:
	FEditorSceneDataExtensionUpdater(FEditorSceneDataExtension& InExtension)
		: Extension(InExtension)
	{
	}

	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
	{
		const auto AddedFilter = Extension.Scene.PrimitiveData.MakeFilter().IncludeAdded();
		for (FPersistentPrimitiveIndex PersistentIndex : Extension.Scene.PrimitiveData.GetIdView(AddedFilter))
		{
			const FPrimitiveSceneInfo* PrimitiveSceneInfo = Extension.Scene.GetPrimitiveSceneInfo(PersistentIndex);
			Extension.PrimitivesSelected.Set(PersistentIndex,
				PrimitiveSceneInfo->Proxy->WantsEditorEffects() || PrimitiveSceneInfo->Proxy->IsSelected());
		}
	}

private:
	FEditorSceneDataExtension& Extension;
};

ISceneExtensionUpdater* FEditorSceneDataExtension::CreateUpdater()
{
	return new FEditorSceneDataExtensionUpdater(*this);
}

#endif // WITH_EDITOR
