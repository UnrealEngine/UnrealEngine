// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Misc/Optional.h"
#include "ToolsetCore/ToolsetRegistration.h"

class FSequencerScriptingModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	TOptional<UE::Toolset::FToolsetRegistration> ConditionToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> EventTrackToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> FolderToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> TrackToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> PropertyTrackToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> BindingTagToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> SectionToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> SectionEasingToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> SequenceToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> BindingToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> FloatVectorTrackToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> DoubleVectorTrackToolsetRegistration;
	TOptional<UE::Toolset::FToolsetRegistration> TimeWarpToolsetRegistration;
};
