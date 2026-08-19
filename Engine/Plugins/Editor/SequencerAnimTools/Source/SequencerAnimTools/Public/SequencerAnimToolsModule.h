// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Delegates/IDelegateInstance.h"

class FExtender;
class FUICommandList;

namespace UE
{
namespace SequencerAnimTools
{



class FSequencerAnimToolsModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	TSharedPtr<FUICommandList> CommandBindings;

	/** Curve editor tool extension registration. */
	FDelegateHandle TimePosingCurveEditorToolHandle;

	/** Curve editor toolbar menu extender registration (adds the Time Posing entry to the curve editor's tool menu). */
	FDelegateHandle TimePosingCurveEditorMenuExtenderHandle;

	/** OnRegisterDynamicExtensions binding (adds FTimePosingSequencerExtension to every Sequencer view model). */
	FDelegateHandle TimePosingViewModelExtensionHandle;

	/** ISequencerModule overlay-widget registration (adds STimePosingSequencerOverlay to every SSequencer). */
	FDelegateHandle TimePosingSequencerOverlayHandle;

	/** FSequencerSimpleViewExtender overlay-widget registration (adds STimePosingSequencerOverlay to SimpleView). */
	FDelegateHandle TimePosingSimpleViewOverlayHandle;

	//delegates
	void OnMotionTralOptionChanged(FName PropertyName);

};

} // namespace SequencerAnimTools
} // namespace UE
