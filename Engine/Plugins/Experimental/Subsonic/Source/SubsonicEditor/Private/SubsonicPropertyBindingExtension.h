// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PropertyBindingExtension.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingMenu.h"


namespace UE::Subsonic
{
	// Forward Declarations
	class USubsonicEventCollection;

	namespace Core
	{
		struct FSubsonicEventCollectionDefinition;
	} // namespace Core

	namespace Editor
	{
		// Forward Declarations
		class USubsonicEventTreeDetailsView;

		void TransactEventCollection(FText Description, USubsonicEventCollection& Collection, TFunctionRef<void(Core::FSubsonicEventCollectionDefinition&)> TransactionFunc);

		// Gives each Inspector row of an action property not marked with the 'NoBinding' metadata a binding button, which opens
		// the binding menu (see BindingMenu::MakeMenu) with the parameters of the collection and of the event (an Event
		// parameter supersedes a Collection parameter of its name if it can drive the value). The button shows while the menu
		// would offer a parameter or the row is bound, asked as the row draws, so a parameter added or removed while the
		// Inspector shows the action shows or hides it. The button has the face of the action cards' binding buttons (see
		// BindingMenu::MakeButtonFace): a broken chain while the row is unbound, and a linked chain on the binding blue,
		// followed by the parameter's level and name, while it is bound. A bound row's value is read-only, as is a row inside a
		// bound property.
		class FSubsonicPropertyBindingExtension : public FPropertyBindingExtension
		{
		public:
			using FNavigateToPropertyOwnerFunc = TFunction<void(FName)>;

			// Called before a binding is added, changed or removed. Returning false cancels the edit.
			using FConfirmBindingEditFunc = TFunction<bool()>;

			FSubsonicPropertyBindingExtension(FNavigateToPropertyOwnerFunc InNavigateToPropertyOwner, FConfirmBindingEditFunc InConfirmBindingEdit);

			//~ Begin IDetailPropertyExtensionHandler
			virtual bool IsPropertyExtendable(const UClass* InObjectClass, const IPropertyHandle& InPropertyHandle) const override;
			virtual void ExtendWidgetRow(FDetailWidgetRow& WidgetRow, const IDetailLayoutBuilder& InDetailBuilder, const UClass* InObjectClass, TSharedPtr<IPropertyHandle> InPropertyHandle) override;
			//~ End IDetailPropertyExtensionHandler

		private:
			void ApplyBinding(
				FDetailWidgetRow& WidgetRow,
				const TSharedPtr<IPropertyHandle>& InPropertyHandle,
				USubsonicEventCollection& Collection,
				USubsonicEventTreeDetailsView& View) const;

			// Makes the row's value read-only while PropertyPath or one of AncestorPaths is bound.
			static void InitWidgetRow(
				USubsonicEventCollection& Collection,
				USubsonicEventTreeDetailsView& View,
				FName PropertyPath,
				const TArray<FName>& AncestorPaths,
				FDetailWidgetRow& WidgetRow);

			// The row's binding button for the value at PropertyPath, which TargetProperty holds.
			static TSharedRef<SWidget> MakeBindButton(
				USubsonicEventCollection& Collection,
				USubsonicEventTreeDetailsView& View,
				const FProperty* TargetProperty,
				FName PropertyPath,
				const FNavigateToPropertyOwnerFunc& Navigate,
				const FConfirmBindingEditFunc& ConfirmEdit);

			static TSharedRef<SWidget> GenerateBindingMenu(
				const FProperty* TargetProperty,
				FName PropertyPath,
				TFunction<FName()> GetCurrentBindingParam,
				TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
				TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView,
				const FNavigateToPropertyOwnerFunc& Navigate,
				const FConfirmBindingEditFunc& ConfirmEdit);

			// The level and name of the parameter bound to the row, as "Event > Frequency", or empty while the row is unbound.
			static FText GetBindingText(
				const FProperty* TargetProperty,
				TFunction<FName()> GetCurrentBindingParam,
				TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
				TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView);

			// The binding button's tooltip: the parameter bound to the row and the level that defines it, or "Bind this value to
			// a parameter." while the row is unbound.
			static FText GetBindingToolTip(
				const FProperty* TargetProperty,
				TFunction<FName()> GetCurrentBindingParam,
				TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
				TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView);

			static void RemoveBinding(
				TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
				TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView,
				FName PropertyPath,
				const FConfirmBindingEditFunc& ConfirmEdit);

			static void AddParamBinding(
				TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
				TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView,
				FName PropertyPath,
				FName SourceParamName,
				const FConfirmBindingEditFunc& ConfirmEdit);

			FNavigateToPropertyOwnerFunc NavigateToPropertyOwner;
			FConfirmBindingEditFunc ConfirmBindingEdit;
		};
	} // namespace Editor
} // namespace UE::Subsonic
