// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/Optional.h"
#include "IRewindDebuggerExtension.h"
#include "PerceptionRewindOverlay.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class APlayerController;
class UCanvas;
class UPerceptionDebugDrawComponent;
class UWorld;

namespace UE::VersePerception::Editor
{
	class FPerceptionTraceProvider;

	/** Draws recorded perception at the Rewind Debugger's scrub time, from trace data only. */
	class FPerceptionRewindDebuggerExtension : public IRewindDebuggerExtension
	{
	public:
		/** Starts listening for world cleanup and viewport debug drawing. */
		FPerceptionRewindDebuggerExtension();

		/** Stops drawing and listening. */
		virtual ~FPerceptionRewindDebuggerExtension();

		//~ Begin IRewindDebuggerExtension Interface
		virtual FString GetName() override { return TEXT("VersePerceptionRewindDebugger"); }
		virtual void Update(float DeltaTime, IRewindDebugger* RewindDebugger) override;
		virtual void AnalysisSessionClosed(IRewindDebugger* RewindDebugger) override;
		virtual void Clear(IRewindDebugger* RewindDebugger) override;
		//~ End IRewindDebuggerExtension Interface

	private:
		/** What the drawn overlay was built from; an equal key needs no rebuild. */
		struct FDrawKey
		{
			/** Scrub time drawn. */
			double ScrubTime = 0.0;

			/** Provider the overlay was built from. */
			const FPerceptionTraceProvider* Provider = nullptr;

			/** The provider's detection, delivery and label serial. */
			uint32 ChangeSerial = 0;

			/** The provider's pose and shape serial. */
			uint32 ParticipantSerial = 0;

			/** Whether engine noise rings were drawn. */
			bool bDrawNoises = true;

			/** Exact comparison of every field. */
			bool operator==(const FDrawKey& Other) const
			{
				return ScrubTime == Other.ScrubTime && Provider == Other.Provider && ChangeSerial == Other.ChangeSerial && ParticipantSerial == Other.ParticipantSerial
					&& bDrawNoises == Other.bDrawNoises;
			}
		};

		/** Unregisters the draw component and resumes the live drawing it replaced. */
		void StopDrawing();

		/** Stops drawing when the world drawn in is cleaned up. */
		void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

		/** Draws the labels of the last Draw into a viewport showing DrawWorld; bGameFlag marks the Game show flag's delegate. */
		void OnDebugDraw(UCanvas* Canvas, APlayerController* PlayerController, bool bGameFlag);

		/** Draws everything recorded for ScrubTime into World. */
		void Draw(UWorld& World, const FPerceptionTraceProvider& Provider, double ScrubTime);

		/** Component the overlay draws through; registered in DrawWorld while drawing. */
		TStrongObjectPtr<UPerceptionDebugDrawComponent> DrawComponent;

		/** World the overlay currently draws in. */
		TWeakObjectPtr<UWorld> DrawWorld;

		/** Viewport text of the last Draw; empty while not drawing. */
		TArray<FOverlayLabel> Labels;

		/** Key of the last Draw into DrawWorld; unset while not drawing. */
		TOptional<FDrawKey> LastDrawKey;

		/** Handle of the world cleanup subscription. */
		FDelegateHandle WorldCleanupHandle;

		/** Handle of the debug draw delegate for views with the Editor show flag. */
		FDebugDrawerHandle EditorDebugDrawHandle;

		/** Handle of the debug draw delegate for views with the Game show flag. */
		FDebugDrawerHandle GameDebugDrawHandle;
	};
}
