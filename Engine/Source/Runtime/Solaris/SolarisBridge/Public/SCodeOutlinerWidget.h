// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "uLang/Syntax/VstNode.h"

// Forward declarations
namespace Verse
{
	class CVplModel;
}
class SWidget;
class FVersaTileSourceControlHelpers;

DECLARE_DELEGATE_OneParam(FOnVerseExplorerSelected, const uLang::CUTF8StringView&);
DECLARE_DELEGATE_OneParam(FOnCodeOutlinerSelected, Verse::Vst::TNodeRef<Verse::Vst::Node>);
DECLARE_DELEGATE_RetVal_OneParam(Verse::Vst::TNodePtr<Verse::Vst::Node> /** OutNode */, FOnVstNodeRequested, const uLang::CUTF8StringView& /** InPath */);

enum class ECodeOutlinerViewType : uint8
{
	FilesAndDirectoriesOnly,
	SymbolsOnly,
	//FilesAndDirectoriesWithSymbols -- not currently supported 
 };

class ICodeOutliner
{
public:
	virtual void RefreshDirectoryTreeSource(const uLang::CUTF8StringView& NewProjectDirectory) = 0; 
	virtual void RefreshCodeOutlinerModel(const TSharedRef<Verse::CVplModel>& InModel) = 0;
    virtual void RebuildTree() = 0;
	virtual void DirectSelect(Verse::Vst::TNodeRef<Verse::Vst::Node> InNode) = 0;
	virtual void UpdateProject(const Verse::Vst::TNodePtr<Verse::Vst::Project>& InProject) = 0;
    virtual void UpdateProjectContentDirs(TArray<uLang::CUTF8String> InProjectContentDirs) = 0;
	virtual TArray<uLang::CUTF8StringView> GetSelectedItemPaths() const = 0;
	virtual TSharedRef<SWidget> AsWidget() = 0;
};

TSharedRef<ICodeOutliner> CreateNewCodeOutlinerWidget(const TSharedPtr<Verse::CVplModel>& VplModel, const Verse::Vst::TNodePtr<Verse::Vst::Project>& ProjectVst, const TSharedRef<FVersaTileSourceControlHelpers>& InSourceControlHelper, FOnVerseExplorerSelected OnSelected, FOnVstNodeRequested InOnVstNodeRequested, const ECodeOutlinerViewType InView);
