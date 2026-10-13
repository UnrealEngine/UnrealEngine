// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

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
	// Customizes both the sound and parameter-store pairings: FGeneratorSourceContext, a Sound and its store, and Play
	// Source's FGeneratorSourcePlayContext, whose Sound mode plays the first entry of its Sounds array. For the latter it
	// shows the mode with its own settings, a single Sound picker in Sound mode and the Waves array in Selector mode; with
	// actions in both kinds of mode selected, the mode alone.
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

		// Empty when the handle no longer resolves (see HasValidContextHandle).
		TArray<FContextView> GetContextViews() const;

		// True when the cached context handle still resolves to a live property node. A cached handle can
		// outlive its node when the referenced Sound recompiles and the enclosing instanced-struct rebuilds
		// its rows, and IsValid() reports only the shared pointer. AccessRawData passes the pinned node
		// straight to FPropertyNode::FindComplexParent without a null check, so this must gate every
		// AccessRawData and NotifyPreChange call on the handle.
		bool HasValidContextHandle() const;

		// Initializes each instance's Sound and drops the parameters it no longer offers, then rebuilds the rows.
		void OnSoundChanged();

		// Conforms each Play Source context's Sounds to its new mode, then refreshes as a Sound change does.
		void OnSoundModeChanged();

		// Sound mode's picker, which also takes a first entry into an empty Sounds array. Its Clear empties that entry
		// and keeps it.
		void OnSoundPicked(const FAssetData& Asset);

		// Opts into a new parameter, snapshotting its current default value.
		void OnSetParameter(FName ParamName);

		TSharedPtr<IPropertyHandle> StructPropertyHandle;
		TSharedPtr<IPropertyHandle> SoundHandle;
		TSharedPtr<IPropertyHandle> SoundModeHandle;
		TSharedPtr<IPropertyHandle> SourceParametersHandle;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;

		// Whether the property holds Play Source's FGeneratorSourcePlayContext, whose SoundHandle is the Sounds array.
		bool bIsPlayContext = false;
	};
} // namespace UE::Subsonic::Editor
