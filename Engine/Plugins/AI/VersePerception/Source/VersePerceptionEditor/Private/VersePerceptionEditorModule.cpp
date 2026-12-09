// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "PerceptionRewindDebuggerExtension.h"
#include "PerceptionToolbar.h"
#include "PerceptionTraceModule.h"
#include "PerceptionTrack.h"
#include "TraceServices/ModuleService.h"

namespace UE::VersePerception::Editor
{
	/** Registers the perception trace analysis, Rewind Debugger tracks, viewport overlay and Rewind Debugger toolbar dropdown. */
	class FVersePerceptionEditorModule : public IModuleInterface
	{
	public:
		//~ Begin IModuleInterface Interface
		virtual void StartupModule() override
		{
			RewindDebuggerExtension = MakeUnique<FPerceptionRewindDebuggerExtension>();

			IModularFeatures& ModularFeatures = IModularFeatures::Get();
			ModularFeatures.RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
			ModularFeatures.RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &DetectorTrackCreator);
			ModularFeatures.RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &ReceiverTrackCreator);
			ModularFeatures.RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &AwarenessTrackCreator);
			ModularFeatures.RegisterModularFeature(IRewindDebuggerExtension::ModularFeatureName, RewindDebuggerExtension.Get());

			RegisterPerceptionToolbar();
		}

		virtual void ShutdownModule() override
		{
			UnregisterPerceptionToolbar();

			IModularFeatures& ModularFeatures = IModularFeatures::Get();
			ModularFeatures.UnregisterModularFeature(IRewindDebuggerExtension::ModularFeatureName, RewindDebuggerExtension.Get());
			ModularFeatures.UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &AwarenessTrackCreator);
			ModularFeatures.UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &ReceiverTrackCreator);
			ModularFeatures.UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &DetectorTrackCreator);
			ModularFeatures.UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);

			RewindDebuggerExtension.Reset();
		}
		//~ End IModuleInterface Interface

	private:
		/** Adds the analyzer and provider to analysis sessions. */
		FPerceptionTraceModule TraceModule;

		/** Creates detector tracks. */
		FPerceptionDetectorTrackCreator DetectorTrackCreator;

		/** Creates receiver tracks. */
		FPerceptionReceiverTrackCreator ReceiverTrackCreator;

		/** Creates awareness tracks. */
		FPerceptionAwarenessTrackCreator AwarenessTrackCreator;

		/** Draws recorded perception at the scrub time. */
		TUniquePtr<FPerceptionRewindDebuggerExtension> RewindDebuggerExtension;
	};
}

IMPLEMENT_MODULE(UE::VersePerception::Editor::FVersePerceptionEditorModule, VersePerceptionEditor)
