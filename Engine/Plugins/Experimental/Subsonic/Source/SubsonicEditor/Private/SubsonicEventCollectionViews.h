// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "Misc/Optional.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicValidation.h"

#include "SubsonicEventCollectionViews.generated.h"

class IPropertyTypeCustomization;
class UScriptStruct;


namespace UE::Subsonic::Editor
{
	// The worst severity of the validation findings about one row's subject, and their messages, one per line.
	struct FRowDiagnostic
	{
		Core::Validation::ESeverity Severity = Core::Validation::ESeverity::Info;
		FText Message;

		// Raises Severity to the finding's and appends its message.
		void Add(const Core::Validation::FSubsonicDataValidationContext& Finding);

		// Whether the two would show the same, comparing messages with case.
		bool operator==(const FRowDiagnostic& Other) const;
	};

	// The Warning and Error findings of Collection's validation that name a collection parameter, names included,
	// gathered per parameter.
	TMap<FName, FRowDiagnostic> CollectParameterDiagnostics(const USubsonicEventCollection& Collection);

	// An alert icon in Diagnostic's severity color, with its messages as the tooltip.
	TSharedRef<SWidget> MakeDiagnosticIcon(const FRowDiagnostic& Diagnostic);

	DECLARE_DELEGATE_ThreeParams(FOnSubsonicAudioObjectRenamed, const UScriptStruct& /*HandleType*/, FName /*OldName*/, FName /*NewName*/);
	DECLARE_DELEGATE_OneParam(FOnSubsonicAudioObjectAction, FName /*Name*/);

	// An audio object of a collection, which is a name it declares or inherits (see SubsonicDataStoreHandle.h), with what its
	// row in the Variables tab shows.
	struct FAudioObject
	{
		enum class ESource : uint8
		{
			Local,
			Inherited
		};

		FName Name;
		const UScriptStruct* HandleType = nullptr;

		// In name order.
		TArray<FName> Tags;
		FText Description;
		ESource Source = ESource::Local;

		// The collection an inherited name comes from.
		FText SourceCollectionName;

		// How many actions of the effective events use the name, and those events.
		int32 NumActions = 0;
		TArray<FName> EventNames;

		// How many of those actions belong to the collection's own events.
		int32 NumLocalActions = 0;

		TOptional<FRowDiagnostic> Diagnostic;

		// Whether the two would show the same, comparing names and text with case.
		bool operator==(const FAudioObject& Other) const;
	};

	// The audio objects of one handle type, in name order.
	struct FAudioObjectGroup
	{
		const UScriptStruct* HandleType = nullptr;
		TArray<FAudioObject> AudioObjects;

		bool operator==(const FAudioObjectGroup& Other) const;
	};

	// The audio objects that the actions of Collection's effective events use, a group per handle type in the order of the
	// types' display names.
	TArray<FAudioObjectGroup> CollectAudioObjects(const USubsonicEventCollection& Collection);

	// Base implementation for Subsonic Collection view wrappers that coincide with edit customizations
	UCLASS(MinimalAPI)
	class USubsonicEventCollectionViewBase : public UObject
	{
		GENERATED_BODY()

	public:

		void SetCollection(USubsonicEventCollection* InCollection) { Collection = InCollection; }
		const USubsonicEventCollection* GetConstCollection() const { return Collection.Get(); }
		USubsonicEventCollection* GetCollection() { return Collection.Get(); }

	private:
		TWeakObjectPtr<USubsonicEventCollection> Collection;
	};

	// What the Variables tab shows (see FCollectionVariablesDetailCustomization). Its audio object rows never write the
	// collection; they raise their edits here for the editor to apply.
	UCLASS(MinimalAPI)
	class USubsonicCollectionVariablesView : public USubsonicEventCollectionViewBase
	{
		GENERATED_BODY()

	public:
		// Selects the audio object Name, or clears the selection for NAME_None, and reports it.
		void SelectAudioObject(FName Name);

		// Drops the selection without reporting it, for an owner that has shown something else in the Details panel.
		void ClearAudioObjectSelection() { SelectedAudioObject = NAME_None; }

		// The selected audio object's name, or NAME_None.
		FName GetSelectedAudioObject() const { return SelectedAudioObject; }

		FOnSubsonicAudioObjectRenamed OnRenameAudioObject;

		// Fired when the user selects an audio object, and with NAME_None when the selection goes, as when the user clicks
		// beside the rows or the selected name no longer exists.
		FOnSubsonicAudioObjectAction OnAudioObjectSelectionChanged;

		// The audio objects the rows show, as of the last time the Details view built them (see CollectAudioObjects).
		TArray<FAudioObjectGroup> ShownAudioObjects;

		// The findings the parameter rows show, as of the last time the Details view built them (see
		// CollectParameterDiagnostics).
		TMap<FName, FRowDiagnostic> ShownParameterDiagnostics;

	private:
		FName SelectedAudioObject;
	};

	UCLASS(MinimalAPI)
	class USubsonicEventTreeDetailsView : public USubsonicEventCollectionViewBase
	{
		GENERATED_BODY()

	public:
		FName Event;
		int32 ActionIndex = INDEX_NONE;
	};

	UCLASS(MinimalAPI)
	class USubsonicAudioObjectDetailsView : public USubsonicEventCollectionViewBase
	{
		GENERATED_BODY()

	public:
		// The audio object the Details panel shows: a name the collection declares or inherits (see SubsonicDataStoreHandle.h).
		FName Name;
	};

	class FCollectionPropertyCustomizationBase : public IDetailCustomization
	{
	protected:
		FText HeaderName;

	protected:
		static TSharedPtr<IPropertyHandle> CacheCollectionPropertyHandle(
			IDetailLayoutBuilder& LayoutBuilder,
			USubsonicEventCollectionViewBase& View,
			FName ChildPropertyName);

		static USubsonicEventCollectionViewBase* GetViewFromBuilder(IDetailLayoutBuilder& LayoutBuilder);
	};

	// The Variables tab: a Parameters category, whose header holds the add and remove-all buttons, listing the
	// collection's own parameters and then those it inherits, then a category per handle type listing the collection's
	// audio objects of that type (see SSubsonicAudioObjectRow). The tab's search matches the names, tags and handle types of
	// audio objects.
	class FCollectionVariablesDetailCustomization : public FCollectionPropertyCustomizationBase
	{
	public:
		FCollectionVariablesDetailCustomization();

		// IDetailCustomization interface
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
		// End of IDetailCustomization interface

	private:
		// The handle of the collection's Parameters store, held while the layout lives: the parameter rows and the
		// inherited rows' override buttons reach the store through weak handles, and no row holds this one.
		TSharedPtr<IPropertyHandle> ParametersStoreHandle;
	};

	class FEventTreeSelectionDetailCustomization : public FCollectionPropertyCustomizationBase
	{
	public:
		FEventTreeSelectionDetailCustomization();

		virtual void CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder) override;

	private:
		// The customizations that lay an action's play context out as its own rows (see
		// FGeneratorSourceContextCustomization::AddInlineRows), held while the layout lives, as the rows call back into them.
		TArray<TSharedRef<IPropertyTypeCustomization>> InlineCustomizations;
	};

	// The Details panel for an audio object selected in the Variables tab: a category headed by its name and handle type,
	// holding its description and its tags. A name the collection inherits shows read-only, as its tags and description
	// belong to the collection that declares it.
	class FAudioObjectDetailCustomization : public FCollectionPropertyCustomizationBase
	{
	public:
		virtual void CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder) override;
	};
} // namespace UE::Subsonic::Editor