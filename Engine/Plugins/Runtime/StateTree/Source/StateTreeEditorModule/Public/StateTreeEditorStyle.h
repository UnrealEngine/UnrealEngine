// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

#define UE_API STATETREEEDITORMODULE_API

enum class EStateTreeStateSelectionBehavior : uint8;
enum class EStateTreeStateType : uint8;

class ISlateStyle;

class FStateTreeEditorStyle
	: public FSlateStyleSet
{
public:
	static UE_API FStateTreeEditorStyle& Get();
	
	static UE_API const FSlateBrush* GetBrushForSelectionBehaviorType(EStateTreeStateSelectionBehavior InBehaviour, bool bHasChildren, EStateTreeStateType StateType);	

protected:
	friend class FStateTreeEditorModule;

	static UE_API void Register();
	static UE_API void Unregister();

private:
	UE_API FStateTreeEditorStyle();
};

#undef UE_API
