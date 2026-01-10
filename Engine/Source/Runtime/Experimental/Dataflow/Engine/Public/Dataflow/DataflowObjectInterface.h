// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowNodeParameters.h"
#include "GeometryCollection/ManagedArrayCollection.h"

class UObject;
class FArchive;

namespace UE::Dataflow
{
	namespace Private
	{
		DATAFLOWENGINE_API void UpdateAssetFromTerminalNodes(FContext& Context, UObject* Asset, bool bUseAllTerminals);
		DATAFLOWENGINE_API bool EvaluateGraphInternal(TSharedRef<IDataflowEvaluator> Evaluator, UObject* Owner, FOnPostEvaluationFunction OnPostEvaluation);
	}

	template<class Base = FContextSingle>
	class TEngineContext : public Base
	{
	public:
		DATAFLOW_CONTEXT_INTERNAL(Base, TEngineContext);

		explicit TEngineContext(const TObjectPtr<UObject>& InOwner)
			: Base()
			, Owner(InOwner)
		{}

		TObjectPtr<UObject> Owner = nullptr;

		virtual ~TEngineContext() = default;

		int32 GetKeys(TSet<FContextCacheKey>& InKeys) const { return Base::GetKeys(InKeys); }

		const TUniquePtr<FContextCacheElementBase>* GetBaseData(FContextCacheKey Key) const { return Base::GetDataImpl(Key); }

		virtual void Serialize(FArchive& Ar) { Base::Serialize(Ar); }

		template <typename T UE_REQUIRES(std::is_base_of_v<IDataflowEvaluator, T>)>
		TSharedPtr<IDataflowEvaluator> EvaluateGraph(FOnPostEvaluationFunction OnPostEvaluation)
		{
			TSharedRef<IDataflowEvaluator> Evaluator = MakeShared<T>(*this);
			if (Private::EvaluateGraphInternal(Evaluator, Owner, OnPostEvaluation))
			{
				return Evaluator.ToSharedPtr();
			}
			return {};
			
		}

		void UpdateAssetFromTerminalNodes(bool bUseAllTerminals)
		{
			Private::UpdateAssetFromTerminalNodes(*this, Owner, bUseAllTerminals);
		}
	};

	typedef TEngineContext<FContextSingle> FEngineContext;
	typedef TEngineContext<FContextThreaded> FEngineContextThreaded;
}

