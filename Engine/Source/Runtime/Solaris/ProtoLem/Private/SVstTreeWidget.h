// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "uLang/Syntax/VstNode.h"

// Forward declarations
namespace Verse
{
	class CVplModel;
}
class SWidget;

class IVstTreeView
{
public:
	virtual void RefreshTreeSource(const Verse::Vst::NodeArray& NewTreeSource) = 0; 
	virtual void RefreshModelAndTreeSource(const TSharedRef<Verse::CVplModel>& InModel) = 0; 
	virtual TSharedRef<SWidget> AsWidget() = 0;
};

TSharedRef<IVstTreeView> CreateNewVstTreeWidget(const TSharedRef<Verse::CVplModel>& VplModel);

namespace VstTreeWidget_Impl
{
	FText DecodeTag(const Verse::Vst::Node& Node);
}