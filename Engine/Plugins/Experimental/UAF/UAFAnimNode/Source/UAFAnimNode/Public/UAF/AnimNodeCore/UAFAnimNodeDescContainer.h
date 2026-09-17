// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#define UE_API UAFANIMNODE_API

struct FAnimNextEvaluationTask;

namespace UE::UAF
{
	// A templated Node subclass which is used to wrap an AnimNode instance together with it's Desc data
	// for cases when nodes are dynamically constructed from code and it's inconvenient to manage the Desc lifetime.
	// requires BaseNodeType to:
	//  - type def DescType as the type of Desc it is initialized with
	//  - have a constructor which takes a Context and a const BaseNodeType::DescType& as input
	template <class BaseNodeType>
	class TUAFAnimNodeDescContainer : public BaseNodeType
	{
	public:
		UE_NONCOPYABLE(TUAFAnimNodeDescContainer);	
		
		// Forward the additional arguments to the wrapped node. A modifier receives its child through these arguments.
		template<typename... ArgTypes>
		TUAFAnimNodeDescContainer(FUAFAnimGraphUpdateContext& Context, const BaseNodeType::DescType& InDesc, ArgTypes&&... Args)
			: BaseNodeType(Context, SetDesc(InDesc), Forward<ArgTypes>(Args)...)
		{
			this->template InitializeAs<TUAFAnimNodeDescContainer>(Context);
		}
		
		virtual ~TUAFAnimNodeDescContainer()
		{
			DescStorage.DestroyUnchecked();
		}
		
		// garbage collection traversal, track any references in Desc
		static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
		{
			TUAFAnimNodeDescContainer* That = static_cast<TUAFAnimNodeDescContainer*>(This);
			Collector.AddPropertyReferences(BaseNodeType::DescType::StaticStruct(), That->DescStorage.GetTypedPtr());
			BaseNodeType::AddReferencedObjects(This, Collector);
		}
		
	private:
		// Copies input InDesc, to internal Desc, and returns a reference to the internal Desc
		const BaseNodeType::DescType& SetDesc(const BaseNodeType::DescType& InDesc)
		{
			DescStorage.EmplaceUnchecked(InDesc);
			return *DescStorage.GetTypedPtr();
		}
		
		TTypeCompatibleBytes<typename BaseNodeType::DescType> DescStorage;
	};
	
	// Make an Anim Node which will keep a copy of it's Desc inline, so the caller doesn't need to manage the Desc lifetime.
	// Forward the additional arguments to the node constructor. A modifier receives its child through these arguments.
	template<class AnimNodeType, typename... ArgTypes>
	inline FUAFAnimNodePtr MakeAnimNodeWithDesc(FUAFAnimGraphUpdateContext& Context, const typename AnimNodeType::DescType& Desc, ArgTypes&&... Args)
	{
		return MakeAnimNode< TUAFAnimNodeDescContainer<AnimNodeType> >(Context, Desc, Forward<ArgTypes>(Args)...);
	}
	
}

#undef UE_API
