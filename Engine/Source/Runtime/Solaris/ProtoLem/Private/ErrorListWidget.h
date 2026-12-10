// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/DelegateCombinations.h"
#include "uLang/Toolchain/ProgramBuildManager.h"
#include "uLang/Syntax/VstNode.h"

// Forward declarations
class SWidget;
DECLARE_DELEGATE_TwoParams(FOnErrorListWidgetSelected, const uLang::CUTF8String& Path, const Verse::Vst::TNodePtr<Verse::Vst::Node> VstNodePtr);

//---------------------------------------------------------------------------------------
enum class FErrorType : uint8_t { VstNodeError, Glitch };
enum class FErrorCategory : uint8_t { Error, Warning, EditError};

struct SVstNodeError 
{
	//(jcotton) This is used for navigating to the VST node where the error originated from. When set to nullptr, this functionality will not be available
	//Note: This functionality does not work for FErrorCategory::EditError's as their associated VST node's have been deleted by a rebuild
	Verse::Vst::TNodePtr<Verse::Vst::Node> Node;
	uLang::CUTF8String Message;
	int32 Id;
};

// Wrapper for uLang::SGlitch - can't use it directly without due to differences in TSPtr and TSharedPtr which we convert to for the SListWidget
struct FErrorItem
{
	FErrorItem(const uint16_t InId, const uLang::CUTF8String& InMessage, const Verse::Vst::TNodePtr<Verse::Vst::Node>& InNode, const FErrorCategory InCategory) :
		Type(FErrorType::VstNodeError), 
		Category(InCategory)
	{
		VstNodeError.Node = InNode;
		VstNodeError.Message = InMessage;
		VstNodeError.Id = InId;
	}

	FErrorItem(const uLang::TSRef<uLang::SGlitch>& InGlitch) :
		Glitch(InGlitch),
		Type(FErrorType::Glitch)
	{
		if (InGlitch->_Result.IsWarning())
		{
			Category = FErrorCategory::Warning;
		}
		else
		{
			Category = FErrorCategory::Error;
		}
	}
	~FErrorItem() = default;

	//(jcotton) Was a union, not currently as PSPtr had issues around de-allocating during assignment with address' of 0xcdcdcd
	SVstNodeError VstNodeError;
	uLang::TSPtr<uLang::SGlitch> Glitch;

	FErrorType Type;
	FErrorCategory Category;
};

//---------------------------------------------------------------------------------------
class IErrorListWidget
{
public:
	virtual TSharedRef<SWidget> AsWidget() = 0;
	virtual bool HasErrors() const = 0;
	//TODO: (jcotton) rework to be 'virtual TArray<TSharedPtr<FErrorItem>> GetErrorItems() const'. Currently trying to implement this way caused a bad reference crash in SVplWidget->PaintLines() with an address of 0xcdcdcdcd...
	virtual const TArray<TSharedPtr<FErrorItem>>& AccessErrorItems() const = 0;
	virtual void SetDiagnostics(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics) = 0;
	virtual void SelectUsingId(const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode) const = 0;
	virtual void AddErrorItems(const TArray<TSharedPtr<FErrorItem>>& ErrorItems) = 0;
	virtual void LogEditErrors(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics) = 0;
	virtual int32_t FindErrorItemIndexByVstNode(const Verse::Vst::TNodeRef<Verse::Vst::Node>& Vst) const = 0;

	static TSharedRef<IErrorListWidget> CreateNew(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics, FOnErrorListWidgetSelected InOnSelected, float InBackgroundAlpha);
};
