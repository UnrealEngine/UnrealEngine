// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditor.h"
#include "EaseCurveTool.h"
#include "ISequencer.h"

class UEaseCurveLibrary;
struct FCurveEditorSelection;

namespace UE::EaseCurveTool
{

class FEaseCurveTool;

UEaseCurveLibrary* GetToolPresetLibrary(const TWeakPtr<FEaseCurveTool>& InWeakTool);

/** Returns True if the curve editor selections match */
bool CompareCurveEditorSelections(const FCurveEditorSelection& InSelectionA, const FCurveEditorSelection& InSelectionB);

TSharedPtr<FCurveEditor> GetCurveEditorFromSequencer(const TSharedRef<ISequencer>& InSequencer);

} // namespace UE::EaseCurveTool
