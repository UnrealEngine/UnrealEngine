// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenanceEditorWorkflows
{
class FExportProvenanceViewModel;
class FSidecarConflictWorkflow;

/** Asks the user whether an existing provenance sidecar may be overwritten. */
class FSidecarConflictView : public FNoncopyable
{
public:

	explicit FSidecarConflictView(const TSharedRef<FExportProvenanceViewModel>& InViewModel);
	~FSidecarConflictView();

private:

	const TSharedRef<FExportProvenanceViewModel> ViewModel;

	void ShowDialog(FSidecarConflictWorkflow& InWorkflow);
};
}
