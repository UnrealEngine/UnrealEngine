// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Delegates/DelegateCombinations.h"
#include "Framework/Commands/UICommandList.h"
#include "Input/Reply.h"
#include "Misc/Optional.h"
#include "IVplHost.h"
#include "VerseAssist.h"
#include "VplTextBuffer.hpp"
#include "uLang/Syntax/VstNode.h"

enum class ECursorMoveDirection : uint8
{
	Refresh,
	Left,
	Right,
	Up,
	Down,
	StartOfLine,
	EndOfLine
};

enum class EInsertionMode : uint8
{
	Standard,
	Edit,
	Disabled,
	ParameterInsertion,
	FlowIfMenu,
	ComparisonMenu,
	MathMenu,
	MathAssignmentMenu,
	LogicMenu
};

enum class EPasteTextOptions : uint8
{	
	Prepend,
	Append,
	Replace
};

namespace Verse	   // @TODO: start to purge the Verse namespace
{
class CVplModel;
class FTile;
}	 // namespace Verse

class IVplCursorControlPolicy;
class IVplHost;
class SScrollBar;
class SWidget;

class IVplWidget
{
public:
	virtual TSharedRef<SWidget> AsWidget() = 0;
	// TODO: (YiLiangSiew) Exposing this is not useful since `CVplModel` is private. Need to expose that specifically as well.
	virtual TSharedPtr<Verse::CVplModel> GetModel() = 0;
	virtual uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> GetModelTextBuffer() const = 0;
	virtual bool SetModel(const TSharedPtr<Verse::CVplModel>& InModel) = 0;
	virtual bool RequestSearchText(const FText& Text, bool bSelectNextResult) = 0;
	virtual bool RequestHighlightText(const FText& Text) = 0;
	virtual bool RequestInsertText(const uLang::CUTF8String& Text) = 0;
	virtual bool RequestReplaceText(const uLang::CUTF8String& Text) = 0;
	virtual bool RequestPreviewText(const uLang::CUTF8String& Text) = 0;
	virtual bool IsEditMode() = 0;
	virtual void ToggleActionMenu() = 0;
	virtual TSharedPtr<SWidget> GetActionMenu() = 0;

	virtual bool MoveCursor(const Verse::Vst::TNodeRef<Verse::Vst::Node> Node, bool bRecordMove) = 0;
	virtual void MoveCursor(const ECursorMoveDirection Direction) = 0;
	virtual Verse::Vst::TNodePtr<Verse::Vst::Node> GetSelectedVstNode() { return nullptr; }
	virtual void RebuildViewAndUpdateCursor() {}

	virtual bool CanInsertText() = 0;
	virtual FVplCursorLocation* GetCursorLoc() = 0;

	virtual FReply PickSelectedTile() = 0;

	// TODO: (yiliang.siew) These overloads should just be given unique names so that it's clear which overload is the "real"
	// one that does the work. Behaviour here is not guaranteed per-overload.
	virtual bool RequestNav(const FNavigationEvent& InNavigationEvent) = 0;
	virtual bool RequestNav(const FKeyEvent& InKeyEvent) = 0;
	virtual bool RequestNav(Verse::Vst::TNodeRef<Verse::Vst::Node> VstNode) = 0;
	virtual bool RequestNav(Verse::Vst::TNodePtr<Verse::Vst::Node> VstNode) = 0;
	virtual bool RequestNav(int32 LineNumber) = 0;

	// Call after delay from last tile cursor change (resetting delay interval if changes occur during an existing delay)
	virtual void SetOnTileCursorChangedDelayed(FOnTileCursorChanged TileCursorChangedHandler) = 0;
	virtual void SetAnimationsOn(const bool Setting) = 0;

	virtual TSharedRef<SWidget> RetrieveVplWidget() = 0;

	virtual void OnSnippetsChanged() = 0;

	// Delegate Binding Functions
	virtual void SetSave(FOnSave SaveHandler) = 0;
	virtual void SetLoad(FOnLoad LoadHandler) = 0;
	virtual void SetGoToDef(FOnGoToDef GoToDefHandler) = 0;
	virtual void SetGetErrorWidget(FOnGetErrorWidget OnGetErrorWidgetHandler) = 0;

	virtual bool Delete() = 0;
	virtual bool PasteText(const uLang::CUTF8String& Text, const EPasteTextOptions PasteOptions) = 0;
	virtual void Copy() = 0;
	virtual void Paste() = 0;
	virtual void Undo() = 0;
	virtual void Redo() = 0;
	virtual const EInsertionMode GetCurrentInsertionMode() = 0;
	virtual bool EditNodeCheck(const Verse::Vst::TNodeRef<Verse::Vst::Node> Node) = 0;
	virtual void SetEditMode(bool SetMode) = 0;
	
	/** 
	 * Interface for allowing the widget to be driven programmatically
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
	
	virtual void SaveFile()
	{
		return;
	};
	virtual void LoadFile()
	{
		return;
	};

};
