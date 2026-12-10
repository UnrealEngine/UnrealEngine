// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "ContentSourcesBarMenuContext.generated.h"

namespace UE::Editor::ContentBrowser
{
	class IContentSource;

	/** The right-click menu of the content sources bar. Extend it with UToolMenus; its context is UContentSourcesBarMenuContext */
	inline const FName ContentSourcesBarContextMenuName(TEXT("ContentBrowser.SourceBar.ContextMenu"));
}

/** The context of the right-click menu of the content sources bar of one Content Browser */
UCLASS(MinimalAPI)
class UContentSourcesBarMenuContext : public UObject
{
	GENERATED_BODY()

public:
	/** The content source of the clicked button. Null for a click beside the buttons */
	TWeakPtr<UE::Editor::ContentBrowser::IContentSource> ContentSource;

	/** The name of ContentSource, or None */
	FName ContentSourceName;
};
