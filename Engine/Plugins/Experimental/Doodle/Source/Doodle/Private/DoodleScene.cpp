// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleScene.h"

namespace UE::Doodle
{

void FDoodleScene::MarkDirty()
{
	ChangeId = FGuid::NewGuid();
}

const FDoodleScene& UDoodleSceneObject::GetScene() const
{
	return Scene;
}

FDoodleScene& UDoodleSceneObject::GetSceneMutable()
{
	return Scene;
}

} // UE::Doodle
