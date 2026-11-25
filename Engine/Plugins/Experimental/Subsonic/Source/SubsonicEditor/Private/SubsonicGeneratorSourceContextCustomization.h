// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "IPropertyTypeCustomization.h"
#include "Layout/Visibility.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FAssetThumbnailPool;
class IDetailChildrenBuilder;
class IPropertyHandle;
class IPropertyUtilities;
class SWidget;
class USoundWave;
struct FAssetData;

namespace UE::Subsonic
{
	struct FGeneratorSourceParameterStore;
	struct FGeneratorSourcePlayContext;
}

namespace UE::Subsonic::Editor
{
	/**
	 * Customizes both the sound and parameter-store pairings: FGeneratorSourceContext, a Sound and its store, and Play
	 * Source's FGeneratorSourcePlayContext, whose sounds are an FSoundContainer.
	 *
	 * For Play Source it shows the container's Load Behavior and Mode, then rows that follow the mode. Sound mode: one
	 * Sound picker on the first entry's wave, then the shared level, pitch and filters and that entry's window, fades and
	 * release, which hide while the Sound is a MetaSound, as it reads its own parameters. Selector mode: the shared values,
	 * then the Waves, one group per entry headed by its wave and holding all of its own values. The values sit as plain
	 * rows, out of the instanced UStructs that hold them, whose types the action's rules set. With actions in both kinds of
	 * mode selected, Load Behavior and Mode alone show.
	 */
	class FGeneratorSourceContextCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// IPropertyTypeCustomization
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;

		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;

		// Row callbacks bound onto each parameter row by the shared row builder. SanitizedBagName is the
		// bag's property identifier (FPropertyBagPropertyDesc::Name) and matches the key in
		// FGeneratorSourceParameterStore::GetParameterInfo(). Reset resolves the default from the Sound.
		bool IsResetToDefaultVisible(FName SanitizedBagName);
		void OnRemoveParameter(FName SanitizedBagName);
		void OnResetToDefault(FName SanitizedBagName);

	private:
		// One customized instance: its store and the Sound the store's parameters resolve against.
		struct FContextView
		{
			FGeneratorSourceParameterStore* Store = nullptr;
			USoundWave* Sound = nullptr;

			// Set for Play Source's context only.
			FGeneratorSourcePlayContext* PlayContext = nullptr;
		};

		void AddPlayContextRows(IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils);

		// False when the owning property's SourceParametersSoundClass metadata names a class the Sound is not
		// of. Read when the rows are built; OnSoundChanged rebuilds them.
		bool AreSourceParametersShown() const;

		// Builds the "Set Parameter" drop-down menu, organised by group
		TSharedRef<SWidget> BuildSetParameterMenu();

		// Returns true when at least one candidate parameter is not yet added. The Default group
		// is always present, so this is false only when every available parameter has been added.
		bool CanSetParameter();

		// Empty when the handle no longer resolves (see HasValidContextHandle). bLoadSounds loads Play Source's Sound mode
		// sound if it is not loaded yet; without it a view holds the sound only while it is loaded, for a check made every
		// frame, which must never load one.
		TArray<FContextView> GetContextViews(bool bLoadSounds = true) const;

		// Sound mode's playback values hide while a selected action's Sound is a MetaSound. Read every frame, so a Sound
		// set on the card hides them too.
		EVisibility GetSoundModeValuesVisibility() const;

		// True when the cached context handle still resolves to a live property node. A cached handle can
		// outlive its node when the referenced Sound recompiles and the enclosing instanced-struct rebuilds
		// its rows, and IsValid() reports only the shared pointer. AccessRawData passes the pinned node
		// straight to FPropertyNode::FindComplexParent without a null check, so this must gate every
		// AccessRawData and NotifyPreChange call on the handle.
		bool HasValidContextHandle() const;

		// One selector entry of the Waves array: a group headed by its wave, holding its values.
		void OnGenerateWaveEntry(TSharedRef<IPropertyHandle> EntryHandle, int32 Index, IDetailChildrenBuilder& ChildBuilder);

		// Conforms each Play Source context's sounds to their mode, so every entry holds the values Play Source reads and
		// a selector only the waves it picks. Then initializes each instance's Sound, drops the parameters it no longer
		// offers, and rebuilds the rows. Bound to the mode, the entries array and each wave, never to the values, so an
		// edit of a value rebuilds nothing.
		void OnSoundChanged();

		// Sound mode's picker, which also takes a first entry into an empty container. Its Clear empties that entry and
		// keeps it.
		void OnSoundPicked(const FAssetData& Asset);

		// Opts into a new parameter, snapshotting its current default value.
		void OnSetParameter(FName ParamName);

		TSharedPtr<IPropertyHandle> StructPropertyHandle;

		// FGeneratorSourceContext's Sound, or Play Source's entries array, FSoundContainer::SoundData.
		TSharedPtr<IPropertyHandle> SoundHandle;

		// Play Source's FSoundContainer members other than its entries.
		TSharedPtr<IPropertyHandle> ContainerMetadataHandle;
		TSharedPtr<IPropertyHandle> LoadBehaviorHandle;
		TSharedPtr<IPropertyHandle> SoundModeHandle;

		TSharedPtr<IPropertyHandle> SourceParametersHandle;
		TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;

		// Whether the property holds Play Source's FGeneratorSourcePlayContext.
		bool bIsPlayContext = false;
	};
} // namespace UE::Subsonic::Editor
