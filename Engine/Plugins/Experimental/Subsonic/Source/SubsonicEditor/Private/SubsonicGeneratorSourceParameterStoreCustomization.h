// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "IPropertyTypeCustomization.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class IPropertyUtilities;
class SWidget;
class UClass;

namespace UE::Subsonic
{
	// Forward Declarations
	struct FSubsonicObjectParameterType;

	namespace Editor
	{
		// Details customization for a bare FGeneratorSourceParameterStore authored without a Sound
		// providing a known parameter signature.
		class FSubsonicGeneratorSourceParameterStoreCustomization : public IPropertyTypeCustomization
		{
		public:
			static TSharedRef<IPropertyTypeCustomization> MakeInstance();

			// IPropertyTypeCustomization
			virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
			virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;

		private:
			// A type a free-form parameter can adopt: a scalar bag value type, or an Object entry carrying
			// the MetaSound registry data type its value class resolves from.
			struct FCustomTypeChoice
			{
				FText DisplayName;
				FName ObjectDataType;
				EPropertyBagPropertyType Type = EPropertyBagPropertyType::Float;
				const UClass* ValueClass = nullptr;
			};

			// Everything the "Set Custom..." popup reads and writes. Held by shared reference rather than
			// as direct members because the popup's widgets live on the Slate menu stack and can outlive
			// this customization, which the details framework destroys on any force-refresh.
			struct FCustomParameterState
			{
				TArray<TSharedPtr<FString>> TypeOptions;
				TMap<TSharedPtr<FString>, FCustomTypeChoice> ChoiceByOption;
				TSharedPtr<FString> SelectedOption;
				FCustomTypeChoice SelectedChoice;
				FText PendingName;
				bool bIsArray = false;

				// Names the owning property withholds via "HiddenSourceParameters", resolved once so the
				// per-frame Add-button validation does not reparse the metadata string.
				TSet<FName> HiddenNames;
			};

			TSharedRef<SWidget> BuildAddCustomParameterMenu();
			TSharedRef<SWidget> BuildSetParameterMenu();

			bool CanAddCustomParameter() const;
			bool CanSetParameter() const;
			bool IsResetToDefaultVisible(FName SanitizedBagName);

			// True when the cached store handle still resolves to a live property node. A cached handle can
			// outlive its node when the enclosing instanced-struct rebuilds its rows, and IsValid() reports
			// only the shared pointer, so this must gate every read of and write to the underlying store.
			bool HasValidStoreHandle() const;

			// Empty when the pending custom name may be added or is still blank; otherwise the reason it
			// cannot be, shown beneath the name box.
			FText GetCustomParameterNameError() const;

			FReply OnAddCustomParameterClicked();

			void OnRemoveParameter(FName SanitizedBagName);
			void OnResetToDefault(FName SanitizedBagName);
			void OnSetParameter(FName ParamName);
			void RequestRefresh();

			TSharedPtr<IPropertyHandle> StructPropertyHandle;
			TSharedPtr<IPropertyHandle> ParametersHandle;
			TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;
			TSharedPtr<FCustomParameterState> CustomState;
		};
	} // namespace Editor
} // namespace UE::Subsonic
