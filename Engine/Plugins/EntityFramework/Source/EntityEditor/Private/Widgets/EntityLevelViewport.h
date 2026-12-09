// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SLevelViewport.h"
#include "DataStorage/Handles.h"

namespace UE::Editor
{
class FViewportDropHandler;	
}

namespace UE::Editor
{

class SEntityLevelViewport : public SLevelViewport
{
public:
	SLATE_BEGIN_ARGS( SEntityLevelViewport )
		{}
		
		SLATE_ARGUMENT( TWeakPtr<ILevelEditor>, ParentLevelEditor )
		SLATE_ARGUMENT( TSharedPtr<FLevelEditorViewportClient>, LevelEditorViewportClient )
	SLATE_END_ARGS()

	SEntityLevelViewport();
	~SEntityLevelViewport();

	void Construct(const FArguments& InArgs, const FAssetEditorViewportConstructionArgs& InConstructionArgs);
	
	static void RegisterViewportType();
	
protected:
	virtual void OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
	virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
	virtual void OnDragLeave(const FDragDropEvent& InputEvent) override;
	virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
	
protected:
	TUniquePtr<FViewportDropHandler> DropHandler;

	/** Editor Scope Tree row for this viewport, parented to the level editor scope. */
	DataStorage::RowHandle ScopeRow = DataStorage::InvalidRowHandle;
};

}
