// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearchDebuggerTrackCreator.h"
#include "UAFPoseSearchDebugger.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

namespace UE::PoseSearch
{
class FUAFDebuggerTrackCreator;

//////////////////////////////////////////////////////////////////////////
// FPoseSearchEditorModule
class FUAFPoseSearchUncookedOnlyModule : public IModuleInterface
{
public:
	void StartupModule() override;
	void ShutdownModule() override;

private:
	
	/** Creates the track for the Rewind Debugger */
	TSharedPtr<FUAFDebuggerTrackCreator> UAFDebuggerTrackCreator;
};

void FUAFPoseSearchUncookedOnlyModule::StartupModule()
{
	IModuleInterface::StartupModule();

	UAFDebuggerTrackCreator = MakeShared<FUAFDebuggerTrackCreator>();
	IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, UAFDebuggerTrackCreator.Get());
}

void FUAFPoseSearchUncookedOnlyModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, UAFDebuggerTrackCreator.Get());
	
	IModuleInterface::ShutdownModule();
}

} // namespace UE::PoseSearch

IMPLEMENT_MODULE(UE::PoseSearch::FUAFPoseSearchUncookedOnlyModule, UAFPoseSearchUncookedOnly)

