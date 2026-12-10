// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DocumentTemplates/MetasoundFrontendDocumentTemplate.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include "SubsonicAction_MetaSoundTemplate.generated.h"

// Forward Declarations
class UMetaSoundSourceBuilder;

namespace UE::Subsonic
{
	// Plays a transient MetaSound built from a MetaSound Template as a new sound. Its data store builds
	// the MetaSound when the executor registers.
	USTRUCT(DisplayName = "Play MetaSound Template", meta = (Category = "Sound"))
	struct FSubsonicEventAction_MetaSoundTemplatePlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_MetaSoundTemplatePlay() override = default;

	protected:
		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

	public:
#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		// A committed template change syncs SourceParameters to the template's graph inputs.
		// Every edit, drag steps included, reaches the sounds this action is playing.
		virtual bool OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter) override;
#endif // WITH_EDITOR

		// Name of the transient MetaSound built for an action, e.g. in Audio Insights: SoundName, then Name, then the event name.
		FName ResolveSoundName(FName InEventName) const;

		// The name Name binds to (see Core::FSubsonicEventActionBase::GetAudioHandleName).
		FName GetHandleName() const;

		// The sound the template plays.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;

		// Name of the transient MetaSound, e.g. in Audio Insights. Falls back to Name, then to the event name.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName SoundName;

		UPROPERTY(EditAnywhere, Category = "Template", meta = (NoBinding, ExcludeBaseStruct))
		TInstancedStruct<FMetaSoundFrontendDocumentTemplate> Template;

		// Values for the template's graph inputs.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;

#if WITH_EDITOR
	private:
		// Builds the template once to copy back the settings it derives (e.g. generated IDs) and to make
		// SourceParameters list exactly the template's graph inputs. New entries start at the input's default.
		// A template that fails to build leaves SourceParameters untouched.
		// Returns whether entries were added, removed or retyped, or the template was replaced.
		bool UpdateFromTemplate();

		// The template SourceParameters were last synced to.
		TInstancedStruct<FMetaSoundFrontendDocumentTemplate> SyncedTemplate;
#endif // WITH_EDITOR
	};

	USTRUCT(DisplayName = "Stop MetaSound Template", meta = (Category = "Sound"))
	struct FSubsonicEventAction_MetaSoundTemplateStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_MetaSoundTemplateStop() override = default;

	protected:
		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

	public:
#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

	public:
		// The sound of the Play MetaSound Template action to stop.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;
	};

	namespace MetaSoundTemplatePrivate
	{
		// Creates a source builder and applies the template, which builds the transient MetaSound.
		// Returns null when the builder cannot be created or the template fails to configure.
		UMetaSoundSourceBuilder* CreateTemplateBuilder(FName InSoundName, const TInstancedStruct<FMetaSoundFrontendDocumentTemplate>& InTemplate);
	} // namespace MetaSoundTemplatePrivate
} // namespace UE::Subsonic
