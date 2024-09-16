// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/AutoRTFM.h"
#include "Templates/Function.h"

#if !UE_AUTORTFM

/** When AutoRTFM is disabled, the template becomes a trivial subclass. */
#include "HAL/ThreadSafeCounter.h"

template <typename TBaseCounter>
class TTransactionallySafeCounter : public TBaseCounter
{
public:
	using TBaseCounter::TBaseCounter;

	TBaseCounter& GetCounter()
	{
		return *this;
	}

	const TBaseCounter& GetCounter() const
	{
		return *this;
	}
};

#else

/**
 * Wraps a thread safe counter so that it can be safely used in an AutoRTFM transaction.
 * If the transaction is aborted, any adjustments made in the transaction's thread will 
 * be undone, but any adjustments made in a non-transactional context will be preserved.
 */
template <typename TBaseCounter>
class TTransactionallySafeCounter
{
public:
	using IntegerType = typename TBaseCounter::IntegerType;

	/**
	 * Constructor. Initializes counter to passed-in value.
	 *
	 * @param Value	Value to initialize counter to
	 */
	TTransactionallySafeCounter(int32 Value = 0) : Counter(Value)
	{
	}

	/**
	 * Copy Constructor.
	 *
	 * If the counter in the Other parameter is changing from other threads, there are no
	 * guarantees as to which values you will get up to the caller to not care, synchronize
	 * or other way to make those guarantees.
	 *
	 * @param Other The other thread-safe counter to copy
	 */
	template <typename TAnyCounterType>
	TTransactionallySafeCounter(const TTransactionallySafeCounter<TAnyCounterType>& Other)
		: TTransactionallySafeCounter(Other.GetValue())
	{
	}

	/**
	 * Destructor.
	 */
	~TTransactionallySafeCounter()
	{
		// If we are in a transaction and this object exists on the current transaction's stack, 
		// running the OnAbort handlers after destruction is dangerous and could stomp memory
		// that belongs to someone else.
		if (AutoRTFM::IsClosed() && AutoRTFM::IsOnCurrentTransactionStack(this))
		{
			AutoRTFM::PopAllOnAbortHandlers(this);
		}
	}

	/**
	 * Increment and return new value.
	 * If we are running in the closed, track our change so that it can later be undone if the transaction is aborted.
	 * 
	 * @return the new, incremented value
	 * @see Add, Decrement, Reset, Set, Subtract
	 */
	IntegerType Increment()
	{
		AutoRTFM::PushOnAbortHandler(this, [this]
		{
			// TODO: can we consolidate the OnAbort handling of a transaction scope?
			Counter.Decrement();
		});
		IntegerType Result;
		UE_AUTORTFM_OPEN
		{
			Result = Counter.Increment();
		};
		return Result;
	}

	/**
	 * Adds an amount and returns the old value.
	 * If we are running in the closed, track our change so that it can later be undone if the transaction is aborted.
	 *
	 * @param Amount Amount to increase the counter by
	 * @return the old value
	 * @see Decrement, Increment, Reset, Set, Subtract
	 */
	IntegerType Add(IntegerType Amount)
	{
		AutoRTFM::PushOnAbortHandler(this, [this, Amount]
		{
			// TODO: can we consolidate the OnAbort handling of a transaction scope?
			Counter.Add(-Amount);
		});
		IntegerType Result;
		UE_AUTORTFM_OPEN
		{
			Result = Counter.Add(Amount);
		};
		return Result;
	}

	/**
	 * Decrement and return new value.
	 * If we are running in the closed, track our change so that it can later be undone if the transaction is aborted.
	 *
	 * @return the new, decremented value
	 * @see Add, Increment, Reset, Set, Subtract
	 */
	IntegerType Decrement()
	{
		AutoRTFM::PushOnAbortHandler(this, [this]
		{
			// TODO: can we consolidate the OnAbort handling of a transaction scope?
			Counter.Increment();
		});
		IntegerType Result;
		UE_AUTORTFM_OPEN
		{ 
			Result = Counter.Decrement();
		};
		return Result;
	}

	/**
	 * Subtracts an amount and returns the old value.
	 * If we are running in the closed, track our change so that it can later be undone if the transaction is aborted.
	 *
	 * @param Amount Amount to decrease the counter by
	 * @return the old value
	 * @see Add, Decrement, Increment, Reset, Set
	 */
	IntegerType Subtract(int32 Amount)
	{
		AutoRTFM::PushOnAbortHandler(this, [this, Amount]
		{
			// TODO: can we consolidate the OnAbort handling of a transaction scope?
			Counter.Add(Amount);
		});
		IntegerType Result;
		UE_AUTORTFM_OPEN
		{ 
			Result = Counter.Add(-Amount);
		};
		return Result;
	}

	/**
	 * Gets the current value.
	 *
	 * @return the current value
	 */
	IntegerType GetValue() const
	{
		IntegerType Result;
		UE_AUTORTFM_OPEN
		{
			Result = Counter.GetValue();
		};
		return Result;
	}

	/**
	 * Allows direct access to the base counter.
	 *
	 * @return the wrapped counter object
	 */
	TBaseCounter& GetCounter()
	{
		return Counter;
	}

	const TBaseCounter& GetCounter() const
	{
		return Counter;
	}

private:

	/** Assignment is intentionally disallowed, as usage wouldn't be thread safe. */
	void operator=(const TTransactionallySafeCounter<TBaseCounter>& Other) = delete;

	/** A thread-safe counter to wrap */
	TBaseCounter Counter;
};

#endif