// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"

class FLoreSourceControlBranchHistoryExpanderStyle
	: public FSlateStyleSet
{
public:
	virtual const FName& GetStyleSetName() const override;

	static const FLoreSourceControlBranchHistoryExpanderStyle& Get();
	static void Shutdown();

	~FLoreSourceControlBranchHistoryExpanderStyle();

private:
	FLoreSourceControlBranchHistoryExpanderStyle();

	static FName StyleName;
	static TUniquePtr<FLoreSourceControlBranchHistoryExpanderStyle> Inst;
};

class FLoreSourceControlBranchHistoryStyle
	: public FSlateStyleSet
{
public:
	virtual const FName& GetStyleSetName() const override;

	static const FLoreSourceControlBranchHistoryStyle& Get();
	static void Shutdown();

	~FLoreSourceControlBranchHistoryStyle();

private:
	FLoreSourceControlBranchHistoryStyle();

	static FName StyleName;
	static TUniquePtr<FLoreSourceControlBranchHistoryStyle> Inst;

	FHyperlinkStyle DarkHyperlinkStyle;
};