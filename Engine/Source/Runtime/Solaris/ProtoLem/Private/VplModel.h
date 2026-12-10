// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISolarisIde.h"
#include "VplPieceTableImpl.hpp"
#include "uLang/Syntax/VstNode.h"

namespace Verse
{

using FVstNode = Vst::Node;
using EVstNodeType = Vst::NodeType;

class CStructureChangedEvent
{
public:
	enum class EAction : uint8
	{
		Add,
		Remove,
		Snapshot
	};

	CStructureChangedEvent(EAction Action, const SPathToNode& PathToNode) : _PathToNode(PathToNode), _Action(Action)
	{
	}

	EAction Action() const
	{
		return _Action;
	}
	const SPathToNode& PathToNode() const
	{
		return _PathToNode;
	}

private:
	SPathToNode _PathToNode;
	EAction _Action;
};

DECLARE_MULTICAST_DELEGATE(FOnSnippetsChanged);
DECLARE_MULTICAST_DELEGATE(FOnRequestRefresh);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnStructureChanged, const CStructureChangedEvent&, bool);
DECLARE_MULTICAST_DELEGATE(FOnPropertyChanged);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVstNodeHighlight, const Verse::Vst::TNodePtr<FVstNode>&, const Verse::Vst::TNodePtr<FVstNode>&);

DECLARE_MULTICAST_DELEGATE(FOnModelTextBufferUpdated);
DECLARE_MULTICAST_DELEGATE(FOnModelTextBufferUpdateFailure);

// DECLARE_DELEGATE_OneParam(FSaveOnChange, bool IsPermanent);

class CSnippetModel
{
public:
	CSnippetModel();
	CSnippetModel(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& VstSnippet);
	const FVector2D& GetBoardSpacePosition() const;
	void SetBoardSpacePosition(const FVector2D& NewBoardSpacePos)
	{
		BoardSpacePositionSu = NewBoardSpacePos;
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& GetVst() const
	{
		return VstSnippet;
	}
	Verse::Vst::TNodeRef<Verse::Vst::Snippet>& GetMutableVst()
	{
		return VstSnippet;
	}
	void SetVst(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& InSnippet)
	{
		VstSnippet = InSnippet;
	}

private:
	Verse::Vst::TNodeRef<Verse::Vst::Snippet> VstSnippet;
	FVector2D BoardSpacePositionSu{0, 0};
};

class CVplModel
// TODO: (YiLiangSiew) Pack the class members better.
{
public:
	CVplModel(const TSharedRef<ISolIdeDataSource>& DataSource);
	~CVplModel();

	FOnStructureChanged& OnStructureChanged();
	FOnPropertyChanged& OnPropertyChanged();
	FOnRequestRefresh& OnRequestRefresh();

	/// This event should be broadcast when the model's text buffer is updated.
	FOnModelTextBufferUpdated& OnModelTextBufferUpdated();

	/// This event should be broadcast when the model's text buffer attempts to get an update, but fails.
	FOnModelTextBufferUpdateFailure& OnModelTextBufferUpdateFailure();

	void OnAnimationComplete();

	// NOTE: (YiLiangSiew) This updates the model's members from the data source provided,
	// contrary to what the name says.
	// TODO: (YiLiangSiew) Rename this to better reflect what it actually does.
	void UpdateDataSource(TSharedRef<ISolIdeDataSource> InVst);

	CSnippetModel& GetProgramSnippet();
	void SetProgramSnippet(const Verse::Vst::TNodeRef<Verse::Vst::Snippet> Snippet);
	uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> GetTextBuffer() const;

	FORCEINLINE const TSharedRef<ISolIdeDataSource>& GetDataSource() const
	{
		return DataSource;
	}
	FORCEINLINE FOnVstNodeHighlight& OnVstHighlighted()
	{
		return OnVstHightlighted;
	}

private:
	void OnDataChanged();

	FOnStructureChanged _OnStructureChanged;
	FOnPropertyChanged _OnPropertyChanged;
	FOnRequestRefresh _OnRequestRefresh;
	FOnModelTextBufferUpdated _OnModelTextBufferUpdated;
	FOnModelTextBufferUpdateFailure _OnModelTextBufferUpdateFailure;

	CSnippetModel Program;
	TSharedRef<ISolIdeDataSource> DataSource;

	// TODO: (YiLiangSiew) Really it would be nice to do this straight from the `ISolIdeDataSource` itself.
	// But other dependencies use that, and it doesn't quite make sense to have that be backed by a text buffer directly.
	/// Storage of the text loaded from the data source as actual text.
	uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> TextBuffer;

	bool bTransactingFromDataChange = false;

	FOnVstNodeHighlight OnVstHightlighted;
};
}	 // namespace Verse
