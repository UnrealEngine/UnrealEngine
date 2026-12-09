// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescInterfaceId.h"
#include "UAF/AnimNodeCore/UAFScopedTypeId.h"

#include "IUAFAnimNodeDescPrimeInstance.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	struct FUAFAnimNodeDesc;
	class FUAFAnimGraphUpdateContext;

	/** What one descriptor did when the node it describes was primed ahead of creation. Opaque to everything but that descriptor. */
	USTRUCT()
	struct FUAFAnimNodePrimedInstanceData
	{
		GENERATED_BODY()

		/** The descriptor that primed this data. Kept through copies by WithCopy. */
		const FUAFAnimNodeDesc* PrimingDesc = nullptr;

		/** Descriptor-specific data, for example a chooser's result and output settings. Empty when it only records that the work was done. */
		UPROPERTY()
		FInstancedStruct Data;

		/** Whether a creation already used this data. Kept through copies by WithCopy. */
		bool bConsumed = false;
	};

	/** The primed instance data of one node, one per priming descriptor, outermost descriptor first. */
	using FUAFAnimNodePrimedInstanceDataArray = TArray<FUAFAnimNodePrimedInstanceData, TInlineAllocator<2>>;

	/**
	 * A descriptor with work to do when the node it describes is primed before any instance exists.
	 * A deciding descriptor records what it would play, and creation plays that instead of deciding again.
	 *
	 * AnimNodePrimeInstance::PrimeInstance visits every descriptor of a wrapped node outermost first, the order CreateInstance
	 * creates them, and calls each one that answers this interface. A wrapper that answers must still add what it wraps to the
	 * visitor stack in GetInterface, or the walk ends at the wrapper.
	 */
	struct IUAFAnimNodeDescPrimeInstance
	{
		static constexpr FUAFAnimNodeDescInterfaceId InterfaceId = FUAFAnimNodeDescInterfaceId::MakeFromString(TEXT("IUAFAnimNodeDescPrimeInstance"));

		virtual ~IUAFAnimNodeDescPrimeInstance() = default;

		/**
		 * Does what CreateInstance would do first, without creating anything, and records it in OutPrimedInstanceData.Data.
		 * The data is kept only when this returns true, so a descriptor should fill Data only once it knows it succeeded.
		 * @return false when nothing valid would play.
		 */
		[[nodiscard]] virtual bool PrimeInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePrimedInstanceData& OutPrimedInstanceData) const = 0;
	};

	/** Scoped data a host pushes around CreateInstance so the descriptors it instantiates find the instance data primed for them. */
	struct FUAFAnimNodePrimedInstanceDataScope
	{
		static constexpr FUAFScopedTypeId TypeId = FUAFScopedTypeId::MakeFromString(TEXT("FUAFAnimNodePrimedInstanceDataScope"));

		/** Records the primed scope already pushed on Context as this scope's parent; construct it right before pushing it. */
		UE_API FUAFAnimNodePrimedInstanceDataScope(FUAFAnimGraphUpdateContext& Context, TArrayView<FUAFAnimNodePrimedInstanceData> InPrimedInstanceData);

		TArrayView<FUAFAnimNodePrimedInstanceData> PrimedInstanceData;

		/** The enclosing primed scope, so a lookup skips the scoped types pushed in between. */
		const FUAFAnimNodePrimedInstanceDataScope* ParentScope = nullptr;
	};

	namespace AnimNodePrimeInstance
	{
		/**
		 * Visits every descriptor of NodeDesc outermost first and lets each one that answers IUAFAnimNodeDescPrimeInstance prime.
		 * A descriptor's data is appended to OutPrimedInstanceData only when it succeeds. Ends at the first descriptor that finds
		 * nothing valid to play.
		 * @param bOutSupported false when no descriptor in NodeDesc answers the interface, in which case the return value is true.
		 * @return false when a deciding descriptor found nothing valid to play.
		 */
		UE_API bool PrimeInstance(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc& NodeDesc, FUAFAnimNodePrimedInstanceDataArray& OutPrimedInstanceData, bool& bOutSupported);

		/** @return the instance data NodeDesc primed in the scope the host pushed, marked as consumed, or null when there is none. */
		UE_API const FUAFAnimNodePrimedInstanceData* ConsumeFromScope(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc* NodeDesc);

		/** @return the data of type T that NodeDesc primed, marked as consumed, or null. See ConsumeFromScope. */
		template<typename T>
		const T* ConsumeFromScope(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc* NodeDesc)
		{
			const FUAFAnimNodePrimedInstanceData* PrimedInstanceData = ConsumeFromScope(Context, NodeDesc);
			return PrimedInstanceData ? PrimedInstanceData->Data.GetPtr<const T>() : nullptr;
		}
	}
}

template<>
struct TStructOpsTypeTraits<UE::UAF::FUAFAnimNodePrimedInstanceData> : public TStructOpsTypeTraitsBase2<UE::UAF::FUAFAnimNodePrimedInstanceData>
{
	enum
	{
		// PrimingDesc and bConsumed are not properties; a property-wise copy would drop them
		WithCopy = true,
	};
};

#undef UE_API
