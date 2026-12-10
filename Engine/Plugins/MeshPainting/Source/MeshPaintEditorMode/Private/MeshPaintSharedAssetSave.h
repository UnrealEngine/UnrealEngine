// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UStaticMeshComponent;

namespace UE::MeshPaintEditorMode
{
	/** Asks for a location, then moves the component's own mesh paint texture into a new shared texture asset the component references. */
	void SaveMeshPaintTextureToSharedAsset(UStaticMeshComponent* StaticMeshComponent);
}
