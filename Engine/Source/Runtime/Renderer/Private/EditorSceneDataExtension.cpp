// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	const SceneData::FPrimitiveId ScenePrimitiveId = PrimitiveSceneInfo->GetSceneDataId();
	if (PrimitivesSelected.IsValidId(ScenePrimitiveId))
	{
		PrimitivesSelected.Set(ScenePrimitiveId, bIsSelected);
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
		for (SceneData::FPrimitiveId ScenePrimitiveId : Extension.Scene.PrimitiveData.GetIdView(AddedFilter))
		{
			const FPrimitiveSceneInfo* PrimitiveSceneInfo = Extension.Scene.GetPrimitiveSceneInfo(ScenePrimitiveId);
			Extension.PrimitivesSelected.Set(ScenePrimitiveId,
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
