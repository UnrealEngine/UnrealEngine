// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AdvancedPreviewScene.h"
#include "AudioDeviceHandle.h"
#include "Math/Transform.h"
#include "UObject/ObjectPtr.h"

class AActor;
class FAudioDevice;


namespace UE::Subsonic::Editor
{
	/**
	 * Preview world for the Event Collection Editor, owning a dedicated audio device and the single
	 * emitter that audition components attach to.
	 *
	 * The world type is EditorPreview, which is what makes the engine mark sounds played here as
	 * preview sounds -- unpausable, and outside the level editor's realtime volume slider. Audio
	 * playback must be allowed explicitly: it defaults off, and active sounds in a world that
	 * forbids it are never ticked.
	 *
	 * The device is asked for as a dedicated one rather than shared with the level editor so subscriber
	 * state is partitioned. Audio engine subsystems are built per device, so a second device yields a
	 * second set of Subsonic subscribers with their own component caches, and nothing a collection
	 * auditions can collide with a runtime or PIE executor. The cost is that audition is no longer
	 * heard through the project's mix -- only the base sound mix carries over.
	 *
	 * That request can be refused, by a device class that cannot serve more than one client, and a
	 * shared device comes back instead. Worlds also register against a device over its lifetime, so a
	 * device that did come back exclusive does not stay that way. Every operation reaching a whole
	 * device -- setting the base sound mix, resetting audio state, dropping subscriber state, muting,
	 * placing the listener -- asks again at the point of use and is skipped while the device is shared,
	 * rather than applied to one the level editor is also heard through, so isolation degrades to
	 * nothing instead of to damage. Anything reaching the device belongs on this class for that reason,
	 * rather than on a caller that would have to re-derive the same condition.
	 *
	 * The advanced scene supplies the floor, sky and environment. Attenuation is judged by eye
	 * against the emitter's distance from the camera, which needs a ground plane and a horizon to
	 * read against.
	 */
	class FSubsonicPreviewScene final : public FAdvancedPreviewScene
	{
	public:
		FSubsonicPreviewScene();
		virtual ~FSubsonicPreviewScene() override;

		//~ Begin FGCObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		//~ End FGCObject interface

		FAudioDevice* GetAudioDevice() const;
		::Audio::FDeviceId GetAudioDeviceId() const;
		AActor* GetEmitterActor() const;

		// Whether an audition is currently running against this scene.
		bool IsAuditioning() const;

		// Swaps this scene's associated audio device.
		bool RecreateAudioDevice();

		// Drops sounds, activated reverb and mix state an audition run left on the device. No-op on a
		// device this scene does not have to itself.
		void ResetAudioState();

		// Drops every subscriber-held component and generator source on the device, so the next audition
		// does not start against the globally scoped ones the last run left.
		void ResetSubscriberState();

		void SetAuditioning(bool bInIsAuditioning);

		// Points the device's first listener at the given transform.
		void SetListenerTransform(const FTransform& InListenerTransform);

		// Silences the device through its main submix rather than stopping playback
		void SetMuted(bool bInMuted);

	private:
		// Requests a dedicated device and points the world and its context at it, replacing whatever this
		// scene held. The world keeps a handle of its own, which is why the replacement is requested
		// before the old one is let go rather than after.
		bool AcquireAudioDevice();

		bool OwnsAudioDevice() const;

		FAudioDeviceHandle AudioDevice;
		TObjectPtr<AActor> EmitterActor;

		bool bIsAuditioning = false;
		bool bIsMuted = false;
	};
} // namespace UE::Subsonic::Editor
