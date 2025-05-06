// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "FrameBasedMusicMap.h"
#include "Styling/CoreStyle.h"

class MUSICENVIRONMENTEDITOR_API SFrameBasedTimeSignatureInput : public SCompoundWidget
{
public:

	/** Notification for numeric value committed */
	DECLARE_DELEGATE_TwoParams(FOnValueCommitted, const FFrameBasedTimeSignature&, ETextCommit::Type);

	SLATE_BEGIN_ARGS(SFrameBasedTimeSignatureInput)
		: _Value(FFrameBasedTimeSignature())
		, _MaxNumerator(DefaultMaxNumerator)
		, _MaxDenominator(DefaultMaxDenominator)
		, _IsEnabled(true)
		, _OnValueCommitted()
		, _Font(FCoreStyle::Get().GetFontStyle(TEXT("NormalFont")))
	{}

	SLATE_ATTRIBUTE(FFrameBasedTimeSignature, Value)
		
	SLATE_ATTRIBUTE(int32, MaxNumerator)

	SLATE_ATTRIBUTE(int32, MaxDenominator)

	SLATE_ATTRIBUTE(bool, IsEnabled)

	SLATE_EVENT(FOnValueCommitted, OnValueCommitted)
		
	SLATE_ATTRIBUTE(FSlateFontInfo, Font)
		
SLATE_END_ARGS()

void Construct(const FArguments& InArgs);

	FFrameBasedTimeSignature GetValue() const;

	void SetValue(const FFrameBasedTimeSignature& Value);
	
private:

	/** The default minimum fractional digits */
	static constexpr int32 DefaultMaxNumerator = 99;

	/** The default maximum fractional digits */
	static constexpr int32 DefaultMaxDenominator = 99;

	TAttribute<FFrameBasedTimeSignature> ValueAttribute;
	TAttribute< int32 > MaxNumerator;
	TAttribute< int32 > MaxDenominator;
	FOnValueCommitted OnValueCommitted;

	FString GetValueAsString() const;
	FText GetValueAsText() const;

	static TOptional<FFrameBasedTimeSignature> ParseValueFromString(const FString& InString); 

	void TextBox_OnTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);
	
	bool TextBox_VerifyTextChanged(const FText& InText, FText& OutErrorMessage) const; 
};