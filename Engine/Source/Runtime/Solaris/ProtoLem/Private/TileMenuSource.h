// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "VerseAssist.h"
#include "ISolarisIde.h"
// TODO: (yiliang.siew) Deprecate this header and the dependencies within it; should just rely on VerseAssist structures.
#include "uLang/IDESupport/IIdeAutoCompleteProxy.h"
#include "uLang/Syntax/VstNode.h"

namespace Verse
{
namespace Vst
{
struct Node;
}
}	 // namespace Verse

namespace uLang
{
class CProgramBuildManager;
}

class IVplIde;

class FVplTileMenuSource final : public ISolIdeDataSource
{
public:
	FVplTileMenuSource(const TSharedRef<IVplIde>& InOwningEnv);
	virtual ~FVplTileMenuSource() = default;

	void Refresh(const Verse::Vst::TNodePtr<Verse::Vst::Node>& Context, const uLang::CUTF8String& FilterText, const uLang::VerseAssist::ESearchFilters Filters, const bool bIsInterlinePicked, const bool IsEditMode, uLang::TSRef<uLang::CProgramBuildManager> BuildManager);
	void RefreshUsingCachedContext(const uLang::CUTF8String& FilterText, const uLang::VerseAssist::ESearchFilters Filters);

	//~ Begin ISolIdeDataSource interface
	virtual uLang::CUTF8String GetPath() const override { return ""; }
	virtual TSharedRef<IVplIde> GetOwningEnvironment() const override { return OwningEnv; }
	virtual const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& GenVst() override;
	virtual void SetVst(Verse::Vst::TNodeRef<Verse::Vst::Snippet>) override {}
	virtual const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& GetVst() const override { return Vst; }
	virtual void OnVstMutated(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& NewVst) override;

	virtual uLang::CUTF8String GenSourceText() const override
	{
		return this->MenuSource;
	}
	virtual void ResetFromSourceTextNoBroadcasts(const uLang::CUTF8String& NewSourceText) override
	{
		this->MenuSource = NewSourceText;
	}	
	virtual void ResetFromSourceText(const uLang::CUTF8String& NewSourceText) override
	{
		this->ResetFromSourceTextNoBroadcasts(NewSourceText);
	}

	virtual bool ReloadFromDisk() override { return true; }
	virtual bool SaveToDisk() override { return false; }
	virtual bool Build(const TSharedRef<ISolarisIdeDiagnostics>& IdeDiagnostics) override { return false; }
	//~ End ISolIdeDataSource interface

	Verse::Vst::TNodeRef<Verse::Vst::Snippet> AccessSnippet() { return Vst; }
	const uLang::TArray<uLang::VerseAssist::SCompletionItem>& GetCompletions() const { return Completions; }

private:
	void Refresh_Impl(const uLang::CUTF8StringView& FilterText, const uLang::VerseAssist::ESearchFilters Filters);
	void UpdateCachedCodeCompleteContext(const Verse::Vst::TNodePtr<Verse::Vst::Node>& Context, const bool bInterlinePicked, const bool IsEditMode);
	TSharedRef<IVplIde> OwningEnv;
	uLang::CUTF8String MenuSource;
	uLang::TArray<uLang::VerseAssist::SCompletionItem> Completions;

	bool bVstIsStale = true;
	Verse::Vst::TNodeRef<Verse::Vst::Snippet> Vst;
	uLang::SCodeCompleteContext CachedContext;
};
