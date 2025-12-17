// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/Browser/ViewModels/Persist/PersistSandboxWorkflow.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
class FPersistSandboxViewModel;

/** Visualizes FPersistSandboxWorkflow. */
class FPersistSandboxView : public FNoncopyable
{
public:
	
	explicit FPersistSandboxView(const TSharedRef<FPersistSandboxViewModel>& InPersistViewModel);
	~FPersistSandboxView();
	
private:
	
	/** Notifies when FPersistSandboxWorkflow starts. */
	const TSharedRef<FPersistSandboxViewModel> PersistViewModel;
	
	void ShowPersistWorkflow(FPersistSandboxWorkflow& InWorkflow);
};
}

