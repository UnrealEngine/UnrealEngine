// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UStaticMeshComponent;

namespace UE::MeshPaintEditorMode
{
	/** Asks for a location, then moves the component's own mesh paint texture into a new shared texture asset the component references. */
	void SaveMeshPaintTextureToSharedAsset(UStaticMeshComponent* StaticMeshComponent);
}
