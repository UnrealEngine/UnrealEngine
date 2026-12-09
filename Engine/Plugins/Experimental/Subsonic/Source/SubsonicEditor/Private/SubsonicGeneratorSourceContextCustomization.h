// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "IPropertyTypeCustomization.h"
#include "Layout/Visibility.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FAssetThumbnailPool;
class IDetailCategoryBuilder;
class IDetailChildrenBuilder;
class IDetailLayoutBuilder;
class IPropertyHandle;
class IPropertyUtilities;
class SWidget;
class USoundWave;
struct FAssetData;
struct FSlateFontInfo;

class FStructProperty;

namespace UE::Subsonic
{
	struct FGeneratorSourceParameterStore;
	struct FSoundContainer;
	struct FSoundContainerRules;
}

namespace UE::Subsonic::Editor
{
	/**
	 * Customizes both the sound and parameter-store pairings: FGeneratorSourceContext, a Sound and its store, and a context
	 * of a Sounds FSoundContainer and a SourceParameters store, Play Source's FGeneratorSourcePlayContext and Play
	 * Sound's, whose sounds conform under the rules their action registered (see SoundContainer::FindConsumer).
	 *
	 * For a container context it shows the container's Load Behavior and Mode, then rows that follow the mode. Sound mode: one
	 * Sound picker on the first entry's wave, then the shared level, pitch and filters and that entry's window, fades and
	 * release, which hide while the Sound is a MetaSound, as it reads its own parameters. Selector mode: the shared values,
	 * then the Waves, one group per entry headed by its wave and holding all of its own values. The values sit as plain
	 * rows, out of the instanced UStructs that hold them, whose types the action's rules set. With actions in both kinds of
	 * mode selected, Load Behavior and Mode alone show. The values the action's card shows on its knobs hide while the card
	 * shows them, unless the action's type is viewed in the Details panel, which edits it here with every property exposed.
	 *
	 * The Inspector lays a play context out as its action's own rows, with no row of its own (see AddInlineRows).
	 */
	class FGeneratorSourceContextCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// IPropertyTypeCustomization
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;

		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;

		// Whether PropertyHandle holds a context of a sound container and a MetaSound store, as Play Source's and Play Sound's
		// are, which AddInlineRows lays out.
		static bool IsPlayContext(const IPropertyHandle& PropertyHandle);

		// Lays the play context PropertyHandle holds out as rows of CategoryBuilder, with no row of its own, so its members
		// read as its action's own. The rows call back into this customization, which must outlive them.
		void AddInlineRows(TSharedRef<IPropertyHandle> PropertyHandle, IDetailLayoutBuilder& LayoutBuilder, IDetailCategoryBuilder& CategoryBuilder);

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

			// Set for a container context only.
			FSoundContainer* Sounds = nullptr;
		};

		// What CustomizeHeader and AddInlineRows both set up from the context's handle.
		void Initialize(TSharedRef<IPropertyHandle> PropertyHandle, TSharedPtr<IPropertyUtilities> PropertyUtilities, TSharedPtr<FAssetThumbnailPool> InThumbnailPool);

		// The context's rows, as a struct row's children (IDetailChildrenBuilder) or straight into a category
		// (IDetailCategoryBuilder).
		template <typename BuilderType>
		void AddRows(BuilderType& Builder, const FSlateFontInfo& RegularFont);

		template <typename BuilderType>
		void AddPlayContextRows(BuilderType& Builder, const FSlateFontInfo& RegularFont);

		// Collapsed while the action's card edits the value, as it does the sound mode and its knobs' values, unless the
		// action's type is viewed in the Details panel. Read every frame, so switching the view shows or hides them at once.
		EVisibility GetCardValuesVisibility() const;

		// Sound mode's values show while GetSoundModeValuesVisibility and GetCardValuesVisibility both show them.
		EVisibility GetSoundModeCardValuesVisibility() const;

		// Sound mode's Sound row, which the card's sound drop-down sets: shown as GetCardValuesVisibility shows values, and
		// while a binding drives the Sound, as the row is the binding's only control.
		EVisibility GetSoundRowVisibility() const;

		// Whether a binding drives Sound mode's Sound, read from the action that holds the context.
		bool IsSoundBound() const;

		// False while a binding drives the whole container of an action that holds the context, of every one selected: the
		// container's rows then show the binding's default, read-only, the values every wave plays with included, as the
		// binding supplies all of them.
		bool IsContainerUnbound() const;

		// False while the entry at EntryIndex takes no edit: while the whole container is bound, or while a binding of its
		// own supplies the entry's wave, which holds the entry's values at their defaults.
		bool IsEntryValueEditable(int32 EntryIndex) const;

		// False when the owning property's SourceParametersSoundClass metadata names a class the Sound is not
		// of. Read when the rows are built; OnSoundChanged rebuilds them.
		bool AreSourceParametersShown() const;

		// Builds the "Set Parameter" drop-down menu, organised by group
		TSharedRef<SWidget> BuildSetParameterMenu();

		// Returns true when at least one candidate parameter is not yet added. The Default group
		// is always present, so this is false only when every available parameter has been added.
		bool CanSetParameter();

		// Empty when the handle no longer resolves (see HasValidContextHandle). bLoadSounds loads a container's Sound mode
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

		// Conforms each container context's sounds to their mode under SoundRules, so every entry holds the values the action
		// reads and a selector only the waves it picks. Then initializes each instance's Sound, drops the parameters it no longer
		// offers, and rebuilds the rows. Bound to the mode, the entries array and each wave, never to the values, so an
		// edit of a value rebuilds nothing.
		void OnSoundChanged();

		// Sound mode's picker, which also takes a first entry into an empty container. Its Clear empties that entry and
		// keeps it.
		void OnSoundPicked(const FAssetData& Asset);

		// Opts into a new parameter, snapshotting its current default value.
		void OnSetParameter(FName ParamName);

		TSharedPtr<IPropertyHandle> StructPropertyHandle;

		// FGeneratorSourceContext's Sound, or a container context's entries array, FSoundContainer::SoundData.
		TSharedPtr<IPropertyHandle> SoundHandle;

		// The container's members other than its entries.
		TSharedPtr<IPropertyHandle> ContainerDataHandle;
		TSharedPtr<IPropertyHandle> LoadBehaviorHandle;
		TSharedPtr<IPropertyHandle> SoundModeHandle;
		TSharedPtr<IPropertyHandle> PlaybackModeHandle;

		TSharedPtr<IPropertyHandle> SourceParametersHandle;
		TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;

		// Whether the property holds a container context, and its Sounds and SourceParameters members.
		bool bIsPlayContext = false;
		const FStructProperty* SoundsProperty = nullptr;
		const FStructProperty* SourceParametersProperty = nullptr;

		// The rules a container context's sounds conform under.
		const FSoundContainerRules* SoundRules = nullptr;

		// The type of the action that holds the context, whose view mode decides whether its knobs' values show.
		FName ActionStructName;
	};
} // namespace UE::Subsonic::Editor
