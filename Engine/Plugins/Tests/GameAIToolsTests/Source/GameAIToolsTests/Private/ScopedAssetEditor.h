// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Editor.h"
#include "Misc/CoreMiscDefines.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace UE::GameAIToolsTests
{
	/** Opens the asset's editor, and closes every editor of the asset when destroyed. */
	class FScopedAssetEditor
	{
	public:
		explicit FScopedAssetEditor(UObject& InAsset)
			: Asset(&InAsset)
			, AssetEditors(GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditors->OpenEditorForAsset(Asset);
			Instance = AssetEditors->FindEditorForAsset(Asset, /*bFocusIfOpen*/false);
		}

		~FScopedAssetEditor()
		{
			AssetEditors->CloseAllEditorsForAsset(Asset);
		}

		UE_NONCOPYABLE(FScopedAssetEditor);

		/** The editor opened for the asset; null when none opened. */
		IAssetEditorInstance* GetInstance() const
		{
			return Instance;
		}

	private:
		UObject* Asset = nullptr;
		UAssetEditorSubsystem* AssetEditors = nullptr;
		IAssetEditorInstance* Instance = nullptr;
	};
}
