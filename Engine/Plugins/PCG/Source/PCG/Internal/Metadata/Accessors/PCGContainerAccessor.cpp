// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/Accessors/PCGContainerAccessor.h"

#include "Metadata/Accessors/PCGAttributeAccessorHelpersInternal.h"

TUniquePtr<IPCGAttributeAccessor> PCGContainerAccessorHelpers::MakeContainerAccessor(TConstArrayView<const FProperty*> PropertyChain)
{
	// Find the container property in the chain. Make sure that there is just a single one.
	int32 ContainerPropertyIndex = INDEX_NONE;
	int32 Index = 0;
	const FArrayProperty* ArrayProperty = nullptr;
	for (const FProperty* Property : PropertyChain)
	{
		check(Property);
		if (Property->IsA<FArrayProperty>())
		{
			if (ContainerPropertyIndex != INDEX_NONE)
			{
				UE_LOG(LogPCG, Error, TEXT("[PCGContainerAccessorHelpers::MakeContainerAccessor] Tried to create an accessor on a property chain with multiple containers. Unsupported."))
				return nullptr;
			}
				
			ContainerPropertyIndex = Index;
			ArrayProperty = CastField<FArrayProperty>(Property);
		}
			
		++Index;
	}

	if (ContainerPropertyIndex == INDEX_NONE || ContainerPropertyIndex >= PropertyChain.Num() - 1)
	{
		return nullptr;
	}

	check(ArrayProperty);

	TArray<const FProperty*> ParentProperties(PropertyChain.GetData(), ContainerPropertyIndex + 1);
	TArray<const FProperty*> ChildProperties(PropertyChain.GetData() + ContainerPropertyIndex + 1, PropertyChain.Num() - ContainerPropertyIndex - 1);

	using namespace PCGAttributeAccessorHelpers::Internal;

	return DispatchPropertyTypes(ChildProperties.Last(),
		[&ParentProperties, &ChildProperties, ArrayProperty]<typename TypedAccessor, typename PropertyType>(Signature<TypedAccessor> SignatureDummy, const PropertyType* TypedProperty) -> TUniquePtr<IPCGAttributeAccessor>
			{
				using UnderlyingType = typename TypedAccessor::Type;

				TUniquePtr<IPCGAttributeAccessor> UnderlyingAccessor = MakeUnique<TypedAccessor>(TypedProperty, MoveTemp(ChildProperties));
				if (!UnderlyingAccessor)
				{
					return nullptr;
				}
				else if (ArrayProperty)
				{
					return MakeUnique<IPCGArrayWrapperAccessor<UnderlyingType>>(ArrayProperty, MoveTemp(UnderlyingAccessor), MoveTemp(ParentProperties));
				}
				else
				{
					checkNoEntry();
					return nullptr;
				}
			});
}