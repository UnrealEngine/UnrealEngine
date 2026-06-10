// Copyright Epic Games, Inc. All Rights Reserved.

#include "ClassifiableSubsetCustomization.h"

#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Modules/ModuleInterface.h"
#include "ClassifiableSubset.h"

class FVerseEditorModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FVerseEditorModule, VerseEditor)