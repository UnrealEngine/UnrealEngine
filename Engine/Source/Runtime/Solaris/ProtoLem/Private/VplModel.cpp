// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplModel.h"
#include "UnrealFileSystem.h"
#include "IVplIde.h"
#include "IVersaTilesIde.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

namespace Verse
{
	using VplTextBuffer::VplTextBufferDataOpaque;
	using VplTextBuffer::InitializeTextBuffer;
	using VplTextBuffer::EVplTextBufferStatus;
	
	CSnippetModel::CSnippetModel() : VstSnippet(Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New()) {}
	CSnippetModel::CSnippetModel(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& InVstSnippet) : VstSnippet(InVstSnippet) {}
    const FVector2D& CSnippetModel::GetBoardSpacePosition() const { return BoardSpacePositionSu; }

	// TODO: (YiLiangSiew) Needing to generate the VST on construction is not really needed.
	// We need to deprecate this constructor.
	CVplModel::CVplModel(const TSharedRef<ISolIdeDataSource>& InDataSource)
		: DataSource(InDataSource)
	{
		const Verse::Vst::TNodeRef<Verse::Vst::Snippet> &Vst = InDataSource->GenVst();
		if (Vst.IsValid())
		{
			Program = Vst;
		}
		const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
		const uLang::CUTF8String& SourceFilePath = InDataSource->GetPath();
		if (FileSystem->DoesFileExist(SourceFilePath.AsCString()))
		{
			this->TextBuffer = InitializeTextBuffer(SourceFilePath, FileSystem);
		}
		else
		{
			this->TextBuffer = InitializeTextBuffer();
		}
		ensureMsgf(this->TextBuffer.IsValid(), TEXT("Failed to initialize text buffer successfully!"));
		InDataSource->OnDataUpdate().AddRaw(this, &CVplModel::OnDataChanged);
	}

	CVplModel::~CVplModel()
	{
		DataSource->OnDataUpdate().RemoveAll(this);
		DeinitializeTextBuffer(this->TextBuffer);
	}

	// TODO: (YiLiangSiew) These abstractions are unnecessary. Just have the callbacks be directly public.
	FOnStructureChanged& CVplModel::OnStructureChanged() { return _OnStructureChanged; }
    FOnPropertyChanged& CVplModel::OnPropertyChanged() { return _OnPropertyChanged; }
	FOnRequestRefresh& CVplModel::OnRequestRefresh() { return _OnRequestRefresh; }
	FOnModelTextBufferUpdated& CVplModel::OnModelTextBufferUpdated() { return this->_OnModelTextBufferUpdated; }
	FOnModelTextBufferUpdated& CVplModel::OnModelTextBufferUpdateFailure() { return this->_OnModelTextBufferUpdateFailure; }

	void CVplModel::UpdateDataSource(TSharedRef<ISolIdeDataSource> InDataSource)
	{
		DataSource = InDataSource;

		// TODO: (YiLiangSiew) Need to get rid of this needless generation of the VST. Twice!
		GetProgramSnippet().SetVst(InDataSource->GenVst());
		Program.SetVst(InDataSource->GenVst());
		
		const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
		const uLang::CUTF8String& SourceFilePath = InDataSource->GetPath();
		ensureMsgf(FileSystem->DoesFileExist(SourceFilePath.AsCString()), TEXT("The file specified does not exist!"));
		const EVplTextBufferStatus WasReinitialized = ReInitializeTextBuffer(this->TextBuffer, InDataSource->GetPath(), FileSystem);
		ensureMsgf(WasReinitialized == EVplTextBufferStatus::Success, TEXT("Failed to re-initialize text buffer!"));
	}

	CSnippetModel& CVplModel::GetProgramSnippet()
	{
		return this->Program;
	}

	void CVplModel::SetProgramSnippet(const Verse::Vst::TNodeRef<Verse::Vst::Snippet> Snippet)
	{
		this->Program = CSnippetModel(Snippet);
	}

	uLang::TSPtr<VplTextBufferDataOpaque> CVplModel::GetTextBuffer() const
	{
		return this->TextBuffer;
	}

	void CVplModel::OnAnimationComplete()
	{
		OnRequestRefresh().Broadcast();
	}

	/// Called when the data source object's data changes. We need to update the model's text buffer with the new text.
	void CVplModel::OnDataChanged()
	{
		// NOTE: (YiLiangSiew)
		const CUTF8String NewSourceText = this->DataSource->GenSourceText();
		// NOTE: (YiLiangSiew) We need to update `this` with the new source text from the data source.
		// TODO: (YiLiangSiew) This is where figuring out the diffs would be nice with a good diff algorithm.
		const EVplTextBufferStatus DidReplace = VplTextBuffer::DoTextBufferReplace(this->TextBuffer, NewSourceText);
		if (DidReplace != EVplTextBufferStatus::Success)
		{
			this->_OnModelTextBufferUpdateFailure.Broadcast();
		}
		else
		{
			// NOTE: (YiLiangSiew) Notify all subscribers "hey, there's new text in the model! Go do what you need to do (i.e.
			// redraw, etc.)".
			this->_OnModelTextBufferUpdated.Broadcast();
		}
	}
}
