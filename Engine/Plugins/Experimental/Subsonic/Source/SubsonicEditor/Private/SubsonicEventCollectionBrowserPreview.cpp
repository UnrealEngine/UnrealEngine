// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionBrowserPreview.h"

#include "AudioDeviceManager.h"
#include "Components/AudioComponent.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutor.h"
#include "SubsonicParameterStore.h"
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic::Editor
{
	namespace EventCollectionBrowserPreviewPrivate
	{
		UAudioComponent* FindPlayingEditorPreview()
		{
			UAudioComponent* EditorPreview = GEditor ? GEditor->GetPreviewAudioComponent() : nullptr;
			return EditorPreview && EditorPreview->IsPlaying() ? EditorPreview : nullptr;
		}
	} // namespace EventCollectionBrowserPreviewPrivate

	FEventCollectionBrowserPreview::FEventCollectionBrowserPreview()
	{
		AssetsPreDeleteHandle = UE::Editor::Assets::OnAssetsPreDelete.AddRaw(this, &FEventCollectionBrowserPreview::HandleAssetsPreDelete);
		PackageReloadedHandle = FCoreUObjectDelegates::OnPackageReloaded.AddRaw(this, &FEventCollectionBrowserPreview::HandlePackageReloaded);
	}

	FEventCollectionBrowserPreview::~FEventCollectionBrowserPreview()
	{
		UE::Editor::Assets::OnAssetsPreDelete.Remove(AssetsPreDeleteHandle);
		FCoreUObjectDelegates::OnPackageReloaded.Remove(PackageReloadedHandle);
		Stop();
	}

	bool FEventCollectionBrowserPreview::Play(USubsonicEventCollection& InCollection)
	{
		using namespace EventCollectionBrowserPreviewPrivate;

		Stop();

		const Core::FSubsonicEventCollectionDefinition& Definition = InCollection.GetDefinition();
		const Core::FSubsonicBrowserPreviewSettings& Settings = Definition.GetBrowserPreviewSettings();
		if (!Definition.CanBrowserPreviewEvent(Settings.EventName))
		{
			return false;
		}

		const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		const ::Audio::FDeviceId DeviceId = GEditor ? GEditor->GetMainAudioDeviceID() : INDEX_NONE;
		if (!DeviceManager || !DeviceManager->IsValidAudioDevice(DeviceId))
		{
			return false;
		}

		// One preview plays at a time across the editor, so the editor's own, as the Content Browser plays a sound, stops.
		if (UAudioComponent* EditorPreview = FindPlayingEditorPreview())
		{
			EditorPreview->Stop();
		}

		// A preview world plays nothing until audio playback is allowed. It needs no lights or physics.
		if (!PreviewScene.IsValid())
		{
			PreviewScene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues()
				.AllowAudioPlayback(true)
				.SetCreateDefaultLighting(false)
				.SetCreatePhysicsScene(false)
				.SetTransactional(false));
		}

		// Parented to the preview world, which gives the sounds a world but no position, so they play unattenuated.
		UWorld* PreviewWorld = PreviewScene->GetWorld();
		Executor = PreviewWorld ? USubsonicEventCollectionExecutor::Create(*PreviewWorld, "EventCollectionBrowserPreview", InCollection, DeviceId) : nullptr;
		if (!IsValid(Executor) || !Executor->IsValid() || !Executor->GetExecutor().ExecuteEvent(Settings.EventName, FSubsonicParameterStore()))
		{
			Stop();
			return false;
		}

		Collection = &InCollection;
		StopTime = Settings.bEnableTimeout && Settings.Timeout > 0.0f ? FPlatformTime::Seconds() + Settings.Timeout : -1.0;
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FEventCollectionBrowserPreview::Tick));
		return true;
	}

	void FEventCollectionBrowserPreview::Stop()
	{
		if (TickHandle.IsValid())
		{
			FTSTicker::RemoveTicker(TickHandle);
			TickHandle.Reset();
		}

		// Unregistering stops what the executor plays.
		if (IsValid(Executor))
		{
			Executor->Unregister();
		}
		Executor = nullptr;
		Collection = nullptr;
		StopTime = -1.0;
	}

	bool FEventCollectionBrowserPreview::IsPlaying(const FSoftObjectPath& CollectionPath) const
	{
		return Collection && IsValid(Executor) && Executor->IsValid() && FSoftObjectPath(Collection) == CollectionPath;
	}

	const USubsonicEventCollection* FEventCollectionBrowserPreview::GetPlayingCollection() const
	{
		return Collection;
	}

	void FEventCollectionBrowserPreview::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(Collection);
		Collector.AddReferencedObject(Executor);
	}

	FString FEventCollectionBrowserPreview::GetReferencerName() const
	{
		return TEXT("UE::Subsonic::Editor::FEventCollectionBrowserPreview");
	}

	bool FEventCollectionBrowserPreview::Tick(float /*DeltaTime*/)
	{
		using namespace EventCollectionBrowserPreviewPrivate;

		const bool bHasTimedOut = StopTime >= 0.0 && FPlatformTime::Seconds() >= StopTime;

		// The editor's preview was stopped when this one started, so one playing now started since.
		if (bHasTimedOut || FindPlayingEditorPreview())
		{
			// The ticker drops this delegate on the false return; removing it from inside its own tick is left to that.
			TickHandle.Reset();
			Stop();
			return false;
		}

		return true;
	}

	void FEventCollectionBrowserPreview::HandleAssetsPreDelete(const TArray<UObject*>& Objects)
	{
		if (Collection && Objects.Contains(Collection.Get()))
		{
			Stop();
		}
	}

	void FEventCollectionBrowserPreview::HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
	{
		if (Phase == EPackageReloadPhase::PrePackageFixup && Event && Collection && Collection->GetPackage() == Event->GetOldPackage())
		{
			Stop();
		}
	}
} // namespace UE::Subsonic::Editor
