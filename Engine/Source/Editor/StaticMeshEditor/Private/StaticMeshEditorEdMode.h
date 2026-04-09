// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EdMode.h"

/**
 * EdMode for the StaticMeshEditor, that enables various ITF functionality.
 */
class FStaticMeshEditorEdMode : public FEdMode
{
public:
	static inline const FEditorModeID Id = TEXT("StaticMeshEditorEdMode");

	virtual bool ShouldDrawWidget() const override { return true; }
	virtual bool RequiresLegacyViewportInteractions() const override { return false; }
};
