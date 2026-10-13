// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

class IPropertyUtilities;
class SWidget;

namespace UE::Subsonic::Editor
{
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
		// False when the owning property's SourceParametersSoundClass metadata names a class the Sound is not
		// of. Read when the rows are built; OnSoundChanged rebuilds them.
		bool AreSourceParametersShown() const;

		// Builds the "Set Parameter" drop-down menu, organised by group
		TSharedRef<SWidget> BuildSetParameterMenu();

		// Returns true when at least one candidate parameter is not yet added. The Default group
		// is always present, so this is false only when every available parameter has been added.
		bool CanSetParameter();

		// True when the cached context handle still resolves to a live property node. A cached handle can
		// outlive its node when the referenced Sound recompiles and the enclosing instanced-struct rebuilds
		// its rows, and IsValid() reports only the shared pointer. AccessRawData passes the pinned node
		// straight to FPropertyNode::FindComplexParent without a null check, so this must gate every
		// AccessRawData and NotifyPreChange call on the handle.
		bool HasValidContextHandle() const;

		// Invokes FGeneratorSourceContext::Rebuild on every struct instance the
		// customization is editing, refreshing the sibling SourceParameters store.
		void OnSoundChanged();

		// Opts into a new parameter, snapshotting its current default value.
		void OnSetParameter(FName ParamName);

		TSharedPtr<IPropertyHandle> StructPropertyHandle;
		TSharedPtr<IPropertyHandle> SoundHandle;
		TSharedPtr<IPropertyHandle> SourceParametersHandle;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;
	};
} // namespace UE::Subsonic::Editor
