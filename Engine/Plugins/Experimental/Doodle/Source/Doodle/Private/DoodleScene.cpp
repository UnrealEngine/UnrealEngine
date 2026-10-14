// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleScene.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

namespace UE::Doodle
{

FGuid FDoodleScene::GetGeometryChangeId() const
{
	return GeometryChangeId.IsValid()
		? GeometryChangeId
		: ChangeId;
}

void FDoodleScene::MarkDirty(ESceneChangeType InChangeType)
{
	if (InChangeType == ESceneChangeType::None)
	{
		return;
	}

	GeometryChangeId = GetGeometryChangeId();
	ChangeId = FGuid::NewGuid();

	if (EnumHasAnyFlags(InChangeType, ESceneChangeType::Geometry))
	{
		GeometryChangeId = ChangeId;
	}
}

SIZE_T FDoodleScene::GetAllocatedSize() const
{
	return Lines.GetAllocatedSize()
		+ FreeLines.GetAllocatedSize()
		+ Lassos.GetAllocatedSize()
		+ Ellipses.GetAllocatedSize()
		+ Rectangles.GetAllocatedSize()
		+ Triangles.GetAllocatedSize()
		+ Arrows.GetAllocatedSize();
}

const FDoodleScene& UDoodleSceneObject::GetScene() const
{
	return Scene;
}

FDoodleScene& UDoodleSceneObject::GetSceneMutable()
{
	return Scene;
}

void UDoodleSceneObject::SetGlobalOpacity(float InGlobalOpacity)
{
	GlobalOpacity = FMath::Clamp(InGlobalOpacity, 0.f, 1.f);
}

bool UDoodleSceneObject::IsEditorOnly() const
{
	return true;
}

FName UDoodleSceneObject::GetGlobalOpacityPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UDoodleSceneObject, GlobalOpacity);
}

} // UE::Doodle
