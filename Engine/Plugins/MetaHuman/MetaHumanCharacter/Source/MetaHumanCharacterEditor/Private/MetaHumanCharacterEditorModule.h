// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Delegates/Delegate.h"

class FMetaHumanCharacterEditorModule : public IModuleInterface
{
public:

	static FMetaHumanCharacterEditorModule& GetChecked();

	//~Begin IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~End IModuleInterface interface

	DECLARE_EVENT_OneParam(FMetaHumanCharacterEditorModule, FOnRegisterLayoutExtensions, class FLayoutExtender&);
	FOnRegisterLayoutExtensions& OnRegisterLayoutExtensions()
	{
		return RegisterLayoutExtensions;
	}

private:

	FOnRegisterLayoutExtensions RegisterLayoutExtensions;
};