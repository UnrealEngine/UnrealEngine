// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFSharedAnimNodeDescExDetails.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IStructureDataProvider.h"
#include "PropertyHandle.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UObject/StructOnScope.h"

#define LOCTEXT_NAMESPACE "UAFSharedAnimNodeDescExDetails"

namespace UE::UAF::AnimNodeEditor
{
	namespace Private
	{
		// The node that InShared holds, for the property editor to read.
		// The property editor reads through this pointer on every refresh, so the read must not replace the node.
		// A write goes through MakeEditedNodesUnique first, which CustomizeChildren binds as the pre-change callback.
		static uint8* GetNodeMemory(const FUAFSharedAnimNodeDescEx& InShared)
		{
			return reinterpret_cast<uint8*>(const_cast<FUAFAnimNodeDescEx*>(&InShared.Get()));
		}

		// Exposes the node of each edited FUAFSharedAnimNodeDescEx.
		class FSharedAnimNodeDescExProvider : public IStructureDataProvider
		{
		public:
			explicit FSharedAnimNodeDescExProvider(const TSharedRef<IPropertyHandle>& InStructHandle)
				: StructHandle(InStructHandle)
			{
			}

			virtual bool IsValid() const override
			{
				return StructHandle->IsValidHandle();
			}

			virtual const UStruct* GetBaseStructure() const override
			{
				return FUAFAnimNodeDescEx::StaticStruct();
			}

			virtual void GetInstances(TArray<TSharedPtr<FStructOnScope>>& OutInstances, const UStruct* ExpectedBaseStructure) const override
			{
				if (!StructHandle->IsValidHandle())
				{
					return;
				}

				TArray<UPackage*> Packages;
				StructHandle->GetOuterPackages(Packages);
				StructHandle->EnumerateConstRawData([&OutInstances, &Packages, ExpectedBaseStructure](const void* RawData, const int32 DataIndex, const int32)
				{
					TSharedPtr<FStructOnScope> Instance;
					if (RawData != nullptr && ExpectedBaseStructure != nullptr && FUAFAnimNodeDescEx::StaticStruct()->IsChildOf(ExpectedBaseStructure))
					{
						Instance = MakeShared<FStructOnScope>(FUAFAnimNodeDescEx::StaticStruct(), GetNodeMemory(*static_cast<const FUAFSharedAnimNodeDescEx*>(RawData)));
						if (Packages.IsValidIndex(DataIndex))
						{
							Instance->SetPackage(Packages[DataIndex]);
						}
					}

					OutInstances.Add(Instance);
					return true;
				});
			}

			virtual bool IsPropertyIndirection() const override
			{
				return true;
			}

			virtual uint8* GetValueBaseAddress(uint8* ParentValueAddress, const UStruct* ExpectedBaseStructure) const override
			{
				if (ParentValueAddress == nullptr || ExpectedBaseStructure == nullptr || !FUAFAnimNodeDescEx::StaticStruct()->IsChildOf(ExpectedBaseStructure))
				{
					return nullptr;
				}

				// The indirection resolves the address again on every access, so a write lands on the node that the pre-change callback made unique.
				return GetNodeMemory(*reinterpret_cast<const FUAFSharedAnimNodeDescEx*>(ParentValueAddress));
			}

		private:
			TSharedRef<IPropertyHandle> StructHandle;
		};

		// Gives each edited struct a node that only that struct holds.
		// The property editor calls it after PreEditChange, so the transaction records the node from before the edit.
		static void MakeEditedNodesUnique(TWeakPtr<IPropertyHandle> InWeakStructHandle)
		{
			const TSharedPtr<IPropertyHandle> StructHandle = InWeakStructHandle.Pin();
			if (!StructHandle.IsValid() || !StructHandle->IsValidHandle())
			{
				return;
			}

			StructHandle->EnumerateRawData([](void* RawData, const int32, const int32)
			{
				if (RawData != nullptr)
				{
					static_cast<FUAFSharedAnimNodeDescEx*>(RawData)->MakeUniqueForEdit();
				}
				return true;
			});
		}
	}

	TSharedRef<IPropertyTypeCustomization> FSharedAnimNodeDescExDetails::MakeInstance()
	{
		return MakeShared<FSharedAnimNodeDescExDetails>();
	}

	void FSharedAnimNodeDescExDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
	{
		InHeaderRow.NameContent()
		[
			InPropertyHandle->CreatePropertyNameWidget()
		];
	}

	void FSharedAnimNodeDescExDetails::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
	{
		// The handle owns the delegate, so the delegate holds the handle weakly.
		InPropertyHandle->SetOnChildPropertyValuePreChange(FSimpleDelegate::CreateStatic(&Private::MakeEditedNodesUnique, TWeakPtr<IPropertyHandle>(InPropertyHandle)));

		// AddChildStructure applies the FUAFAnimNodeDescEx customization to the row.
		InChildBuilder.AddChildStructure(InPropertyHandle, MakeShared<Private::FSharedAnimNodeDescExProvider>(InPropertyHandle),
			InPropertyHandle->GetProperty()->GetFName(), LOCTEXT("NodeLabel", "Node"));
	}
}

#undef LOCTEXT_NAMESPACE
