// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "IPropertyAccessEditor.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FProperty;
class SWidget;
class UScriptStruct;

namespace UE::Subsonic::Core
{
	struct FSubsonicEventActionBase;
	struct FSubsonicEventCollectionDefinition;
} // namespace UE::Subsonic::Core

namespace UE::Subsonic::Editor
{
	// Extends FBindingContextStruct to accept a const UPropertyBag* and track
	// whether the binding originates from an event-level parameter bag.
	// The const_cast in the constructor is required because FBindingContextStruct::Struct
	// is a non-const UStruct* -- the underlying property-access API is not const-correct.
	struct FSubsonicBindingContextStruct : public FBindingContextStruct
	{
		bool bIsEventBinding = false;

		FSubsonicBindingContextStruct(
			const UPropertyBag* InBag,
			const FSlateBrush* InIcon = nullptr,
			const FText& InDisplayText = FText::GetEmpty(),
			const FText& InTooltipText = FText::GetEmpty(),
			const FText& InSection = FText::GetEmpty())
			: FBindingContextStruct(const_cast<UPropertyBag*>(InBag), InIcon, InDisplayText, InTooltipText, InSection)
		{
		}
	};

	/**
	 * The menu that binds one action property to a parameter, shared by the Inspector's binding widget (see
	 * FSubsonicPropertyBindingExtension) and the binding buttons on action cards. It lists each parameter name the action's
	 * event can see that a binding on the property can read: the event's own, the collection's or an ancestor's, as a
	 * cooked build reads them (see BindingUtils::FindBindingSource). Each entry is tinted by its type and says where it is
	 * defined, and Remove Binding follows while a parameter is bound. The caller owns the edit: the menu only reports the
	 * pick.
	 */
	namespace BindingMenu
	{
		struct FMenuArgs
		{
			// The collection whose parameters the menu offers, with its ancestors' and those of its event EventName.
			const Core::FSubsonicEventCollectionDefinition* Collection = nullptr;
			FName EventName;

			// The property the binding drives, which decides the parameters offered (see
			// BindingUtils::ArePropertiesBindingCompatible).
			const FProperty* TargetProperty = nullptr;

			// The parameter bound now, or None.
			TFunction<FName()> GetCurrentBinding;

			// Called, once the menu has closed, with a parameter other than the bound one.
			TFunction<void(FName)> OnBind;

			// Called by Remove Binding.
			TFunction<void()> OnUnbind;

			// Selects where a parameter is defined: EventName for an event parameter, None for a collection one. Unset, an
			// entry names its source as plain text rather than a link.
			TFunction<void(FName)> OnNavigate;
		};

		// The binding contexts for the parameters visible to EventName, in ascending precedence: the inherited ancestor
		// collection bags (rightmost first, so the leftmost ancestor wins a later name-dedup), then the local collection
		// bag, then the event bag, flagged bIsEventBinding. Mirrors the resolution order of FindStaleBindings and
		// FindEffectiveCollectionParameterDesc.
		void BuildBindingContexts(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, TArray<FSubsonicBindingContextStruct>& OutContexts);

		// Whether the menu would offer a parameter for TargetProperty: one visible to EventName that can drive it, as the
		// runtime reads it.
		bool HasCompatibleParameter(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, const FProperty& TargetProperty);

		// Where a binding on an action of the event EventName reads the parameter ParameterName from, as the runtime binds it
		// (see FSubsonicEventCollectionDefinition::BindAllParameters): the event's own parameter when the event defines one,
		// else the collection's, its own or an ancestor's.
		enum class EParameterLevel : uint8
		{
			// Neither the event nor the collection defines the parameter.
			None,
			Event,
			Collection
		};

		// With TargetProperty, the level of the parameter a binding on it reads (see BindingUtils::FindBindingSource), so an
		// event parameter of another type leaves the collection's to bind. Without one, by name alone: the event's own
		// before the collection's.
		EParameterLevel FindParameterLevel(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, FName ParameterName, const FProperty* TargetProperty = nullptr);

		TSharedRef<SWidget> MakeMenu(const FMenuArgs& Args);

		// Copies into each value Action, an ActionStruct of the event EventName, binds the value of the parameter its
		// binding reads, outermost first (see BindingUtils::SeedBindings), as BindAllParameters does for the collection, so
		// a value just bound holds its parameter's value and a value inside it keeps its own binding's.
		void SeedBoundValues(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct);
	} // namespace BindingMenu
} // namespace UE::Subsonic::Editor
