// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBindingPath.h"
#include "PropertyBindingBinding.generated.h"

/**
 * Representation of a property binding
 */
USTRUCT()
struct FPropertyBindingBinding
{
	GENERATED_BODY()

	FPropertyBindingBinding() = default;
	
	FPropertyBindingBinding(const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath)
		: SourcePropertyPath(InSourcePath)
		, TargetPropertyPath(InTargetPath)
	{
	}

#if WITH_EDITOR
	FPropertyBindingBinding(FConstStructView InFunctionNodeStruct, const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath)
		: SourcePropertyPath(InSourcePath)
		, TargetPropertyPath(InTargetPath)
		, PropertyFunctionNode(InFunctionNodeStruct)
	{
	}
#endif

	virtual ~FPropertyBindingBinding() = default;

	const FPropertyBindingPath& GetSourcePath() const
	{
		return SourcePropertyPath;
	}

	const FPropertyBindingPath& GetTargetPath() const
	{
		return TargetPropertyPath;
	}

	FPropertyBindingPath& GetMutableSourcePath()
	{
		return SourcePropertyPath;
	}

	FPropertyBindingPath& GetMutableTargetPath()
	{
		return TargetPropertyPath;
	}

	virtual FConstStructView GetSourceDataHandleStruct() const PURE_VIRTUAL(FPropertyBindingBinding::GetSourceDataHandle, return {};);

#if WITH_EDITOR
	FConstStructView GetPropertyFunctionNode() const
	{
		return FConstStructView(PropertyFunctionNode);
	}

	FStructView GetMutablePropertyFunctionNode()
	{
		return FStructView(PropertyFunctionNode);
	}
#endif // WITH_EDITOR

protected:
	/** Source property path of the binding */
	UPROPERTY()
	FPropertyBindingPath SourcePropertyPath;

	/** Target property path of the binding */
	UPROPERTY()
	FPropertyBindingPath TargetPropertyPath;

#if WITH_EDITORONLY_DATA
	/**	Instance of bound PropertyFunction. */
	UPROPERTY()
	FInstancedStruct PropertyFunctionNode;
#endif // WITH_EDITORONLY_DATA
};

template<>
struct TStructOpsTypeTraits<FPropertyBindingBinding> :
	TStructOpsTypeTraitsBase2<FPropertyBindingBinding>
{
	enum
	{
		WithPureVirtual = true,
	};
};

namespace UE::PropertyBinding
{
	extern PROPERTYBINDINGUTILS_API FString GetDescriptorAndPathAsString(const FPropertyBindingBindableStructDescriptor& InDescriptor, const FPropertyBindingPath& InPath);
}
