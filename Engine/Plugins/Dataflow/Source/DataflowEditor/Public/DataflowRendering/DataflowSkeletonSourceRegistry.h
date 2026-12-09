// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Dataflow/DataflowTypePolicy.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"

#define UE_API DATAFLOWEDITOR_API

struct FDataflowOutput;
struct FReferenceSkeleton;

namespace UE::Dataflow
{
	class FContext;

	/**
	 * The output connection types the skeleton output visualization can extract a reference skeleton from. 
	 * Modules and plugins outside DataflowEditor add their own types here, and must unregister them while their code is still loaded.
	 * Registration and lookup are both expected on the game thread.
	 */
	class FSkeletonSourceRegistry
	{
	public:
		/** Cheap test on the cached output value, used to decide whether the node has anything to visualize. */
		using FHasReferenceSkeletonFunc = TFunction<bool (const FDataflowOutput& Output, FContext& Context)>;

		using FReadReferenceSkeletonFunc = TFunction<bool (const FDataflowOutput& Output, FContext& Context, FReferenceSkeleton& OutReferenceSkeleton)>;

		UE_API static FSkeletonSourceRegistry& GetInstance();

		/**
		 * Registers the functions reading the skeleton of a connection type and source name
		 * Both functions only look at the output value already in the context cache: they must not evaluate the graph.
		 * @param ConnectionType the type name declared by UE_DATAFLOW_POLICY_DECLARE_TYPENAME
		 */
		UE_API void Register(const FName& ConnectionType, const FName& SourceName, FHasReferenceSkeletonFunc HasReferenceSkeletonFunc, FReadReferenceSkeletonFunc ReadReferenceSkeletonFunc);

		/** Registers the connection type of T, which needs a TDataflowPolicyTypeName specialization. */
		template<typename T>
		void Register(const FName& SourceName, FHasReferenceSkeletonFunc HasReferenceSkeletonFunc, FReadReferenceSkeletonFunc ReadReferenceSkeletonFunc)
		{
			Register(FName(TDataflowPolicyTypeName<T>::GetName()), SourceName, MoveTemp(HasReferenceSkeletonFunc), MoveTemp(ReadReferenceSkeletonFunc));
		}

		UE_API void Unregister(const FName& ConnectionType, const FName& SourceName);

		template<typename T>
		void Unregister(const FName& SourceName)
		{
			Unregister(FName(TDataflowPolicyTypeName<T>::GetName()), SourceName);
		}

		/** Whether the output type is registered and its cached value holds a skeleton. */
		UE_API bool HasReferenceSkeleton(const FDataflowOutput& Output, FContext& Context) const;

		UE_API bool ReadReferenceSkeleton(const FDataflowOutput& Output, FContext& Context, FReferenceSkeleton& OutReferenceSkeleton) const;

	private:
		struct FSkeletonSource
		{
			FName ConnectionType;
			FName SourceName;
			FHasReferenceSkeletonFunc HasReferenceSkeletonFunc;
			FReadReferenceSkeletonFunc ReadReferenceSkeletonFunc;
		};

		FSkeletonSourceRegistry() = default;

		TArray<FSkeletonSource> SkeletonSources;
	};
}

#undef UE_API
