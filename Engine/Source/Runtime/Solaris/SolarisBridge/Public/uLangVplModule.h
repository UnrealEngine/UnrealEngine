// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Delegates/DelegateCombinations.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Syntax/VstNode.h" // for Vst::Node
#include "SCodeOutlinerWidget.h"

/* IULangVplModule
 ******************************************************************************/

// Forward declarations
class SWidget;
class IVplIde;
class IVplHost;
class ISolIdeDataSource;
class ISolarisIde;
class IVersaTilesIde;
class IVstTreeView;
class SDockTab;
class SWindow;
class FVersaTileSourceControlHelpers;
struct FVisualVerseBuildDelegates;

namespace Verse 
{
class CVplModel;
}

namespace uLang 
{
enum class EVersaTilesIdeLayout : uint32;
}

enum class ECodeOutlinerViewType : uint8;

class IULangVplModule : public IModuleInterface
{
public:
	static inline IULangVplModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IULangVplModule>("ProtoLem");
	}

	/**
	 * Creates a VPL widget, provided the given model. Uses the supplied Vst
	 * to generate program tiles from.
	 */
	virtual TSharedRef<IVplHost> MakeVplWidget(const TSharedRef<ISolIdeDataSource>& DataSource) = 0;
	
	/**
	 * Creates a VPL Ide, opening document tabs for each Verse file in the supplied Verse project 
	 */
	virtual TSharedRef<IVersaTilesIde> MakeVplIdeWidget(const uLang::CUTF8String& ProjectFilePath, const uLang::CUTF8String& Document, const uLang::EVersaTilesIdeLayout InDisplayType, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const FVisualVerseBuildDelegates& Config, const TSharedPtr<SWindow> ConstructUnderWindow) = 0;
	/**
	 * Set the Dev env for the VPL module to communicate with 
	 */
	virtual void SetDevEnv(const TSharedRef<ISolarisIde> InDevEnv) = 0; 
	virtual TSharedPtr<ISolarisIde> GetDevEnv() = 0;

	/**
	 * Creates a TreeView widget for visualizing the Vst -- handy for
	 * development/debug visualization.
	 */
	virtual TSharedRef<SWidget> MakeVstTreeWidget(const TSharedRef<ISolIdeDataSource>& DataSource) = 0;

	/**
	 * Creates a TreeView widget for visualizing the Vst -- handy for
	 * development/debug visualization.
	 */
	virtual TSharedRef<IVstTreeView> MakeVstTree(const TSharedRef<ISolIdeDataSource>& DataSource) = 0;

	/**
	 * Creates a Code Outliner widget for visualizing code
	 * class visualization.
	 */
	virtual TSharedRef<ICodeOutliner> MakeCodeOutliner(const TSharedPtr<ISolIdeDataSource>& DataSource, const Verse::Vst::TNodePtr<Verse::Vst::Project>& ProjectVst, const TSharedRef<FVersaTileSourceControlHelpers>& InSourceControlHelper, FOnVerseExplorerSelected InOnSelected, FOnVstNodeRequested InOnVstNodeRequested, const ECodeOutlinerViewType InView) = 0;

	/**
	 * Find the Model associated w/ the supplied data source 
	 */
	virtual TSharedRef<Verse::CVplModel> FindOrAddModel_ForDataSource(const TSharedRef<ISolIdeDataSource>& DataSource) = 0;

    /**
     * Block the Directory Watcher from updating
     */
    virtual void BlockDirectoryWatcher(const bool bBlock) = 0;
};

