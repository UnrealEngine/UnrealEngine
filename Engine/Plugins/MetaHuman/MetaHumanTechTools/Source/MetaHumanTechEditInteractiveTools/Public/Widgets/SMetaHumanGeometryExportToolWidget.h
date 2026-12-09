// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API METAHUMANTECHEDITINTERACTIVETOOLS_API

class IDetailsView;
class UMetaHumanGeometryExportInteractiveTool;

/** Details panel with an export action pinned below its scrolling options. */
class SMetaHumanGeometryExportToolWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanGeometryExportToolWidget)
	{
	}
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, UMetaHumanGeometryExportInteractiveTool* InTool);

private:
	TWeakObjectPtr<UMetaHumanGeometryExportInteractiveTool> Tool;
	TSharedPtr<IDetailsView> DetailsView;
};

#undef UE_API
