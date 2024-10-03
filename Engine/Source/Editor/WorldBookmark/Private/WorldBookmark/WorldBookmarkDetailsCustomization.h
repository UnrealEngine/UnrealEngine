// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "EditorUndoClient.h"

class UWorldBookmark;

/** UI customization for UWorldBookmark */
class FWorldBookmarkDetailsCustomization : public IDetailCustomization, public FEditorUndoClient
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	FWorldBookmarkDetailsCustomization();
	~FWorldBookmarkDetailsCustomization();

protected:
	//~ Begin IDetailCustomization Interface.
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization Interface.

	/** FEditorUndoClient interface */
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	/** End FEditorUndoClient interface */

	void RefreshCustomDetail();

private:
	/** The detail builder for this cusomtomisation. */
	IDetailLayoutBuilder* CachedDetailBuilder;
};
