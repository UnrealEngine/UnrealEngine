// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/MpscQueue.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

namespace UE::Audio::Insights
{
	template <typename T>
	struct TMessageQueueBase
	{
		static constexpr double MaxHistoryLimitSec = 5.0;

		explicit TMessageQueueBase(double InHistoryLimitSec)
			: HistoryLimitSec(FMath::Clamp(InHistoryLimitSec, UE_DOUBLE_KINDA_SMALL_NUMBER, 5.0))
		{
		}

		virtual ~TMessageQueueBase() = default;

	protected:
		virtual double GetTimestampFromData() const = 0;
		virtual double GetTimestampFromMessage(const T& Message) const = 0;

		double HistoryLimitSec = 0.0;
		TMpscQueue<T> Data;

		mutable FCriticalSection AccessCritSec;

	public:
		bool IsEmpty() const
		{
			return Data.IsEmpty();
		}

		TArray<T> DequeueAll()
		{
			TArray<T> Output;

			{
				FScopeLock Lock(&AccessCritSec);

				if (!Data.IsEmpty())
				{
					double FirstTimeStamp = GetTimestampFromData();

					T Message;
					while (Data.Dequeue(Message))
					{
						if (HistoryLimitSec > GetTimestampFromMessage(Message) - FirstTimeStamp)
						{
							Output.Add(MoveTemp(Message));
						}

						if (!Data.IsEmpty())
						{
							FirstTimeStamp = GetTimestampFromData();
						}
					}
				}
			}

			return Output;
		}

		void Enqueue(T&& InMessage)
		{
			{
				// Clear queue if queue time limit hit.
				// Have to lock as queues do not support
				// removal from producer thread. Should rarely
				// be expensive, as that would hit only under
				// conditions where consuming thread is stalled.
				FScopeLock Lock(&AccessCritSec);

				if (!Data.IsEmpty())
				{
					double FirstTimeStamp = GetTimestampFromData();
					while (GetTimestampFromMessage(InMessage) - FirstTimeStamp > MaxHistoryLimitSec)
					{
						if (!Data.Dequeue().IsSet() || Data.IsEmpty())
						{
							break;
						}
						FirstTimeStamp = GetTimestampFromData();
					}
				}
			}

			Data.Enqueue(MoveTemp(InMessage));
		}

		void Empty()
		{
			FScopeLock Lock(&AccessCritSec);
			Data.Empty();
		}
	};

	template<typename T>
	concept TIsValidMessage = requires (T Message)
	{
		{ Message.Timestamp } -> std::same_as<double&>;
	};

	template <TIsValidMessage T>
	struct TAnalyzerMessageQueue : public TMessageQueueBase<T>
	{
		explicit TAnalyzerMessageQueue(double InHistoryLimitSec = TMessageQueueBase<T>::MaxHistoryLimitSec)
			: TMessageQueueBase<T>(InHistoryLimitSec)
		{
		}

	protected:
		virtual double GetTimestampFromData() const override
		{
			if (!TMessageQueueBase<T>::Data.IsEmpty())
			{
				return TMessageQueueBase<T>::Data.Peek()->Timestamp;
			}

			return 0.0;
		}

		virtual double GetTimestampFromMessage(const T& Message) const
		{
			return Message.Timestamp;
		}
	};

	template<typename T>
	concept TIsValidMessagePointer = requires (T Message)
	{
		{ Message->Timestamp } -> std::same_as<double&>;
	};

	template <TIsValidMessagePointer T>
	struct TCacheMessageQueue : public TMessageQueueBase<T>
	{
		explicit TCacheMessageQueue(double InHistoryLimitSec = TMessageQueueBase<T>::MaxHistoryLimitSec)
			: TMessageQueueBase<T>(InHistoryLimitSec)
		{
		}

	protected:
		virtual double GetTimestampFromData() const override
		{
			if (!TMessageQueueBase<T>::Data.IsEmpty())
			{
				return (*TMessageQueueBase<T>::Data.Peek())->Timestamp;
			}

			return 0.0;
		}

		virtual double GetTimestampFromMessage(const T& Message) const
		{
			return Message->Timestamp;
		}
	};
} // namespace UE::Audio::Insights
