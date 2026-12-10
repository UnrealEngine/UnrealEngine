// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentModifyDelegates.h"
#include "SGraphActionMenu.h"
#include "Widgets/Input/SSearchableComboBox.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"


// Forward Declarations
class FPropertyRestriction;
class IDetailChildrenBuilder;
class IDetailLayoutBuilder;
class UMetaSoundBuilderBase;
struct FPointerEvent;

namespace Metasound
{
	namespace Editor
	{
		const FName GetMissingPageName(const FGuid& InPageID);
		FName GetPageName(const FGuid& InPageID);

		class FMetaSoundDetailCustomizationBase : public IDetailCustomization
		{
		public:
			virtual ~FMetaSoundDetailCustomizationBase() = default;

			UE_DEPRECATED(5.8, "Use virtual IsEditable instead")
			bool IsGraphEditable() const;
			bool IsFormatEditable() const { return IsEditable(); }

			virtual bool IsEditable() const;

		protected:
			UObject* GetMetaSound() const;
			void InitBuilder(UObject& MetaSound);

			TStrongObjectPtr<UMetaSoundBuilderBase> Builder;
		};

		class FMetasoundDetailCustomization : public FMetaSoundDetailCustomizationBase
		{
		public:
			FMetasoundDetailCustomization(FName InDocumentPropertyName, bool bInDiffView = false);
			virtual ~FMetasoundDetailCustomization() = default;

			// IDetailCustomization interface
			virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
			// End of IDetailCustomization interface

		private:
			FName GetTemplatePropertyPath() const;
			FName GetInterfaceVersionsPropertyPath() const;
			FName GetRootClassPropertyPath() const;
			FName GetMetadataPropertyPath() const;

			void CustomizeDiffDetails(IDetailLayoutBuilder& DetailLayout, bool bIsSource);

			FName DocumentPropertyName;
			bool bDiffView = false;

			TArray<TSharedPtr<int64>> OutputFormatOptions;
			TSharedPtr<SComboBox<TSharedPtr<int64>>> OutputFormatCombo;
		};

		class FMetasoundPagesDetailCustomization : public FMetaSoundDetailCustomizationBase
		{
		public:
			FMetasoundPagesDetailCustomization();

			// FMetaSoundDetailCustomizationBase interface
			virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
			virtual bool IsEditable() const override;
			// End of FMetaSoundDetailCustomizationBase interface

		private:
			const FMetasoundFrontendDocument& GetConstDocumentChecked() const;
			UObject& GetMetaSoundChecked() const;
			bool IsBuilderValid() const;
			// RemovingPageID: page mid-removal, still in the document but not listed.
			void RebuildImplemented(const FGuid* RemovingPageID = nullptr);
			void RefreshView();
			void UpdateItemNames();

			TArray<TSharedPtr<FString>> AddableItems;

			TSet<FName> ImplementedNames;
			TSharedPtr<SSearchableComboBox> ComboBox;
			TSharedPtr<SVerticalBox> EntryWidgets;
			FName BuildPageName;

			class FPageListener : public Frontend::IDocumentBuilderTransactionListener
			{
				TWeakPtr<FMetasoundPagesDetailCustomization> Parent;

			public:
				FPageListener() = default;
				FPageListener(TSharedRef<FMetasoundPagesDetailCustomization> InParent)
					: Parent(InParent)
				{
				}

				virtual ~FPageListener() = default;

			private:
				virtual void OnBuilderReloaded(Frontend::FDocumentModifyDelegates& OutDelegates) override;
				void OnPageAdded(const Frontend::FDocumentMutatePageArgs& Args);
				void OnPageSet(const Frontend::FDocumentMutatePageArgs& Args);
				void OnRemovingPage(const Frontend::FDocumentMutatePageArgs& Args);
			};
			TSharedPtr<FPageListener> PageListener;
		};

		class FMetasoundInterfacesDetailCustomization : public FMetaSoundDetailCustomizationBase
		{
		public:
			// IDetailCustomization interface
			virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
			// End of IDetailCustomization interface

			virtual bool IsEditable() const override;

		private:
			void UpdateInterfaceNames();

			TArray<TSharedPtr<FString>> AddableInterfaceNames;

			TSet<FName> ImplementedInterfaceNames;
			TSharedPtr<SSearchableComboBox> InterfaceComboBox;
		};

		FText GetLiteralValueText(const FMetasoundFrontendLiteral& InLiteral);
		void AddLiteralElementRows(TSharedPtr<IPropertyHandle> LiteralHandle, IDetailChildrenBuilder& ChildBuilder);

		class FMetasoundFrontendLiteralCustomization : public IPropertyTypeCustomization
		{
		public:
			static TSharedRef<IPropertyTypeCustomization> MakeInstance(bool bInShowArrayElements)
			{
				return MakeShared<FMetasoundFrontendLiteralCustomization>(bInShowArrayElements);
			}

			FMetasoundFrontendLiteralCustomization(bool bInShowArrayElements)
				: bShowArrayElements(bInShowArrayElements)
			{
			}

			//~ Begin IPropertyTypeCustomization
			virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
			virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
			//~ End IPropertyTypeCustomization

		private:
			bool bShowArrayElements = false;
		};

		class FMetasoundFrontendClassInputDefaultCustomization : public IPropertyTypeCustomization
		{
		public:
			static TSharedRef<IPropertyTypeCustomization> MakeInstance()
			{
				return MakeShared<FMetasoundFrontendClassInputDefaultCustomization>();
			}

			//~ Begin IPropertyTypeCustomization
			virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
			virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
			//~ End IPropertyTypeCustomization
		};
	} // namespace Editor
} // namespace Metasound
