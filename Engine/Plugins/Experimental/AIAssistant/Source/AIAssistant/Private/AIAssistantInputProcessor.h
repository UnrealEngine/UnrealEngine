// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once


#include "Framework/Application/IInputProcessor.h"
#include "Layout/WidgetPath.h"

class SWidget;


//
// FAIAssistantInputProcessor
//


class FAIAssistantInputProcessor : public IInputProcessor
{
public:


	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override; // ..required
	
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& KeyEvent) override;


	bool bUseKeyEventsToSendWidgetContextToChat = true;

	
private:


	TSharedPtr<SWidget> LastPickedWidget;
	FText LastGeneratedQuery;
	FText LastGeneratedQueryInstructions;
	FText LastGeneratedContext;
	TArray<FText> GeneratedContextItems;
	
	FText FindItemName(const FWidgetPath& WidgetPath);
	FText FindTabName(const FWidgetPath& WidgetPath);
	FText FindEditorName(const FWidgetPath& WidgetPath);
	FText GenerateModeToolContext(const FWidgetPath& WidgetPath);
	FText GenerateDetailsViewContext(const FWidgetPath& WidgetPath);
	FText FindTextUnderCursor(const FWidgetPath& WidgetPath);
	TSharedRef<SWidget> FindClosestWidgetOfType(const FWidgetPath& WidgetPathToTest, const FName& WidgetType);
	TSharedRef<SWidget> FindFirstWidgetOfType(const FWidgetPath& WidgetPathToTest, const FName& WidgetType);
	void FindChildWidgetsOfType(TArray<TSharedRef<SWidget>>& OutWidgets, const TSharedPtr<SWidget> WidgetToTest, const FName& WidgetType);
	TSharedRef<SWidget> FindChildWidgetOfType(const TSharedPtr<SWidget> WidgetToTest, const FName& WidgetType);
	FText FindChildWidgetWithText(const TSharedPtr<SWidget> WidgetToTest);
	FText FindCurrentToolTipText();
	const FWidgetPath FindContextWidgetPath(const FWidgetPath& WidgetPath);
	TSharedRef<SWidget> FindClosestMenuItem(const FWidgetPath& WidgetPath);
};