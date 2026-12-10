// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "PreviewScene.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"

class FReferenceCollector;
class UObject;
class UPackage;
struct FSoftObjectPath;
enum class EPackageReloadPhase : uint8;
class FPackageReloadedEvent;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
	class USubsonicEventCollectionExecutor;
}

namespace UE::Subsonic::Editor
{
	/**
	 * Plays a collection's preview event (see Core::FSubsonicBrowserPreviewSettings) for the Content Browser, as the Content
	 * Browser plays a sound wave. An executor of the collection runs the event on the editor's audio device, in a preview world
	 * of the preview's own, so the engine plays its sounds as preview sounds, which real-time audio does not mute, and with no
	 * position, so they are not attenuated. Only the preview event runs; auto-audition events are the collection editor's.
	 *
	 * One preview plays at a time. It plays until stopped, as a looping sound wave does, or until the timeout the collection
	 * holds when it starts ends it. It also stops when the editor's own preview of a sound starts, as a Content Browser click on
	 * a sound wave does, and when the collection is deleted or reloaded, so it never keeps the asset in memory.
	 */
	class FEventCollectionBrowserPreview final : public FGCObject, public TSharedFromThis<FEventCollectionBrowserPreview>
	{
	public:
		FEventCollectionBrowserPreview();
		virtual ~FEventCollectionBrowserPreview() override;

		UE_NONCOPYABLE(FEventCollectionBrowserPreview);

		/**
		 * Plays the preview event of Collection, stopping the preview playing first, and the editor's own preview of a sound.
		 * Returns whether it plays: false when the collection has no event the preview can play (see
		 * Core::FSubsonicEventCollectionDefinition::CanBrowserPreviewEvent), the event does not execute, or there is no audio
		 * device.
		 */
		bool Play(USubsonicEventCollection& Collection);

		/** Stops the preview playing, and what it started, at once. */
		void Stop();

		/** Whether the preview of the collection at CollectionPath plays. */
		bool IsPlaying(const FSoftObjectPath& CollectionPath) const;

		/** The collection the preview plays, or null while none plays. */
		const USubsonicEventCollection* GetPlayingCollection() const;

		//~ Begin FGCObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		//~ End FGCObject interface

	private:
		// Stops the preview once its timeout has passed, or once the editor's own preview of a sound plays. Runs each frame
		// while the preview plays.
		bool Tick(float DeltaTime);

		void HandleAssetsPreDelete(const TArray<UObject*>& Objects);
		void HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event);

		// The world the executor plays in, an editor preview world, made by the first preview played.
		TUniquePtr<FPreviewScene> PreviewScene;

		TObjectPtr<USubsonicEventCollection> Collection;
		TObjectPtr<USubsonicEventCollectionExecutor> Executor;

		FTSTicker::FDelegateHandle TickHandle;
		FDelegateHandle AssetsPreDeleteHandle;
		FDelegateHandle PackageReloadedHandle;

		// The editor time the preview stops at, or a negative time for one that plays until stopped.
		double StopTime = -1.0;
	};
} // namespace UE::Subsonic::Editor
