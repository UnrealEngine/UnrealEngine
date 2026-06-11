// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"


class IVerseTagsEditorModule : public IModuleInterface
{
public:

	static VERSETAGS_API IVerseTagsEditorModule& Get();
};