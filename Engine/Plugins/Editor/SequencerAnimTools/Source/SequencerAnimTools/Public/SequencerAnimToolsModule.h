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

	/** Extender registered with ControlRigEditor's edit-mode toolbar extensibility manager. */
	TSharedPtr<FExtender> TimePosingToolBarExtender;

	/** Listener used to register TimePosingToolBarExtender when ControlRigEditor loads late. */
	FDelegateHandle ModulesChangedHandle;

	/** True once TimePosingToolBarExtender has been attached to ControlRigEditor's manager. */
	bool bTimePosingToolBarExtenderRegistered = false;

	/** Try to attach TimePosingToolBarExtender to ControlRigEditor's extensibility manager. No-op if ControlRigEditor isn't loaded yet. */
	void TryRegisterTimePosingToolBarExtender();

	/** OnModulesChanged callback - registers the extender when ControlRigEditor finally loads. */
	void OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason);

	//delegates
	void OnMotionTralOptionChanged(FName PropertyName);

};

} // namespace SequencerAnimTools
} // namespace UE
