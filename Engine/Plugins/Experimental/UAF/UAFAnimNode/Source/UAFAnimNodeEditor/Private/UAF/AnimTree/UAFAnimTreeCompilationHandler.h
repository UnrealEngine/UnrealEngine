// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetCompilationHandler.h"

namespace UE::UAF::AnimNodeEditor
{
	/**
	 * Compile status for anim trees.
	 */
	class FUAFAnimTreeCompilationHandler : public UE::UAF::Editor::FAssetCompilationHandler
	{
	public:
		explicit FUAFAnimTreeCompilationHandler(const UObject* InAsset);

	private:
		// IAssetCompilationHandler interface
		virtual UE::UAF::Editor::FCompilationResult GetCompilationResult(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, const UObject* InAsset) const override;
	};
}
