// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Types/ISlateMetaData.h"

class SEditorViewport;

/**
 * Tags the SViewport inside an SEditorViewport with the SEditorViewport that owns it.
 * FEditorViewportClient::AddAssociation reads it to find its editor viewport widget, because the association fires
 * inside FSceneViewport::Create, before the SViewport has been placed under its owner.
 */
class FEditorViewportOwnerMetaData : public ISlateMetaData
{
public:
	SLATE_METADATA_TYPE(FEditorViewportOwnerMetaData, ISlateMetaData)

	explicit FEditorViewportOwnerMetaData(const TWeakPtr<SEditorViewport>& InOwner)
		: Owner(InOwner)
	{
	}

	TWeakPtr<SEditorViewport> Owner;
};
