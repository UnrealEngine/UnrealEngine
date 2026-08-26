// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "CoreMinimal.h"
#include "PropertyTransformer.h"
#include "ScopedTransaction.h"

#include <type_traits>

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Base for transformers that drag any property of a verse component under a named undo transaction.
 */
template <typename TComponent, typename TValue>
class TVerseTransactedTransformer : public UE::InteractiveVisualizers::TPropertyTransformer<TComponent, TValue>
{
	static_assert(std::is_base_of_v<verse::component, TComponent>,
		"TVerseTransactedTransformer drives a verse component property, so TComponent must derive from verse::component.");

public:
	using Super = UE::InteractiveVisualizers::TPropertyTransformer<TComponent, TValue>;
	using Super::Super;

protected:
	virtual FText GetTransactionLabel() const = 0;

private:
	virtual void OnEditBegin(TComponent& Component) override final
	{
		Transaction = MakeUnique<FScopedTransaction>(GetTransactionLabel());
		Component.Modify();
	}

	virtual void OnEditEnd(bool bCancelled) override final
	{
		if (Transaction && bCancelled)
		{
			Transaction->Cancel();
		}

		Transaction.Reset();
	}

	TUniquePtr<FScopedTransaction> Transaction;
};

} // namespace UE::InteractiveVisualizers::Entity
