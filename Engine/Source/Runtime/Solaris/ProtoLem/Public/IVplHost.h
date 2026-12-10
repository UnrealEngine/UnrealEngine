// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/UICommandInfo.h"
#include "Types/SlateEnums.h"
#include "VerseAssist.h"
#include "uLang/Syntax/VstNode.h"

class IVplWidget;
class SWidget;
class FReply;
class IErrorListWidget;
struct FVplCursorLocation;

namespace Verse {
	namespace Vst { struct Node; }
	class FTile;
}

DECLARE_DELEGATE_TwoParams(FOnTileCursorChanged, const TSharedPtr<Verse::FTile>&, ESelectInfo::Type)
DECLARE_DELEGATE(FOnSave)
DECLARE_DELEGATE(FOnLoad)
DECLARE_DELEGATE_OneParam(FOnGoToDef, const uLang::VerseAssist::SDefinition)
DECLARE_DELEGATE_RetVal(TSharedPtr<IErrorListWidget>, FOnGetErrorWidget)

class IVplHost
{
public:
	virtual TSharedRef<SWidget>  AsWidget() = 0;
	virtual TSharedPtr<IVplWidget> GetVplWidget() = 0;
	virtual TSharedPtr<IVplHost> GetOuterHost() = 0;
	virtual TSharedPtr<IVplHost> GetNTM() = 0;
	virtual FReply FocusSearchBox() = 0;
	virtual void ToggleInFileSearch(const TSharedPtr<Verse::FTile>& Context, bool bInterlineSelection) = 0;
	virtual bool RefreshDataSource() = 0;
	virtual bool RequestNav(Verse::Vst::TNodePtr<Verse::Vst::Node> VstNode) = 0;
	virtual bool RequestNav(Verse::Vst::TNodeRef<Verse::Vst::Node> VstNode) = 0;
	virtual bool RequestNav(int32 LineNumber) = 0;
	virtual void SetOnCursorChanged(FOnTileCursorChanged TileCursorChangedHandler) = 0;
	virtual void SetSave(FOnSave SaveHandler) = 0;
	virtual void SetLoad(FOnLoad LoadHandler) = 0;
	virtual void SetGoToDef(FOnGoToDef GoToDefHandler) = 0;
	virtual void SetGetErrorWidget(FOnGetErrorWidget OnGetErrorWidgetHandler) = 0;
	virtual FVplCursorLocation* GetCursorLoc() = 0;
	virtual bool IsTileMenuRequested() const = 0;
	virtual void SetActiveTileMenuFilters(const uLang::VerseAssist::ESearchFilters Filters) = 0;
	virtual uLang::VerseAssist::ESearchFilters GetActiveTileMenuFilters() = 0;
	
	/** 
	 * Interface for allowing the host to be driven programmatically
	 * by other clients (integration tests, script commands etc.)
	 *
	 * @param CommandId    The ID of the command to execute. This must be the same name as that stored in the `FUICommandInfo`.
	 * @return             `true` if the command executed successfully, `false` otherwise.
	 */
	virtual bool ExecuteCommandWithName(const FString& CommandId) = 0;

	/** 
	 * Interface for allowing the host to be driven programmatically by other clients (Automation Driver, etc.).
	 * 
	 * @param CommandId 	The ID of the command to get the command info for. This must be the same name as that stored in the `FUICommandInfo`.
	 * 
	 * @return 			The command information object, or a `nullptr` if the command does not exist.
	 */
	virtual TSharedPtr<const FUICommandInfo> GetCommandInfoWithName(const FString& CommandId) = 0;
};
